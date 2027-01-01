#include "MorphologyFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/BinaryDilateImageFilter.hpp"
#include "NXImageProcessing/Filters/BinaryErodeImageFilter.hpp"
#include "NXImageProcessing/Filters/BinaryMorphologicalClosingImageFilter.hpp"
#include "NXImageProcessing/Filters/BinaryMorphologicalOpeningImageFilter.hpp"
#include "NXImageProcessing/Filters/BlackTopHatImageFilter.hpp"
#include "NXImageProcessing/Filters/GrayscaleDilateImageFilter.hpp"
#include "NXImageProcessing/Filters/GrayscaleErodeImageFilter.hpp"
#include "NXImageProcessing/Filters/GrayscaleMorphologicalClosingImageFilter.hpp"
#include "NXImageProcessing/Filters/GrayscaleMorphologicalOpeningImageFilter.hpp"
#include "NXImageProcessing/Filters/MorphologicalGradientImageFilter.hpp"
#include "NXImageProcessing/Filters/WhiteTopHatImageFilter.hpp"
#include "NXImageProcessing/utils/ImageFilterExecutorDetail.hpp"

#include "simplnx/Utilities/ImageProcessing/MorphologyEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/StructuringElement.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"

#include <catch2/catch.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

using namespace nx::core;
using namespace nx::core::image_processing;
using image_processing::detail::BinaryMorphWordType;

namespace
{
// Deliberately NON-CUBIC so a transposed/swapped-axis or bad-stride bug cannot pass: X even, Y odd, Z even.
constexpr usize k_X = 4;
constexpr usize k_Y = 5;
constexpr usize k_Z = 6;

// simplnx flat index for voxel (x,y,z): X fastest-moving, then Y, then Z.
usize FlatIndex(usize x, usize y, usize z, usize dimX, usize dimY)
{
  return z * (dimY * dimX) + y * dimX + x;
}

// Build an input DataStore laid out {Z, Y, X} (slowest -> fastest) and copy in the flat values.
template <class T>
DataStore<T> MakeStore(const std::vector<T>& values, usize dimX, usize dimY, usize dimZ)
{
  DataStore<T> store(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, static_cast<T>(0));
  for(usize i = 0; i < values.size(); ++i)
  {
    store.setValue(i, values[i]);
  }
  return store;
}

template <class T>
class TransferCountingDataStore : public DataStore<T>
{
public:
  using DataStore<T>::DataStore;

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    m_MaxReadValues = std::max(m_MaxReadValues, buffer.size());
    m_ReadValues += buffer.size();
    m_ReadBatchSizes.push_back(buffer.size());
    return DataStore<T>::copyIntoBuffer(startIndex, buffer);
  }

  Result<> copyFromBuffer(usize startIndex, nonstd::span<const T> buffer) override
  {
    m_MaxWriteValues = std::max(m_MaxWriteValues, buffer.size());
    m_WrittenValues += buffer.size();
    m_WriteBatchSizes.push_back(buffer.size());
    return DataStore<T>::copyFromBuffer(startIndex, buffer);
  }

  usize maxReadValues() const noexcept
  {
    return m_MaxReadValues;
  }

  usize maxWriteValues() const noexcept
  {
    return m_MaxWriteValues;
  }

  usize writtenValues() const noexcept
  {
    return m_WrittenValues;
  }

  usize readValues() const noexcept
  {
    return m_ReadValues;
  }

  const std::vector<usize>& readBatchSizes() const noexcept
  {
    return m_ReadBatchSizes;
  }

  const std::vector<usize>& writeBatchSizes() const noexcept
  {
    return m_WriteBatchSizes;
  }

private:
  mutable usize m_MaxReadValues = 0;
  mutable usize m_ReadValues = 0;
  mutable std::vector<usize> m_ReadBatchSizes;
  usize m_MaxWriteValues = 0;
  usize m_WrittenValues = 0;
  std::vector<usize> m_WriteBatchSizes;
};

class CancelOnReadDataStore : public TransferCountingDataStore<uint8>
{
public:
  CancelOnReadDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, uint8 initialValue, std::atomic_bool& shouldCancel)
  : TransferCountingDataStore<uint8>(tupleShape, componentShape, initialValue)
  , m_ShouldCancel(shouldCancel)
  {
  }

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<uint8> buffer) const override
  {
    Result<> result = TransferCountingDataStore<uint8>::copyIntoBuffer(startIndex, buffer);
    m_ShouldCancel.store(true);
    return result;
  }

private:
  std::atomic_bool& m_ShouldCancel;
};

DataPath BuildMorphologyFilterPreflightInput(DataStructure& dataStructure)
{
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({4, 4, 3});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({3, 4, 4}), imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  auto store = std::make_shared<DataStore<uint8>>(ShapeType{3, 4, 4}, ShapeType{1}, uint8{0});
  auto* inputPtr = DataArray<uint8>::Create(dataStructure, "Input", store, cellDataPtr->getId());
  REQUIRE(inputPtr != nullptr);
  return DataPath({"Image Geometry", "CellData", "Input"});
}

template <class FilterT>
void RequireDeferredMorphologyOutputAction(DataStructure& dataStructure, const DataPath& inputPath)
{
  FilterT filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(FilterT::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(FilterT::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterT::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.value().actions.size() == 1);
  const auto* actionPtr = dynamic_cast<const CreateArrayAction*>(preflightResult.output_actions.value().actions.front().get());
  REQUIRE(actionPtr != nullptr);
  REQUIRE(actionPtr->initializationMode() == DataStoreInitializationMode::DeferredZeroFill);
}

template <class T>
void RequireCropSubtractCase(const SizeVec3Type& dims, const std::array<usize, 3>& radius, image_processing::detail::CropSubtractOrder order, bool aliasOutput)
{
  const usize dimX = dims[0];
  const usize dimY = dims[1];
  const usize dimZ = dims[2];
  const usize pdimX = dimX + 2 * radius[0];
  const usize pdimY = dimY + 2 * radius[1];
  const usize pdimZ = dimZ + 2 * radius[2];
  const usize volume = dimX * dimY * dimZ;
  const usize paddedVolume = pdimX * pdimY * pdimZ;

  std::vector<T> originalValues(volume);
  std::vector<T> paddedValues(paddedVolume, static_cast<T>(211));
  std::vector<T> expected(volume);
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        const usize index = FlatIndex(x, y, z, dimX, dimY);
        const usize paddedIndex = FlatIndex(x + radius[0], y + radius[1], z + radius[2], pdimX, pdimY);
        const T originalValue = static_cast<T>(100 + (index * 13) % 47);
        const T delta = static_cast<T>((index * 5 + 3) % 11);
        const T croppedValue = order == image_processing::detail::CropSubtractOrder::OriginalMinusCropped ? static_cast<T>(originalValue - delta) : static_cast<T>(originalValue + delta);
        originalValues[index] = originalValue;
        paddedValues[paddedIndex] = croppedValue;
        expected[index] = order == image_processing::detail::CropSubtractOrder::OriginalMinusCropped ? static_cast<T>(originalValue - paddedValues[paddedIndex]) :
                                                                                                       static_cast<T>(paddedValues[paddedIndex] - originalValue);
      }
    }
  }

  DataStore<T> paddedStore(ShapeType{pdimZ, pdimY, pdimX}, ShapeType{1}, static_cast<T>(0));
  DataStore<T> originalStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, static_cast<T>(0));
  DataStore<T> outputStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, static_cast<T>(77));
  auto copyFromBufferResult = paddedStore.copyFromBuffer(0, nonstd::span<const T>(paddedValues.data(), paddedValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
  auto copyFromBufferResult2 = originalStore.copyFromBuffer(0, nonstd::span<const T>(originalValues.data(), originalValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult2);

  std::atomic_bool shouldCancel{false};
  AbstractDataStore<T>& destination = aliasOutput ? static_cast<AbstractDataStore<T>&>(originalStore) : static_cast<AbstractDataStore<T>&>(outputStore);
  auto cropSubtractFromStoreResult = image_processing::detail::CropSubtractFromStore<T>(paddedStore, originalStore, destination, dims, radius, order, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(cropSubtractFromStoreResult);

  std::vector<T> actual(volume);
  auto copyIntoBufferResult = destination.copyIntoBuffer(0, nonstd::span<T>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(actual == expected);
}

// Run the Scanline morphology path directly (this task does not depend on the Task-4 dispatch seam).
template <class T>
std::vector<T> RunScanline(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const StructuringElement& se, MorphOp op)
{
  DataStore<T> inStore = MakeStore(input, dimX, dimY, dimZ);
  DataStore<T> outStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, static_cast<T>(0));
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};

  const Result<> result = MorphScanline<T>{inStore, outStore, SizeVec3Type{dimX, dimY, dimZ}, se, op, shouldCancel, messageHandler}();
  REQUIRE(result.valid());

  std::vector<T> out(input.size());
  for(usize i = 0; i < out.size(); ++i)
  {
    out[i] = outStore.getValue(i);
  }
  return out;
}

// Run the adaptive Direct path directly (head-to-head cross-validation against Scanline).
template <class T>
std::vector<T> RunDirect(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const StructuringElement& se, MorphOp op)
{
  DataStore<T> inStore = MakeStore(input, dimX, dimY, dimZ);
  DataStore<T> outStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, static_cast<T>(0));
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};

  const Result<> result = MorphDirect<T>{inStore, outStore, SizeVec3Type{dimX, dimY, dimZ}, se, op, shouldCancel, messageHandler}();
  REQUIRE(result.valid());

  std::vector<T> out(input.size());
  for(usize i = 0; i < out.size(); ++i)
  {
    out[i] = outStore.getValue(i);
  }
  return out;
}

// Independent oracle: for each output voxel, gather ONLY the in-bounds SE neighbors (skip-OOB boundary,
// per the pinned Task-1 rule) via a plain triple-loop and reduce by max (Dilate) / min (Erode). Uses the
// same MakeStructuringElement offsets, but is otherwise structurally independent of the engine (no
// Z-slab streaming, no parallelism, no shared indexing helper) so a slab/stride/transpose bug cannot hide.
template <class T>
std::vector<T> Oracle(const std::vector<T>& in, usize dimX, usize dimY, usize dimZ, const StructuringElement& se, MorphOp op)
{
  const bool dilate = (op == MorphOp::Dilate);
  std::vector<T> out(in.size());
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        // Extremum-fill identity: for a max-fold the identity is lowest(); for a min-fold it is max().
        // This is bit-identical to ITK substituting the type extremum for out-of-bounds neighbors.
        T acc = dilate ? std::numeric_limits<T>::lowest() : std::numeric_limits<T>::max();
        for(const SEOffset& off : se.offsets)
        {
          const int64 nx = static_cast<int64>(x) + off.dx;
          const int64 ny = static_cast<int64>(y) + off.dy;
          const int64 nz = static_cast<int64>(z) + off.dz;
          if(nx < 0 || nx >= static_cast<int64>(dimX) || ny < 0 || ny >= static_cast<int64>(dimY) || nz < 0 || nz >= static_cast<int64>(dimZ))
          {
            continue;
          }
          const T v = in[FlatIndex(static_cast<usize>(nx), static_cast<usize>(ny), static_cast<usize>(nz), dimX, dimY)];
          acc = dilate ? std::max(acc, v) : std::min(acc, v);
        }
        out[FlatIndex(x, y, z, dimX, dimY)] = acc;
      }
    }
  }
  return out;
}

// Run the FUSED gradient Scanline path directly (single-pass max - min).
template <class T>
std::vector<T> RunGradientScanline(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const StructuringElement& se)
{
  DataStore<T> inStore = MakeStore(input, dimX, dimY, dimZ);
  DataStore<T> outStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, static_cast<T>(0));
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};

  const Result<> result = MorphGradientScanline<T>{inStore, outStore, SizeVec3Type{dimX, dimY, dimZ}, se, shouldCancel, messageHandler}();
  REQUIRE(result.valid());

  std::vector<T> out(input.size());
  for(usize i = 0; i < out.size(); ++i)
  {
    out[i] = outStore.getValue(i);
  }
  return out;
}

// Run the FUSED gradient adaptive Direct path directly (head-to-head vs Scanline + oracle).
template <class T>
std::vector<T> RunGradientDirect(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const StructuringElement& se)
{
  DataStore<T> inStore = MakeStore(input, dimX, dimY, dimZ);
  DataStore<T> outStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, static_cast<T>(0));
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};

  const Result<> result = MorphGradientDirect<T>{inStore, outStore, SizeVec3Type{dimX, dimY, dimZ}, se, shouldCancel, messageHandler}();
  REQUIRE(result.valid());

  std::vector<T> out(input.size());
  for(usize i = 0; i < out.size(); ++i)
  {
    out[i] = outStore.getValue(i);
  }
  return out;
}

// Independent fused-gradient oracle: dilate(in) - erode(in), each fold computed by the standalone triple-loop
// Oracle above (skip-OOB seeds lowest()/max()), then subtracted exactly as the former SubtractStores did
// (static_cast<T>(dilate - erode)). For a voxel with NO in-bounds neighbor this yields
// static_cast<T>(lowest() - max()), the empty-window corner the fused engine must reproduce bit-for-bit.
template <class T>
std::vector<T> GradientOracle(const std::vector<T>& in, usize dimX, usize dimY, usize dimZ, const StructuringElement& se)
{
  const std::vector<T> dil = Oracle(in, dimX, dimY, dimZ, se, MorphOp::Dilate);
  const std::vector<T> ero = Oracle(in, dimX, dimY, dimZ, se, MorphOp::Erode);
  std::vector<T> out(in.size());
  for(usize i = 0; i < in.size(); ++i)
  {
    out[i] = static_cast<T>(dil[i] - ero[i]);
  }
  return out;
}

const char* KernelName(KernelType kt)
{
  switch(kt)
  {
  case KernelType::Annulus:
    return "Annulus";
  case KernelType::Ball:
    return "Ball";
  case KernelType::Box:
    return "Box";
  case KernelType::Cross:
    return "Cross";
  }
  return "?";
}

// Deterministic non-trivial volume: an axis gradient + a coarse checkerboard of blocks + a pseudo-noise
// term, so the min/max winner varies per voxel and is not a fixed corner of the neighborhood.
template <class T>
std::vector<T> MakePattern(usize dimX, usize dimY, usize dimZ)
{
  constexpr usize k_ValueModulus = std::is_integral_v<T> && std::is_signed_v<T> && sizeof(T) == 1 ? 120 : 200;
  std::vector<T> v(dimX * dimY * dimZ);
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        const usize gradient = x + 2 * y + 3 * z;
        const usize block = (((x / 4) + (y / 4) + (z / 4)) % 2 == 0) ? 0 : 41;
        const usize noise = (x * 131 + y * 57 + z * 29) % 37;
        const usize value = (gradient + block + noise) % k_ValueModulus;
        v[FlatIndex(x, y, z, dimX, dimY)] = static_cast<T>(value);
      }
    }
  }
  return v;
}

// CORRECTNESS GATE for the adaptive Direct path: it must reproduce the (already-verified)
// Scanline path bit-for-bit for every kernel x radius x op. Because grayscale morphology only *selects* an
// existing input value (never averages), exact equality is well-defined for float32 too.
template <class T>
void CrossValidateDirectVsScanline(usize dimX, usize dimY, usize dimZ)
{
  const std::vector<T> input = MakePattern<T>(dimX, dimY, dimZ);
  const std::vector<KernelType> kernels = {KernelType::Box, KernelType::Cross, KernelType::Ball, KernelType::Annulus};
  const std::vector<std::array<int32, 3>> radii = {{2, 2, 2}, {3, 1, 2}, {2, 2, 0}};
  const std::vector<MorphOp> ops = {MorphOp::Dilate, MorphOp::Erode};

  for(KernelType kt : kernels)
  {
    for(const std::array<int32, 3>& radius : radii)
    {
      const StructuringElement se = MakeStructuringElement(kt, radius);
      for(MorphOp op : ops)
      {
        const std::vector<T> scan = RunScanline(input, dimX, dimY, dimZ, se, op);
        const std::vector<T> direct = RunDirect(input, dimX, dimY, dimZ, se, op);
        for(usize i = 0; i < input.size(); ++i)
        {
          INFO("kernel=" << KernelName(kt) << " radius={" << radius[0] << "," << radius[1] << "," << radius[2] << "} op=" << (op == MorphOp::Dilate ? "Dilate" : "Erode") << " index=" << i);
          REQUIRE(direct[i] == scan[i]);
        }
      }
    }
  }
}

// CORRECTNESS GATE for the FUSED gradient: the in-core Direct and OOC Scanline single-pass paths must agree
// with EACH OTHER and with the independent dilate-minus-erode oracle bit-for-bit, for every kernel x radius.
// The 3x3x3 case drives heavy clipping so the all-OOB Annulus corners exercise the empty-window seed
// (static_cast<T>(lowest() - max())); all radii here keep the SE non-empty (the empty-SE Annulus is a distinct
// engine branch that emits 0). Gradient (max - min) selects existing values then subtracts once, so exact
// equality is well-defined for float32 too.
template <class T>
void CrossValidateGradient(usize dimX, usize dimY, usize dimZ)
{
  const std::vector<T> input = MakePattern<T>(dimX, dimY, dimZ);
  const std::vector<KernelType> kernels = {KernelType::Box, KernelType::Cross, KernelType::Ball, KernelType::Annulus};
  const std::vector<std::array<int32, 3>> radii = {{2, 2, 2}, {3, 1, 2}, {2, 2, 0}};

  for(KernelType kt : kernels)
  {
    for(const std::array<int32, 3>& radius : radii)
    {
      const StructuringElement se = MakeStructuringElement(kt, radius);
      const std::vector<T> scan = RunGradientScanline(input, dimX, dimY, dimZ, se);
      const std::vector<T> direct = RunGradientDirect(input, dimX, dimY, dimZ, se);
      const std::vector<T> expected = GradientOracle(input, dimX, dimY, dimZ, se);
      for(usize i = 0; i < input.size(); ++i)
      {
        INFO("kernel=" << KernelName(kt) << " radius={" << radius[0] << "," << radius[1] << "," << radius[2] << "} index=" << i);
        REQUIRE(direct[i] == scan[i]);
        REQUIRE(direct[i] == expected[i]);
      }
    }
  }
}

// Independent binary-morphology oracle. For each output voxel it iterates the SE offsets and computes
// fgCount = (# in-bounds neighbors == fg) + (# out-of-bounds neighbors iff boundaryToForeground). It then
// emits Dilate = (fgCount > 0 ? fg : bg), Erode = (fgCount == |SE| ? fg : bg). Deliberately structurally
// independent of the engine (no slab streaming / parallelism / shared indexing) so a stride/transpose/slab
// bug cannot hide, and equality-based so a neighbor that is neither fg nor bg correctly counts as non-fg.
template <class T>
std::vector<T> MakeBinaryPattern(usize dimX, usize dimY, usize dimZ);

template <class T>
std::vector<T> BinaryOracle(const std::vector<T>& in, usize dimX, usize dimY, usize dimZ, const StructuringElement& se, MorphOp op, T fg, T bg, bool boundaryToForeground)
{
  const bool dilate = (op == MorphOp::Dilate);
  const usize numOffsets = dimZ == 1 ? static_cast<usize>(std::count_if(se.offsets.begin(), se.offsets.end(), [](const SEOffset& off) { return off.dz == 0; })) : se.offsets.size();
  std::vector<T> out(in.size());
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        usize fgCount = 0;
        for(const SEOffset& off : se.offsets)
        {
          // A 2D kernel has no out-of-plane neighbors; only X/Y bounds apply.
          if(dimZ == 1 && off.dz != 0)
          {
            continue;
          }
          const int64 nx = static_cast<int64>(x) + off.dx;
          const int64 ny = static_cast<int64>(y) + off.dy;
          const int64 nz = static_cast<int64>(z) + off.dz;
          if(nx < 0 || nx >= static_cast<int64>(dimX) || ny < 0 || ny >= static_cast<int64>(dimY) || nz < 0 || nz >= static_cast<int64>(dimZ))
          {
            if(boundaryToForeground)
            {
              ++fgCount;
            }
            continue;
          }
          const T v = in[FlatIndex(static_cast<usize>(nx), static_cast<usize>(ny), static_cast<usize>(nz), dimX, dimY)];
          if(v == fg)
          {
            ++fgCount;
          }
        }
        const bool isForeground = dilate ? fgCount > 0 : fgCount == numOffsets;
        const T result = isForeground ? fg : bg;
        out[FlatIndex(x, y, z, dimX, dimY)] = result;
      }
    }
  }
  return out;
}

// Extract a local [Z][Y][X] block from a complete-volume oracle result. This intentionally does
// not share the packed helper's staging or word logic.
template <class T>
std::vector<T> ExtractBinaryOracleBlock(const std::vector<T>& completeValues, const SizeVec3Type& boundDims, const SizeVec3Type& outputOrigin, const SizeVec3Type& outputDims)
{
  std::vector<T> block(outputDims[0] * outputDims[1] * outputDims[2]);
  for(usize localZ = 0; localZ < outputDims[2]; ++localZ)
  {
    for(usize localY = 0; localY < outputDims[1]; ++localY)
    {
      for(usize localX = 0; localX < outputDims[0]; ++localX)
      {
        block[FlatIndex(localX, localY, localZ, outputDims[0], outputDims[1])] =
            completeValues[FlatIndex(outputOrigin[0] + localX, outputOrigin[1] + localY, outputOrigin[2] + localZ, boundDims[0], boundDims[1])];
      }
    }
  }
  return block;
}

template <bool Dilate>
void CheckPackedBinaryMorphologyBlock(const SizeVec3Type& boundDims, usize stagedZLo, usize stagedDepth, const SizeVec3Type& outputDims, const SizeVec3Type& outputOrigin, const StructuringElement& se,
                                      bool boundaryToForeground, const char* caseName)
{
  constexpr uint8 k_Foreground = 1;
  constexpr uint8 k_Background = 0;
  const usize planeValues = boundDims[0] * boundDims[1];
  const std::vector<uint8> input = MakeBinaryPattern<uint8>(boundDims[0], boundDims[1], boundDims[2]);
  const std::vector<uint8> stagedInput(input.cbegin() + static_cast<std::ptrdiff_t>(stagedZLo * planeValues), input.cbegin() + static_cast<std::ptrdiff_t>((stagedZLo + stagedDepth) * planeValues));
  std::vector<uint8> actual(outputDims[0] * outputDims[1] * outputDims[2], 255);
  std::atomic_bool shouldCancel{false};

  image_processing::detail::RunPackedBinaryMorphologyBlock<uint8, Dilate>(stagedInput.data(), actual.data(), boundDims, stagedZLo, stagedDepth, outputDims, outputOrigin, se, k_Foreground,
                                                                          k_Background, boundaryToForeground, shouldCancel);

  const MorphOp op = Dilate ? MorphOp::Dilate : MorphOp::Erode;
  const std::vector<uint8> expected =
      ExtractBinaryOracleBlock(BinaryOracle(input, boundDims[0], boundDims[1], boundDims[2], se, op, k_Foreground, k_Background, boundaryToForeground), boundDims, outputOrigin, outputDims);
  INFO(caseName << " op=" << (Dilate ? "Dilate" : "Erode") << " boundaryToForeground=" << (boundaryToForeground ? "true" : "false"));
  REQUIRE(actual == expected);
}

// Run the binary-morphology Scanline path directly (this task does not depend on the Task-3 dispatch seam).
template <class T>
std::vector<T> RunBinaryScanline(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const StructuringElement& se, MorphOp op, T fg, T bg, bool boundaryToForeground)
{
  DataStore<T> inStore = MakeStore(input, dimX, dimY, dimZ);
  DataStore<T> outStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, static_cast<T>(0));
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};

  const Result<> result = BinaryMorphScanline<T>{inStore, outStore, SizeVec3Type{dimX, dimY, dimZ}, se, op, fg, bg, boundaryToForeground, shouldCancel, messageHandler}();
  REQUIRE(result.valid());

  std::vector<T> out(input.size());
  for(usize i = 0; i < out.size(); ++i)
  {
    out[i] = outStore.getValue(i);
  }
  return out;
}

// Run the binary-morphology adaptive Direct path directly (head-to-head vs BinaryMorphScanline).
template <class T>
std::vector<T> RunBinaryDirect(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const StructuringElement& se, MorphOp op, T fg, T bg, bool boundaryToForeground)
{
  DataStore<T> inStore = MakeStore(input, dimX, dimY, dimZ);
  DataStore<T> outStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, static_cast<T>(0));
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};

  const Result<> result = BinaryMorphDirect<T>{inStore, outStore, SizeVec3Type{dimX, dimY, dimZ}, se, op, fg, bg, boundaryToForeground, shouldCancel, messageHandler}();
  REQUIRE(result.valid());

  std::vector<T> out(input.size());
  for(usize i = 0; i < out.size(); ++i)
  {
    out[i] = outStore.getValue(i);
  }
  return out;
}

// Deterministic label volume mixing fg (1), bg (0), AND labels that are neither fg nor bg (2, 3, 5), so the
// equality-based binary semantics are exercised: a "2"/"3"/"5" neighbor must count as non-fg (never as fg or
// as boundary). fg is biased to appear often enough that dilate spreads it and erode has all-fg windows.
template <class T>
std::vector<T> MakeBinaryPattern(usize dimX, usize dimY, usize dimZ)
{
  std::vector<T> v(dimX * dimY * dimZ);
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        const usize h = (x * 131 + y * 57 + z * 29) % 7;
        usize label = 0;
        switch(h)
        {
        case 0:
        case 4:
          label = 0; // bg
          break;
        case 1:
        case 2:
        case 6:
          label = 1; // fg (biased common)
          break;
        case 3:
          label = 2; // non-{fg,bg} label
          break;
        default:
          label = 3; // non-{fg,bg} label
          break;
        }
        // Sprinkle a fourth distinct label so more than one non-{fg,bg} value is present.
        if((x + y + z) % 11 == 0)
        {
          label = 5;
        }
        v[FlatIndex(x, y, z, dimX, dimY)] = static_cast<T>(label);
      }
    }
  }
  return v;
}

// Compare the binary Scanline engine output to the independent oracle over every kernel x op x boundary-mode
// combination at radius {1,1,1}. The oracle and engine are shape-agnostic (they only iterate the SE's
// offsets), so all four kernels are exercised, exactly like the grayscale CheckMorphology; Annulus at
// r{1,1,1} is non-degenerate (18 offsets), so no empty-SE passthrough path is hit here.
template <class T>
void CheckBinaryMorphology(usize dimX, usize dimY, usize dimZ)
{
  const std::vector<T> input = MakeBinaryPattern<T>(dimX, dimY, dimZ);
  const T fg = static_cast<T>(1);
  const T bg = static_cast<T>(0);
  const std::vector<KernelType> kernels = {KernelType::Box, KernelType::Cross, KernelType::Ball, KernelType::Annulus};
  const std::vector<MorphOp> ops = {MorphOp::Dilate, MorphOp::Erode};
  const std::vector<bool> boundaryModes = {true, false};

  for(KernelType kt : kernels)
  {
    const StructuringElement se = MakeStructuringElement(kt, {1, 1, 1});
    for(MorphOp op : ops)
    {
      for(bool b2f : boundaryModes)
      {
        const std::vector<T> expected = BinaryOracle(input, dimX, dimY, dimZ, se, op, fg, bg, b2f);
        const std::vector<T> actual = RunBinaryScanline(input, dimX, dimY, dimZ, se, op, fg, bg, b2f);
        for(usize i = 0; i < input.size(); ++i)
        {
          INFO("kernel=" << KernelName(kt) << " op=" << (op == MorphOp::Dilate ? "Dilate" : "Erode") << " boundaryToForeground=" << (b2f ? "true" : "false") << " index=" << i);
          REQUIRE(actual[i] == expected[i]);
        }
      }
    }
  }
}

// CORRECTNESS GATE for the adaptive binary Direct path: BinaryMorphDirect must
// reproduce the (already-oracle-verified) BinaryMorphScanline path bit-for-bit for every kernel x radius x
// op x boundary-mode. Uses the larger 20x20x20 label volume mixing fg/bg AND non-{fg,bg} labels (0,1,2,3,5),
// with a symmetric {2,2,2} and an asymmetric {3,1,2} radius so a per-axis stride/offset bug in the added/
// removed slide cannot hide. Because binary morphology only emits {fg, bg}, exact equality is well-defined.
template <class T>
void CrossValidateBinaryDirectVsScanline(usize dimX, usize dimY, usize dimZ)
{
  const std::vector<T> input = MakeBinaryPattern<T>(dimX, dimY, dimZ);
  const T fg = static_cast<T>(1);
  const T bg = static_cast<T>(0);
  const std::vector<KernelType> kernels = {KernelType::Box, KernelType::Cross, KernelType::Ball, KernelType::Annulus};
  const std::vector<std::array<int32, 3>> radii = {{2, 2, 2}, {3, 1, 2}, {2, 2, 0}};
  const std::vector<MorphOp> ops = {MorphOp::Dilate, MorphOp::Erode};
  const std::vector<bool> boundaryModes = {true, false};

  for(KernelType kt : kernels)
  {
    for(const std::array<int32, 3>& radius : radii)
    {
      const StructuringElement se = MakeStructuringElement(kt, radius);
      for(MorphOp op : ops)
      {
        for(bool b2f : boundaryModes)
        {
          const std::vector<T> scan = RunBinaryScanline(input, dimX, dimY, dimZ, se, op, fg, bg, b2f);
          const std::vector<T> direct = RunBinaryDirect(input, dimX, dimY, dimZ, se, op, fg, bg, b2f);
          for(usize i = 0; i < input.size(); ++i)
          {
            INFO("kernel=" << KernelName(kt) << " radius={" << radius[0] << "," << radius[1] << "," << radius[2] << "} op=" << (op == MorphOp::Dilate ? "Dilate" : "Erode")
                           << " boundaryToForeground=" << (b2f ? "true" : "false") << " index=" << i);
            REQUIRE(direct[i] == scan[i]);
          }
        }
      }
    }
  }
}

// Compare the engine output to the independent oracle over every kernel x op x pattern combination.
template <class T>
void CheckMorphology(usize dimX, usize dimY, usize dimZ)
{
  const usize vol = dimX * dimY * dimZ;
  std::vector<T> ramp(vol);
  std::vector<T> nonMono(vol);
  for(usize i = 0; i < vol; ++i)
  {
    ramp[i] = static_cast<T>(i);               // strictly increasing so min/max pick opposite corners
    nonMono[i] = static_cast<T>((i * 7) % 53); // non-monotonic so the winner is not a fixed neighbor
  }

  const std::vector<KernelType> kernels = {KernelType::Box, KernelType::Cross, KernelType::Ball, KernelType::Annulus};
  const std::vector<MorphOp> ops = {MorphOp::Dilate, MorphOp::Erode};

  for(KernelType kt : kernels)
  {
    const StructuringElement se = MakeStructuringElement(kt, {1, 1, 1});
    for(MorphOp op : ops)
    {
      const bool dilate = (op == MorphOp::Dilate);
      const std::vector<T> expectedRamp = Oracle(ramp, dimX, dimY, dimZ, se, op);
      const std::vector<T> actualRamp = RunScanline(ramp, dimX, dimY, dimZ, se, op);
      const std::vector<T> expectedNonMono = Oracle(nonMono, dimX, dimY, dimZ, se, op);
      const std::vector<T> actualNonMono = RunScanline(nonMono, dimX, dimY, dimZ, se, op);

      for(usize i = 0; i < vol; ++i)
      {
        INFO("kernel=" << KernelName(kt) << " op=" << (dilate ? "Dilate" : "Erode") << " index=" << i);
        REQUIRE(actualRamp[i] == expectedRamp[i]);
        REQUIRE(actualNonMono[i] == expectedNonMono[i]);
      }
    }
  }
}
} // namespace

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: Scanline dilate/erode matches SE min/max (3D + 2D)", "[NXImageProcessing][MorphologyEngine]", int32, uint8, float32)
{
  using T = TestType;
  SECTION("3D non-cubic 4x5x6")
  {
    CheckMorphology<T>(k_X, k_Y, k_Z);
  }
  SECTION("2D single-plane 4x5x1 (rz=1 kernel clipped to plane)")
  {
    CheckMorphology<T>(k_X, k_Y, 1);
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: rolling top-hat pipeline pre-cancel preserves poison output", "[NXImageProcessing][MorphologyEngine]")
{
  const SizeVec3Type dims{5, 4, 3};
  const usize count = dims[0] * dims[1] * dims[2];
  constexpr int32 k_Poison = 901;
  const StructuringElement se = MakeStructuringElement(KernelType::Box, {1, 1, 1});
  DataStore<int32> input(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, 7);
  DataStore<int32> output(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, k_Poison);
  auto requiredBytesResult = CalculateMorphologyCompositePipelineWorkingMemoryBytes<int32>(dims, se, true);
  SIMPLNX_RESULT_REQUIRE_VALID(requiredBytesResult);
  std::atomic_bool shouldCancel{true};
  auto applyMorphologyCompositePipelineResult = ApplyMorphologyCompositePipeline<int32>(
      input, output, dims, se, MorphOp::Erode, MorphOp::Dilate, true, image_processing::detail::MorphologyCompositeOutputMode::OriginalMinusMorphology, shouldCancel, requiredBytesResult.value());
  SIMPLNX_RESULT_REQUIRE_VALID(applyMorphologyCompositePipelineResult);
  std::vector<int32> actual(count);
  auto copyIntoBufferResult = output.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(std::ranges::all_of(actual, [k_Poison](int32 value) { return value == k_Poison; }));
}

TEST_CASE("NXImageProcessing::MorphologyEngine: rolling composite pipeline planner has the exact Ball-r2 benchmark payload", "[NXImageProcessing][MorphologyEngine][WorkingMemory]")
{
  const StructuringElement se = MakeStructuringElement(KernelType::Ball, {2, 2, 2});
  const auto requiredBytesResult = CalculateMorphologyCompositePipelineWorkingMemoryBytes<uint8>(SizeVec3Type{1200, 900, 256}, se, true);
  SIMPLNX_RESULT_REQUIRE_VALID(requiredBytesResult);
  REQUIRE(requiredBytesResult.value() == 11'964'160);
}

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: rolling composite pipeline emits morphology and top hats with one read and write", "[NXImageProcessing][MorphologyEngine]", int16, float32)
{
  using T = TestType;
  const SizeVec3Type dims{5, 4, 5};
  const usize count = dims[0] * dims[1] * dims[2];
  const StructuringElement se = MakeStructuringElement(KernelType::Box, {1, 1, 1});
  const std::vector<T> values = MakePattern<T>(dims[0], dims[1], dims[2]);
  struct Case
  {
    MorphOp first_op;
    MorphOp second_op;
    image_processing::detail::MorphologyCompositeOutputMode output_mode;
  };
  const std::array<Case, 4> cases = {{{MorphOp::Erode, MorphOp::Dilate, image_processing::detail::MorphologyCompositeOutputMode::Morphology},
                                      {MorphOp::Dilate, MorphOp::Erode, image_processing::detail::MorphologyCompositeOutputMode::Morphology},
                                      {MorphOp::Erode, MorphOp::Dilate, image_processing::detail::MorphologyCompositeOutputMode::OriginalMinusMorphology},
                                      {MorphOp::Dilate, MorphOp::Erode, image_processing::detail::MorphologyCompositeOutputMode::MorphologyMinusOriginal}}};
  for(const bool safeBorder : {false, true})
  {
    for(const Case testCase : cases)
    {
      TransferCountingDataStore<T> input(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, T{});
      TransferCountingDataStore<T> output(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, std::numeric_limits<T>::lowest());
      auto copyFromBufferResult = input.copyFromBuffer(0, values);
      SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
      auto requiredBytesResult = CalculateMorphologyCompositePipelineWorkingMemoryBytes<T>(dims, se, safeBorder);
      SIMPLNX_RESULT_REQUIRE_VALID(requiredBytesResult);
      std::atomic_bool shouldCancel{false};
      auto applyMorphologyCompositePipelineResult =
          ApplyMorphologyCompositePipeline<T>(input, output, dims, se, testCase.first_op, testCase.second_op, safeBorder, testCase.output_mode, shouldCancel, requiredBytesResult.value());
      SIMPLNX_RESULT_REQUIRE_VALID(applyMorphologyCompositePipelineResult);

      std::vector<T> expectedInput = values;
      if(safeBorder)
      {
        const std::array<usize, 3> radius{1, 1, 1};
        const SizeVec3Type paddedDims{dims[0] + 2, dims[1] + 2, dims[2] + 2};
        const T padValue = testCase.first_op == MorphOp::Erode ? std::numeric_limits<T>::max() : std::numeric_limits<T>::lowest();
        std::vector<T> padded(paddedDims[0] * paddedDims[1] * paddedDims[2], padValue);
        for(usize z = 0; z < dims[2]; ++z)
        {
          for(usize y = 0; y < dims[1]; ++y)
          {
            for(usize x = 0; x < dims[0]; ++x)
            {
              padded[FlatIndex(x + radius[0], y + radius[1], z + radius[2], paddedDims[0], paddedDims[1])] = values[FlatIndex(x, y, z, dims[0], dims[1])];
            }
          }
        }
        const std::vector<T> first = Oracle(padded, paddedDims[0], paddedDims[1], paddedDims[2], se, testCase.first_op);
        const std::vector<T> second = Oracle(first, paddedDims[0], paddedDims[1], paddedDims[2], se, testCase.second_op);
        expectedInput.resize(count);
        for(usize z = 0; z < dims[2]; ++z)
        {
          for(usize y = 0; y < dims[1]; ++y)
          {
            for(usize x = 0; x < dims[0]; ++x)
            {
              expectedInput[FlatIndex(x, y, z, dims[0], dims[1])] = second[FlatIndex(x + 1, y + 1, z + 1, paddedDims[0], paddedDims[1])];
            }
          }
        }
      }
      else
      {
        expectedInput = Oracle(Oracle(values, dims[0], dims[1], dims[2], se, testCase.first_op), dims[0], dims[1], dims[2], se, testCase.second_op);
      }
      std::vector<T> expected(count);
      for(usize index = 0; index < count; ++index)
      {
        if(testCase.output_mode == image_processing::detail::MorphologyCompositeOutputMode::Morphology)
        {
          expected[index] = expectedInput[index];
        }
        else
        {
          expected[index] = testCase.output_mode == image_processing::detail::MorphologyCompositeOutputMode::OriginalMinusMorphology ? static_cast<T>(values[index] - expectedInput[index]) :
                                                                                                                                       static_cast<T>(expectedInput[index] - values[index]);
        }
      }
      std::vector<T> actual(count);
      auto copyIntoBufferResult = output.copyIntoBuffer(0, nonstd::span<T>(actual.data(), actual.size()));
      SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
      REQUIRE(actual == expected);
      REQUIRE(input.readValues() == count);
      REQUIRE(output.writtenValues() == count);
    }
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: rolling top-hat pipeline handles a Z radius larger than the image", "[NXImageProcessing][MorphologyEngine]")
{
  const SizeVec3Type dims{5, 4, 2};
  const usize count = dims[0] * dims[1] * dims[2];
  const StructuringElement se = MakeStructuringElement(KernelType::Box, {1, 1, 3});
  const std::vector<int32> values = MakePattern<int32>(dims[0], dims[1], dims[2]);
  DataStore<int32> input(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, 0);
  DataStore<int32> output(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, 777);
  auto copyFromBufferResult = input.copyFromBuffer(0, values);
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
  auto requiredBytesResult = CalculateMorphologyCompositePipelineWorkingMemoryBytes<int32>(dims, se, false);
  SIMPLNX_RESULT_REQUIRE_VALID(requiredBytesResult);
  std::atomic_bool shouldCancel{false};
  auto applyMorphologyCompositePipelineResult = ApplyMorphologyCompositePipeline<int32>(
      input, output, dims, se, MorphOp::Erode, MorphOp::Dilate, false, image_processing::detail::MorphologyCompositeOutputMode::OriginalMinusMorphology, shouldCancel, requiredBytesResult.value());
  SIMPLNX_RESULT_REQUIRE_VALID(applyMorphologyCompositePipelineResult);
  const std::vector<int32> morphology = Oracle(Oracle(values, dims[0], dims[1], dims[2], se, MorphOp::Erode), dims[0], dims[1], dims[2], se, MorphOp::Dilate);
  std::vector<int32> actual(count);
  auto copyIntoBufferResult = output.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  for(usize index = 0; index < count; ++index)
  {
    REQUIRE(actual[index] == static_cast<int32>(values[index] - morphology[index]));
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: rolling composite pipeline uses true 2D Z collapse", "[NXImageProcessing][MorphologyEngine]")
{
  const SizeVec3Type dims{5, 4, 1};
  const usize count = dims[0] * dims[1];
  const StructuringElement se = MakeStructuringElement(KernelType::Box, {1, 1, 2});
  const std::vector<int32> values = MakePattern<int32>(dims[0], dims[1], dims[2]);
  struct Case
  {
    MorphOp first_op;
    MorphOp second_op;
    image_processing::detail::MorphologyCompositeOutputMode output_mode;
  };
  const std::array<Case, 4> cases = {{{.first_op = MorphOp::Erode, .second_op = MorphOp::Dilate, .output_mode = image_processing::detail::MorphologyCompositeOutputMode::Morphology},
                                      {.first_op = MorphOp::Dilate, .second_op = MorphOp::Erode, .output_mode = image_processing::detail::MorphologyCompositeOutputMode::Morphology},
                                      {.first_op = MorphOp::Erode, .second_op = MorphOp::Dilate, .output_mode = image_processing::detail::MorphologyCompositeOutputMode::OriginalMinusMorphology},
                                      {.first_op = MorphOp::Dilate, .second_op = MorphOp::Erode, .output_mode = image_processing::detail::MorphologyCompositeOutputMode::MorphologyMinusOriginal}}};
  for(const bool safeBorder : {false, true})
  {
    for(const Case testCase : cases)
    {
      TransferCountingDataStore<int32> input(ShapeType{1, dims[1], dims[0]}, ShapeType{1}, 0);
      TransferCountingDataStore<int32> output(ShapeType{1, dims[1], dims[0]}, ShapeType{1}, 777);
      auto copyFromBufferResult = input.copyFromBuffer(0, values);
      SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
      const auto requiredBytesResult = CalculateMorphologyCompositePipelineWorkingMemoryBytes<int32>(dims, se, safeBorder);
      SIMPLNX_RESULT_REQUIRE_VALID(requiredBytesResult);
      std::atomic_bool shouldCancel{false};
      auto applyMorphologyCompositePipelineResult =
          ApplyMorphologyCompositePipeline<int32>(input, output, dims, se, testCase.first_op, testCase.second_op, safeBorder, testCase.output_mode, shouldCancel, requiredBytesResult.value());
      SIMPLNX_RESULT_REQUIRE_VALID(applyMorphologyCompositePipelineResult);
      std::vector<int32> actual(count);
      auto copyIntoBufferResult = output.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
      SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);

      std::vector<int32> morphology;
      if(safeBorder)
      {
        const SizeVec3Type paddedDims{dims[0] + 2, dims[1] + 2, 1};
        const int32 padValue = testCase.first_op == MorphOp::Erode ? std::numeric_limits<int32>::max() : std::numeric_limits<int32>::lowest();
        std::vector<int32> padded(paddedDims[0] * paddedDims[1], padValue);
        for(usize y = 0; y < dims[1]; ++y)
        {
          std::copy_n(values.data() + y * dims[0], dims[0], padded.data() + (y + 1) * paddedDims[0] + 1);
        }
        const std::vector<int32> first = Oracle(padded, paddedDims[0], paddedDims[1], 1, se, testCase.first_op);
        const std::vector<int32> second = Oracle(first, paddedDims[0], paddedDims[1], 1, se, testCase.second_op);
        morphology.resize(count);
        for(usize y = 0; y < dims[1]; ++y)
        {
          std::copy_n(second.data() + (y + 1) * paddedDims[0] + 1, dims[0], morphology.data() + y * dims[0]);
        }
      }
      else
      {
        morphology = Oracle(Oracle(values, dims[0], dims[1], dims[2], se, testCase.first_op), dims[0], dims[1], dims[2], se, testCase.second_op);
      }
      for(usize index = 0; index < count; ++index)
      {
        int32 expected = morphology[index];
        if(testCase.output_mode != image_processing::detail::MorphologyCompositeOutputMode::Morphology)
        {
          expected = testCase.output_mode == image_processing::detail::MorphologyCompositeOutputMode::OriginalMinusMorphology ? static_cast<int32>(values[index] - morphology[index]) :
                                                                                                                                static_cast<int32>(morphology[index] - values[index]);
        }
        REQUIRE(actual[index] == expected);
      }
      REQUIRE(input.readValues() == count);
      REQUIRE(output.writtenValues() == count);
    }
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: binary 2D boundary ignores absent Z neighbors", "[NXImageProcessing][MorphologyEngine][Binary2DBoundaryRegression]", BinaryDilateImageFilter,
                   BinaryErodeImageFilter)
{
  unit_test::LoadPlugins();
  using FilterTType = TestType;
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool boundaryToForeground = GENERATE(false, true);
  CAPTURE(scenario, boundaryToForeground);
  unit_test::AlgorithmTestScope scope(scenario);
  constexpr bool k_Dilate = std::is_same_v<FilterTType, BinaryDilateImageFilter>;

  // A radius-one 2D Cross contains the center and its four axial neighbors.
  // Dilation of one point yields that cross. Foreground outside X/Y adds the perimeter.
  // Erosion of the cross leaves only its center, with either boundary setting.
  const std::vector<uint8> cross = {0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
  const std::vector<uint8> point = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  const std::vector<uint8> crossAndPerimeter = {1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1};
  const auto& input = k_Dilate ? point : cross;
  const auto& dilated = boundaryToForeground ? crossAndPerimeter : cross;
  const auto& expected = k_Dilate ? dilated : point;

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({5, 5, 1});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({1, 5, 5}), imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);
  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<uint8>(dataStructure, inputPath, ShapeType{1, 5, 5}, ShapeType{1});
  auto copyInputResult = store->copyFromBuffer(0, nonstd::span<const uint8>(input.data(), input.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyInputResult);
  auto* inputArrayPtr = DataArray<uint8>::Create(dataStructure, "Input", store, cellDataPtr->getId());
  REQUIRE(inputArrayPtr != nullptr);
  scope.requireExpectedStore(*inputArrayPtr);

  FilterTType filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(FilterTType::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(FilterTType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterTType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(FilterTType::k_KernelType_Key, std::make_any<uint64>(static_cast<uint64>(KernelType::Cross)));
  args.insertOrAssign(FilterTType::k_KernelRadius_Key, std::make_any<std::vector<uint32>>(std::vector<uint32>{1, 1, 1}));
  args.insertOrAssign(FilterTType::k_ForegroundValue_Key, std::make_any<float64>(1.0));
  args.insertOrAssign(FilterTType::k_BackgroundValue_Key, std::make_any<float64>(0.0));
  args.insertOrAssign(FilterTType::k_BoundaryToForeground_Key, std::make_any<bool>(boundaryToForeground));
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const DataArray<uint8>* outputPtr = nullptr;
  REQUIRE_NOTHROW(outputPtr = &dataStructure.getDataRefAs<DataArray<uint8>>(DataPath({"Image Geometry", "CellData", "Output"})));
  scope.requireExpectedStore(*outputPtr);
  std::vector<uint8> actual(expected.size());
  auto copyOutputResult = outputPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint8>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyOutputResult);
  REQUIRE(actual == expected);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: empty XY binary kernel preserves input", "[NXImageProcessing][MorphologyEngine][Binary2DEmptyKernelRegression]", BinaryDilateImageFilter,
                   BinaryErodeImageFilter)
{
  unit_test::LoadPlugins();
  using FilterTType = TestType;
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool boundaryToForeground = GENERATE(false, true);
  const uint32 radiusZ = GENERATE(uint32{0}, uint32{1}, uint32{3});
  CAPTURE(scenario, boundaryToForeground, radiusZ);
  unit_test::AlgorithmTestScope scope(scenario);

  // An Annulus with zero X/Y radii has no XY offsets, regardless of its Z radius.
  // Mixed input distinguishes copy-through from a constant boundary value.
  const std::vector<uint8> expected = {7, 3, 7};
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({3, 1, 1});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({1, 1, 3}), imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);
  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto storePtr = data_store_utilities::CreateDataStore<uint8>(dataStructure, inputPath, ShapeType{1, 1, 3}, ShapeType{1});
  auto copyInputResult = storePtr->copyFromBuffer(0, nonstd::span<const uint8>(expected.data(), expected.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyInputResult);
  auto* inputArrayPtr = DataArray<uint8>::Create(dataStructure, "Input", storePtr, cellDataPtr->getId());
  REQUIRE(inputArrayPtr != nullptr);
  scope.requireExpectedStore(*inputArrayPtr);

  FilterTType filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(FilterTType::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(FilterTType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterTType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(FilterTType::k_KernelType_Key, std::make_any<uint64>(static_cast<uint64>(KernelType::Annulus)));
  args.insertOrAssign(FilterTType::k_KernelRadius_Key, std::make_any<std::vector<uint32>>(std::vector<uint32>{0, 0, radiusZ}));
  args.insertOrAssign(FilterTType::k_ForegroundValue_Key, std::make_any<float64>(7.0));
  args.insertOrAssign(FilterTType::k_BackgroundValue_Key, std::make_any<float64>(3.0));
  args.insertOrAssign(FilterTType::k_BoundaryToForeground_Key, std::make_any<bool>(boundaryToForeground));
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const DataArray<uint8>* outputPtr = nullptr;
  REQUIRE_NOTHROW(outputPtr = &dataStructure.getDataRefAs<DataArray<uint8>>(DataPath({"Image Geometry", "CellData", "Output"})));
  scope.requireExpectedStore(*outputPtr);
  std::vector<uint8> actual(expected.size());
  auto copyOutputResult = outputPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint8>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyOutputResult);
  REQUIRE(actual == expected);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::MorphologyEngine: binary composite empty XY kernel preserves input", "[NXImageProcessing][MorphologyEngine][Binary2DCompositeEmptyKernelRegression]")
{
  unit_test::LoadPlugins();
  std::atomic_bool shouldCancel{false};

  for(const int32 radiusZ : {1, 3})
  {
    for(const bool opening : {true, false})
    {
      for(const bool safeBorder : {false, true})
      {
        if(opening && safeBorder)
        {
          continue;
        }
        DYNAMIC_SECTION("Empty in-plane Annulus: radiusZ=" << radiusZ << ", opening=" << opening << ", safeBorder=" << safeBorder)
        {
          const MorphOp firstOp = opening ? MorphOp::Erode : MorphOp::Dilate;
          const MorphOp secondOp = opening ? MorphOp::Dilate : MorphOp::Erode;
          const SizeVec3Type dims{3, 1, 1};
          const StructuringElement se = MakeStructuringElement(KernelType::Annulus, {0, 0, radiusZ});
          const std::vector<uint8> values = {7, 3, 7};
          // No in-plane offsets remain, so both stages copy the input.
          const std::vector<uint8> expected = {7, 3, 7};
          DataStore<uint8> input(ShapeType{1, 1, 3}, ShapeType{1}, 0);
          DataStore<uint8> output(ShapeType{1, 1, 3}, ShapeType{1}, 9);
          auto copyInputResult = input.copyFromBuffer(0, nonstd::span<const uint8>(values.data(), values.size()));
          SIMPLNX_RESULT_REQUIRE_VALID(copyInputResult);
          auto requiredBytesResult = CalculateBinaryMorphologyCompositePipelineWorkingMemoryBytes<uint8>(dims, se, safeBorder);
          SIMPLNX_RESULT_REQUIRE_VALID(requiredBytesResult);
          auto result = ApplyBinaryMorphologyCompositePipeline<uint8>(input, output, dims, se, firstOp, secondOp, safeBorder, uint8{7}, uint8{3}, shouldCancel, requiredBytesResult.value());
          SIMPLNX_RESULT_REQUIRE_VALID(result);
          std::vector<uint8> actual(expected.size());
          auto copyOutputResult = output.copyIntoBuffer(0, nonstd::span<uint8>(actual.data(), actual.size()));
          SIMPLNX_RESULT_REQUIRE_VALID(copyOutputResult);
          REQUIRE(actual == expected);
        }
      }
    }
  }

  SECTION("Cross Opening removes the inner corner of a foreground block")
  {
    const SizeVec3Type dims{5, 5, 1};
    const StructuringElement se = MakeStructuringElement(KernelType::Cross, {1, 1, 1});
    const std::vector<uint8> values = {1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    // The corner block survives except for its inner corner at (2, 2).
    const std::vector<uint8> expected = {1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    DataStore<uint8> input(ShapeType{1, 5, 5}, ShapeType{1}, 0);
    DataStore<uint8> output(ShapeType{1, 5, 5}, ShapeType{1}, 9);
    auto copyInputResult = input.copyFromBuffer(0, nonstd::span<const uint8>(values.data(), values.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(copyInputResult);
    auto requiredBytesResult = CalculateBinaryMorphologyCompositePipelineWorkingMemoryBytes<uint8>(dims, se, false);
    SIMPLNX_RESULT_REQUIRE_VALID(requiredBytesResult);
    auto result = ApplyBinaryMorphologyCompositePipeline<uint8>(input, output, dims, se, MorphOp::Erode, MorphOp::Dilate, false, uint8{1}, uint8{0}, shouldCancel, requiredBytesResult.value());
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    std::vector<uint8> actual(expected.size());
    auto copyOutputResult = output.copyIntoBuffer(0, nonstd::span<uint8>(actual.data(), actual.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(copyOutputResult);
    REQUIRE(actual == expected);
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: BinaryMorphScanline dilate/erode matches fg-count oracle (3D + 2D)", "[NXImageProcessing][MorphologyEngine]", int32, uint8, float32)
{
  using T = TestType;
  SECTION("3D non-cubic 4x5x6")
  {
    CheckBinaryMorphology<T>(k_X, k_Y, k_Z);
  }
  SECTION("2D single-plane 4x5x1 (rz=1 kernel clipped to plane)")
  {
    CheckBinaryMorphology<T>(k_X, k_Y, 1);
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: explicit hand-computed Box radius-1 values", "[NXImageProcessing][MorphologyEngine]")
{
  // Ramp value at (x,y,z) == flat index == z*20 + y*4 + x on the 4x5x6 image.
  const usize vol = k_X * k_Y * k_Z;
  std::vector<int32> ramp(vol);
  for(usize i = 0; i < vol; ++i)
  {
    ramp[i] = static_cast<int32>(i);
  }
  const StructuringElement se = MakeStructuringElement(KernelType::Box, {1, 1, 1});
  const std::vector<int32> dil = RunScanline<int32>(ramp, k_X, k_Y, k_Z, se, MorphOp::Dilate);
  const std::vector<int32> ero = RunScanline<int32>(ramp, k_X, k_Y, k_Z, se, MorphOp::Erode);

  auto at = [&](usize x, usize y, usize z) { return FlatIndex(x, y, z, k_X, k_Y); };

  // Corner (0,0,0): in-bounds box neighbors span x,y,z in {0,1}. Max at (1,1,1)=25, min at (0,0,0)=0.
  REQUIRE(dil[at(0, 0, 0)] == 25);
  REQUIRE(ero[at(0, 0, 0)] == 0);

  // Interior (1,1,1): neighbors span {0,1,2} per axis. Max at (2,2,2)=50, min at (0,0,0)=0.
  REQUIRE(dil[at(1, 1, 1)] == 50);
  REQUIRE(ero[at(1, 1, 1)] == 0);

  // Far corner (3,4,5)=119: neighbors span x{2,3} y{3,4} z{4,5}. Max at (3,4,5)=119, min at (2,3,4)=94.
  REQUIRE(dil[at(3, 4, 5)] == 119);
  REQUIRE(ero[at(3, 4, 5)] == 94);
}

TEST_CASE("NXImageProcessing::MorphologyEngine: gradient subtraction defines full-range integer wrap", "[NXImageProcessing][MorphologyEngine]")
{
  REQUIRE(image_processing::detail::MorphologyGradientDifference<int32>(std::numeric_limits<int32>::lowest(), std::numeric_limits<int32>::max()) == int32{1});
  REQUIRE(image_processing::detail::MorphologyGradientDifference<int32>(std::numeric_limits<int32>::max(), std::numeric_limits<int32>::lowest()) == int32{-1});
  REQUIRE(image_processing::detail::MorphologyGradientDifference<int64>(std::numeric_limits<int64>::lowest(), std::numeric_limits<int64>::max()) == int64{1});
  REQUIRE(image_processing::detail::MorphologyGradientDifference<int64>(std::numeric_limits<int64>::max(), std::numeric_limits<int64>::lowest()) == int64{-1});
  REQUIRE(image_processing::detail::MorphologyGradientDifference<uint32>(std::numeric_limits<uint32>::lowest(), std::numeric_limits<uint32>::max()) == uint32{1});
  REQUIRE(image_processing::detail::MorphologyGradientDifference<uint32>(std::numeric_limits<uint32>::max(), std::numeric_limits<uint32>::lowest()) == std::numeric_limits<uint32>::max());
}

TEST_CASE("NXImageProcessing::MorphologyEngine: interior X range excludes incomplete neighborhoods", "[NXImageProcessing][MorphologyEngine]")
{
  struct Case
  {
    usize bound_dim_x;
    usize output_origin_x;
    usize output_width;
    usize radius_x;
    usize expected_begin;
    usize expected_end;
  };
  const std::array<Case, 6> cases = {{{.bound_dim_x = 9, .output_origin_x = 0, .output_width = 9, .radius_x = 2, .expected_begin = 2, .expected_end = 7},
                                      {.bound_dim_x = 9, .output_origin_x = 1, .output_width = 4, .radius_x = 2, .expected_begin = 1, .expected_end = 4},
                                      {.bound_dim_x = 9, .output_origin_x = 3, .output_width = 2, .radius_x = 2, .expected_begin = 0, .expected_end = 2},
                                      {.bound_dim_x = 4, .output_origin_x = 0, .output_width = 4, .radius_x = 2, .expected_begin = 0, .expected_end = 0},
                                      {.bound_dim_x = 9, .output_origin_x = 7, .output_width = 2, .radius_x = 2, .expected_begin = 0, .expected_end = 0},
                                      {.bound_dim_x = 9, .output_origin_x = 2, .output_width = 4, .radius_x = 0, .expected_begin = 0, .expected_end = 4}}};
  for(const Case testCase : cases)
  {
    const auto [begin, end] = image_processing::detail::MorphologyInteriorXRange(testCase.bound_dim_x, testCase.output_origin_x, testCase.output_width, testCase.radius_x);
    REQUIRE(begin == testCase.expected_begin);
    REQUIRE(end == testCase.expected_end);
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: first non-binary value is deterministic across parallel ranges", "[NXImageProcessing][MorphologyEngine]", uint8, int32)
{
  using T = TestType;
  static constexpr usize k_Count = (usize{1} << 20) + 37;
  const T fg = T{1};
  const T bg = T{0};
  const auto makeBuffer = [fg](T background) {
    std::vector<T> buffer(k_Count);
    for(usize i = 0; i < k_Count; ++i)
    {
      buffer[i] = (i % usize{2} == usize{0}) ? fg : background;
    }
    return buffer;
  };

  SECTION("All values are binary")
  {
    const std::vector<T> buffer = makeBuffer(bg);
    const auto result = image_processing::detail::FindFirstNonBinaryValue(nonstd::span<const T>(buffer.data(), buffer.size()), fg, bg);
    REQUIRE_FALSE(result.has_value());
  }

  SECTION("One invalid value")
  {
    std::vector<T> buffer = makeBuffer(bg);
    buffer[usize{777777}] = T{7};
    const auto result = image_processing::detail::FindFirstNonBinaryValue(nonstd::span<const T>(buffer.data(), buffer.size()), fg, bg);
    REQUIRE(result == usize{777777});
  }

  SECTION("The smallest invalid index wins")
  {
    std::vector<T> buffer = makeBuffer(bg);
    buffer[usize{900000}] = T{7};
    buffer[usize{123}] = T{7};
    buffer[usize{500000}] = T{7};
    const auto result = image_processing::detail::FindFirstNonBinaryValue(nonstd::span<const T>(buffer.data(), buffer.size()), fg, bg);
    REQUIRE(result == usize{123});
  }

  SECTION("Boundary invalid indexes")
  {
    std::vector<T> buffer = makeBuffer(bg);
    buffer[usize{0}] = T{7};
    buffer[k_Count - usize{1}] = T{7};
    const auto firstResult = image_processing::detail::FindFirstNonBinaryValue(nonstd::span<const T>(buffer.data(), buffer.size()), fg, bg);
    REQUIRE(firstResult == usize{0});

    std::vector<T> lastBuffer = makeBuffer(bg);
    lastBuffer[k_Count - usize{1}] = T{7};
    const auto lastResult = image_processing::detail::FindFirstNonBinaryValue(nonstd::span<const T>(lastBuffer.data(), lastBuffer.size()), fg, bg);
    REQUIRE(lastResult == k_Count - usize{1});
  }

  SECTION("Empty span")
  {
    const auto result = image_processing::detail::FindFirstNonBinaryValue(nonstd::span<const T>{}, fg, bg);
    REQUIRE_FALSE(result.has_value());
  }

  if constexpr(std::is_same_v<T, int32>)
  {
    SECTION("Negative background and invalid values")
    {
      const T negativeBg = T{-5};
      std::vector<T> buffer = makeBuffer(negativeBg);
      buffer[usize{2468}] = T{-6};
      const auto result = image_processing::detail::FindFirstNonBinaryValue(nonstd::span<const T>(buffer.data(), buffer.size()), fg, negativeBg);
      REQUIRE(result == usize{2468});
    }
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: binary input scan reports global indexes across chunks", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_ChunkValues = 8;
  constexpr uint8 k_Foreground = 1;
  constexpr uint8 k_Background = 0;
  const DataPath inputPath({"Image", "Cell", "Input"});
  const auto makeValues = [](usize size) {
    std::vector<uint8> values(size);
    for(usize i = 0; i < size; ++i)
    {
      values[i] = (i % usize{2} == usize{0}) ? k_Background : k_Foreground;
    }
    return values;
  };
  const auto expectedMessage = [&inputPath](uint8 value, usize index) {
    return fmt::format("Binary morphology requires a binary image containing only the foreground ({}) or background ({}) value, but input array '{}' contains the value {} at index {}. Threshold or "
                       "relabel the input first.",
                       static_cast<int64>(k_Foreground), static_cast<int64>(k_Background), inputPath.toString(), static_cast<int64>(value), index);
  };

  SECTION("All chunks contain only binary values")
  {
    DataStore<uint8> store = MakeStore(makeValues(21), 21, 1, 1);
    std::atomic_bool shouldCancel{false};
    const Result<> result = image_processing::detail::ScanBinaryInput<uint8>(store, k_Foreground, k_Background, inputPath, shouldCancel, k_ChunkValues);
    REQUIRE(result.valid());
  }

  SECTION("A violation in the second chunk reports its global index")
  {
    std::vector<uint8> values = makeValues(21);
    values[11] = uint8{7};
    DataStore<uint8> store = MakeStore(values, 21, 1, 1);
    std::atomic_bool shouldCancel{false};
    const Result<> result = image_processing::detail::ScanBinaryInput<uint8>(store, k_Foreground, k_Background, inputPath, shouldCancel, k_ChunkValues);
    REQUIRE(result.invalid());
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors()[0].code == image_processing::k_NonBinaryInput);
    REQUIRE(result.errors()[0].message == expectedMessage(uint8{7}, usize{11}));
  }

  SECTION("Two full chunks report the last index")
  {
    std::vector<uint8> values = makeValues(16);
    values[15] = uint8{7};
    DataStore<uint8> store = MakeStore(values, 16, 1, 1);
    std::atomic_bool shouldCancel{false};
    const Result<> result = image_processing::detail::ScanBinaryInput<uint8>(store, k_Foreground, k_Background, inputPath, shouldCancel, k_ChunkValues);
    REQUIRE(result.invalid());
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors()[0].code == image_processing::k_NonBinaryInput);
    REQUIRE(result.errors()[0].message == expectedMessage(uint8{7}, usize{15}));
  }

  SECTION("A final partial chunk reports its last index")
  {
    std::vector<uint8> values = makeValues(21);
    values[20] = uint8{7};
    DataStore<uint8> store = MakeStore(values, 21, 1, 1);
    std::atomic_bool shouldCancel{false};
    const Result<> result = image_processing::detail::ScanBinaryInput<uint8>(store, k_Foreground, k_Background, inputPath, shouldCancel, k_ChunkValues);
    REQUIRE(result.invalid());
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors()[0].code == image_processing::k_NonBinaryInput);
    REQUIRE(result.errors()[0].message == expectedMessage(uint8{7}, usize{20}));
  }

  SECTION("The earliest invalid chunk stops later reads")
  {
    std::vector<uint8> values = makeValues(21);
    values[11] = uint8{7};
    values[20] = uint8{9};
    TransferCountingDataStore<uint8> store(ShapeType{1, 1, 21}, ShapeType{1}, uint8{0});
    auto copyFromBufferResult = store.copyFromBuffer(0, nonstd::span<const uint8>(values.data(), values.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
    std::atomic_bool shouldCancel{false};
    const Result<> result = image_processing::detail::ScanBinaryInput<uint8>(store, k_Foreground, k_Background, inputPath, shouldCancel, k_ChunkValues);
    REQUIRE(result.invalid());
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors()[0].code == image_processing::k_NonBinaryInput);
    REQUIRE(result.errors()[0].message == expectedMessage(uint8{7}, usize{11}));
    REQUIRE(store.readValues() == usize{16});
  }

  SECTION("A pre-cancelled scan reads nothing and returns a valid result")
  {
    std::vector<uint8> values = makeValues(21);
    values[11] = uint8{7};
    TransferCountingDataStore<uint8> store(ShapeType{1, 1, 21}, ShapeType{1}, uint8{0});
    auto copyFromBufferResult2 = store.copyFromBuffer(0, nonstd::span<const uint8>(values.data(), values.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult2);
    std::atomic_bool shouldCancel{true};
    const Result<> result = image_processing::detail::ScanBinaryInput<uint8>(store, k_Foreground, k_Background, inputPath, shouldCancel, k_ChunkValues);
    REQUIRE(result.valid());
    REQUIRE(store.readValues() == usize{0});
  }

  SECTION("Cancellation during a violating chunk read still reports the violation")
  {
    std::vector<uint8> values = makeValues(21);
    values[3] = uint8{7};
    std::atomic_bool shouldCancel{false};
    CancelOnReadDataStore store(ShapeType{1, 1, 21}, ShapeType{1}, uint8{0}, shouldCancel);
    auto copyFromBufferResult3 = store.copyFromBuffer(0, nonstd::span<const uint8>(values.data(), values.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult3);
    const Result<> result = image_processing::detail::ScanBinaryInput<uint8>(store, k_Foreground, k_Background, inputPath, shouldCancel, k_ChunkValues);
    REQUIRE(result.invalid());
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors()[0].code == image_processing::k_NonBinaryInput);
    REQUIRE(result.errors()[0].message == expectedMessage(uint8{7}, usize{3}));
    REQUIRE(shouldCancel.load() == true);
  }

  SECTION("Cancellation after a binary chunk read stops before the next chunk")
  {
    std::vector<uint8> values = makeValues(21);
    values[11] = uint8{7};
    std::atomic_bool shouldCancel{false};
    CancelOnReadDataStore store(ShapeType{1, 1, 21}, ShapeType{1}, uint8{0}, shouldCancel);
    auto copyFromBufferResult4 = store.copyFromBuffer(0, nonstd::span<const uint8>(values.data(), values.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult4);
    const Result<> result = image_processing::detail::ScanBinaryInput<uint8>(store, k_Foreground, k_Background, inputPath, shouldCancel, k_ChunkValues);
    REQUIRE(result.valid());
    REQUIRE(store.readValues() == usize{8});
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: smaller invalid index wins regardless of publish order", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_Size = 1'000'000;
  std::atomic<usize> largerFirst{k_Size};
  image_processing::detail::PublishSmallerIndex(largerFirst, usize{900000});
  image_processing::detail::PublishSmallerIndex(largerFirst, usize{123});
  REQUIRE(largerFirst.load(std::memory_order_relaxed) == usize{123});

  std::atomic<usize> smallerFirst{k_Size};
  image_processing::detail::PublishSmallerIndex(smallerFirst, usize{123});
  image_processing::detail::PublishSmallerIndex(smallerFirst, usize{900000});
  REQUIRE(smallerFirst.load(std::memory_order_relaxed) == usize{123});

  std::atomic<usize> equalValue{usize{123}};
  image_processing::detail::PublishSmallerIndex(equalValue, usize{123});
  REQUIRE(equalValue.load(std::memory_order_relaxed) == usize{123});

  std::atomic<usize> largerValue{usize{123}};
  image_processing::detail::PublishSmallerIndex(largerValue, usize{900000});
  REQUIRE(largerValue.load(std::memory_order_relaxed) == usize{123});
}

TEST_CASE("NXImageProcessing::MorphologyEngine: composite plane subtraction supports independent row ranges", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_OutputWidth = 4;
  constexpr usize k_OutputHeight = 3;
  constexpr usize k_OriginalStride = 7;
  constexpr usize k_CropX = 2;
  constexpr usize k_CropY = 1;
  std::array<int32, k_OriginalStride*(k_OutputHeight + 2)> original{};
  std::array<int32, k_OutputWidth * k_OutputHeight> morphology{};
  for(usize y = 0; y < k_OutputHeight; ++y)
  {
    for(usize x = 0; x < k_OutputWidth; ++x)
    {
      const usize outputIndex = y * k_OutputWidth + x;
      original[(k_CropY + y) * k_OriginalStride + k_CropX + x] = static_cast<int32>(40 + outputIndex * 3);
      morphology[outputIndex] = static_cast<int32>(7 + outputIndex);
    }
  }

  auto originalMinusMorphology = morphology;
  image_processing::detail::SubtractMorphologyPlaneRows(original.data(), originalMinusMorphology.data(), k_OriginalStride, k_OutputWidth, k_CropX, k_CropY,
                                                        image_processing::detail::MorphologyCompositeOutputMode::OriginalMinusMorphology, 0, 1);
  image_processing::detail::SubtractMorphologyPlaneRows(original.data(), originalMinusMorphology.data(), k_OriginalStride, k_OutputWidth, k_CropX, k_CropY,
                                                        image_processing::detail::MorphologyCompositeOutputMode::OriginalMinusMorphology, 1, k_OutputHeight);

  auto morphologyMinusOriginal = morphology;
  image_processing::detail::SubtractMorphologyPlaneRows(original.data(), morphologyMinusOriginal.data(), k_OriginalStride, k_OutputWidth, k_CropX, k_CropY,
                                                        image_processing::detail::MorphologyCompositeOutputMode::MorphologyMinusOriginal, 0, 2);
  image_processing::detail::SubtractMorphologyPlaneRows(original.data(), morphologyMinusOriginal.data(), k_OriginalStride, k_OutputWidth, k_CropX, k_CropY,
                                                        image_processing::detail::MorphologyCompositeOutputMode::MorphologyMinusOriginal, 2, k_OutputHeight);

  for(usize index = 0; index < morphology.size(); ++index)
  {
    const int32 originalValue = static_cast<int32>(40 + index * 3);
    REQUIRE(originalMinusMorphology[index] == originalValue - morphology[index]);
    REQUIRE(morphologyMinusOriginal[index] == morphology[index] - originalValue);
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: Direct matches Scanline exactly", "[NXImageProcessing][MorphologyEngine]", int32, int8, uint8, uint16, float32)
{
  using T = TestType;
  // Larger, non-cubic-friendly cube with a varied pattern; radii include a symmetric {2,2,2}, an asymmetric
  // {3,1,2}, and a zero-Z-axis {2,2,0} so a per-axis stride/offset bug cannot hide. int8/uint8 exercise both
  // the moderate flat fold and the larger-neighborhood dense histogram; wider types exercise the map histogram.
  SECTION("3D 20x20x20")
  {
    CrossValidateDirectVsScanline<T>(20, 20, 20);
  }
  SECTION("2D single-plane 20x20x1 (rz kernel clipped to the plane)")
  {
    CrossValidateDirectVsScanline<T>(20, 20, 1);
  }
  SECTION("small 3x3x3 (heavy clipping; all-OOB Annulus corners hit the boundary-only seed)")
  {
    CrossValidateDirectVsScanline<T>(3, 3, 3);
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: fused Gradient Direct == Scanline == dilate-minus-erode oracle", "[NXImageProcessing][MorphologyEngine]", int32, int8, uint8, uint16, float32)
{
  using T = TestType;
  // Fused single-pass max - min (in-core Direct + OOC Scanline) vs the independent dilate-minus-erode oracle,
  // over all four SE shapes and a symmetric {2,2,2}, asymmetric {3,1,2}, and zero-Z {2,2,0} radius. int8/uint8
  // exercise the flat fold and dense both-extremes histogram; wider types exercise the map. The 3x3x3
  // section hits the all-OOB Annulus corners, gating the empty-window lowest()-max() seed bit-for-bit.
  SECTION("3D 20x20x20")
  {
    CrossValidateGradient<T>(20, 20, 20);
  }
  SECTION("2D single-plane 20x20x1 (rz kernel clipped to the plane)")
  {
    CrossValidateGradient<T>(20, 20, 1);
  }
  SECTION("small 3x3x3 (heavy clipping; all-OOB Annulus corners hit the empty-window seed)")
  {
    CrossValidateGradient<T>(3, 3, 3);
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: BinaryMorphDirect matches BinaryMorphScanline exactly", "[NXImageProcessing][MorphologyEngine]", int32, int8, uint8)
{
  using T = TestType;
  // Adaptive binary Direct path vs the oracle-verified Scanline reference, over a label volume carrying
  // non-{fg,bg} labels (0,1,2,3,5), all four SE shapes, symmetric {2,2,2} + asymmetric {3,1,2} + zero-Z {2,2,0}
  // radii, both ops, and both boundary-fill modes. Direct MUST equal Scanline bit-for-bit.
  SECTION("3D 20x20x20")
  {
    CrossValidateBinaryDirectVsScanline<T>(20, 20, 20);
  }
  SECTION("2D single-plane 20x20x1 (rz kernel clipped to the plane)")
  {
    CrossValidateBinaryDirectVsScanline<T>(20, 20, 1);
  }
  SECTION("small 3x3x3 (heavy clipping; all-OOB Annulus corners)")
  {
    CrossValidateBinaryDirectVsScanline<T>(3, 3, 3);
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: Direct matches Scanline on float data with NaNs", "[NXImageProcessing][MorphologyEngine]")
{
  // NaN would violate the std::map comparator's strict-weak-ordering on the Direct path; the engine skips
  // it, exactly as MorphScanline's v>acc / v<acc comparisons never let a NaN win. Both paths must still
  // agree bit-for-bit. Deterministic NaN injection over a moderate volume.
  constexpr usize k_DimX = 12;
  constexpr usize k_DimY = 12;
  constexpr usize k_DimZ = 12;
  std::vector<float32> input = MakePattern<float32>(k_DimX, k_DimY, k_DimZ);
  for(usize i = 0; i < input.size(); ++i)
  {
    if(i % 13 == 0)
    {
      input[i] = std::numeric_limits<float32>::quiet_NaN();
    }
  }

  const std::vector<KernelType> kernels = {KernelType::Box, KernelType::Cross, KernelType::Ball, KernelType::Annulus};
  const std::vector<MorphOp> ops = {MorphOp::Dilate, MorphOp::Erode};
  for(KernelType kt : kernels)
  {
    const StructuringElement se = MakeStructuringElement(kt, {2, 2, 2});
    for(MorphOp op : ops)
    {
      const std::vector<float32> scan = RunScanline(input, k_DimX, k_DimY, k_DimZ, se, op);
      const std::vector<float32> direct = RunDirect(input, k_DimX, k_DimY, k_DimZ, se, op);
      for(usize i = 0; i < input.size(); ++i)
      {
        INFO("kernel=" << KernelName(kt) << " op=" << (op == MorphOp::Dilate ? "Dilate" : "Erode") << " index=" << i);
        REQUIRE(direct[i] == scan[i]);
      }
    }
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: ApplyMorphology entry point dispatches Direct/Scanline", "[NXImageProcessing][MorphologyEngine]")
{
  // Exercises the public ApplyMorphology entry, which now routes through DispatchAlgorithm. Both the
  // in-core Direct path and the OOC Scanline path must agree with the independent oracle. The force
  // guards select the path deterministically regardless of the build's storage type.
  const usize vol = k_X * k_Y * k_Z;
  const StructuringElement se = MakeStructuringElement(KernelType::Ball, {1, 1, 1});

  auto runAndCheck = [&](MorphOp op) {
    DataStructure dataStructure;
    auto* inArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "in", {k_Z, k_Y, k_X}, {1});
    auto* outArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "out", {k_Z, k_Y, k_X}, {1});

    std::vector<int32> ramp(vol);
    for(usize i = 0; i < vol; ++i)
    {
      ramp[i] = static_cast<int32>((i * 7) % 53); // non-monotonic so the winner is not a fixed neighbor
      inArrayPtr->getDataStoreRef().setValue(i, ramp[i]);
    }

    std::atomic_bool shouldCancel{false};
    IFilter::MessageHandler messageHandler{};

    const Result<> result =
        ApplyMorphology<int32>(inArrayPtr->getDataStoreRef(), outArrayPtr->getDataStoreRef(), SizeVec3Type{k_X, k_Y, k_Z}, se, op, *inArrayPtr, *outArrayPtr, shouldCancel, messageHandler);
    REQUIRE(result.valid());

    const std::vector<int32> expected = Oracle(ramp, k_X, k_Y, k_Z, se, op);
    for(usize i = 0; i < vol; ++i)
    {
      INFO("index=" << i);
      REQUIRE(outArrayPtr->getDataStoreRef().getValue(i) == expected[i]);
    }
  };

  SECTION("in-core Direct path")
  {
    const ForceInCoreAlgorithmGuard guard;
    runAndCheck(MorphOp::Dilate);
    runAndCheck(MorphOp::Erode);
  }
  SECTION("OOC Scanline path")
  {
    const ForceOocAlgorithmGuard guard(true);
    runAndCheck(MorphOp::Dilate);
    runAndCheck(MorphOp::Erode);
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: OOC scanline slab batches preserve a short tail exactly", "[NXImageProcessing][MorphologyEngine]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(DataStorageMode::ForceOutOfCore, 0);

  constexpr usize k_DimX = 7;
  constexpr usize k_DimY = 5;
  constexpr usize k_DimZ = 8;
  constexpr usize k_SliceValues = k_DimX * k_DimY;
  constexpr usize k_VolumeValues = k_SliceValues * k_DimZ;
  constexpr usize k_TargetBytes = 8 * k_SliceValues * sizeof(int32); // radius-1 halo + 2*3 output planes => batches 3,3,2
  constexpr int32 k_Foreground = 1;
  constexpr int32 k_Background = 0;

  std::vector<int32> input(k_VolumeValues);
  for(usize i = 0; i < input.size(); ++i)
  {
    input[i] = static_cast<int32>((i * 11 + i / k_SliceValues * 7) % 19);
  }
  for(usize i = 0; i < input.size(); i += 5)
  {
    input[i] = k_Foreground;
  }

  DataStructure dataStructure;
  const ShapeType tupleShape{k_DimZ, k_DimY, k_DimX};
  auto inputStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Input"}), tupleShape, {1});
  auto morphStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Morph"}), tupleShape, {1});
  auto gradientStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Gradient"}), tupleShape, {1});
  auto binaryStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Binary"}), tupleShape, {1});
  REQUIRE(inputStore != nullptr);
  REQUIRE(morphStore != nullptr);
  REQUIRE(gradientStore != nullptr);
  REQUIRE(binaryStore != nullptr);
  auto copyFromBufferResult = inputStore->copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);

  const auto application = Application::Instance();
  REQUIRE(application != nullptr);
  if(application->getIOManager("HDF5-OOC") != nullptr)
  {
    REQUIRE(inputStore->getStoreType() == IDataStore::StoreType::OutOfCore);
    REQUIRE(morphStore->getStoreType() == IDataStore::StoreType::OutOfCore);
    REQUIRE(gradientStore->getStoreType() == IDataStore::StoreType::OutOfCore);
    REQUIRE(binaryStore->getStoreType() == IDataStore::StoreType::OutOfCore);
  }

  const StructuringElement se = MakeStructuringElement(KernelType::Ball, {1, 1, 1});
  image_processing::detail::MorphologySlabPlan plan;
  auto makeMorphologySlabPlanResult = image_processing::detail::MakeMorphologySlabPlan(*inputStore, *morphStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, 1, k_TargetBytes, plan);
  SIMPLNX_RESULT_REQUIRE_VALID(makeMorphologySlabPlanResult);
  REQUIRE(plan.output_batch_depth == 3);
  REQUIRE(k_DimZ % plan.output_batch_depth == 2);

  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};
  MorphScanline<int32> morphAlgorithm{*inputStore, *morphStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, MorphOp::Erode, shouldCancel, messageHandler, k_TargetBytes};
  MorphGradientScanline<int32> gradientAlgorithm{*inputStore, *gradientStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, shouldCancel, messageHandler, k_TargetBytes};
  BinaryMorphScanline<int32> binaryAlgorithm{*inputStore,    *binaryStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, MorphOp::Dilate, k_Foreground, k_Background, false, shouldCancel,
                                             messageHandler, k_TargetBytes};
  auto morphAlgorithmResult = morphAlgorithm();
  SIMPLNX_RESULT_REQUIRE_VALID(morphAlgorithmResult);
  auto gradientAlgorithmResult = gradientAlgorithm();
  SIMPLNX_RESULT_REQUIRE_VALID(gradientAlgorithmResult);
  auto binaryAlgorithmResult = binaryAlgorithm();
  SIMPLNX_RESULT_REQUIRE_VALID(binaryAlgorithmResult);

  const std::vector<int32> expectedMorph = Oracle(input, k_DimX, k_DimY, k_DimZ, se, MorphOp::Erode);
  const std::vector<int32> expectedGradient = GradientOracle(input, k_DimX, k_DimY, k_DimZ, se);
  const std::vector<int32> expectedBinary = BinaryOracle(input, k_DimX, k_DimY, k_DimZ, se, MorphOp::Dilate, k_Foreground, k_Background, false);
  std::vector<int32> actual(k_VolumeValues);
  auto copyIntoBufferResult = morphStore->copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(actual == expectedMorph);
  auto copyIntoBufferResult2 = gradientStore->copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult2);
  REQUIRE(actual == expectedGradient);
  auto copyIntoBufferResult3 = binaryStore->copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult3);
  REQUIRE(actual == expectedBinary);
}

TEST_CASE("NXImageProcessing::MorphologyEngine: BinaryMorphScanline reads each 256-plane input once", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_DimX = 7;
  constexpr usize k_DimY = 5;
  constexpr usize k_DimZ = 256;
  constexpr usize k_SliceValues = k_DimX * k_DimY;
  constexpr usize k_TotalValues = k_SliceValues * k_DimZ;
  constexpr usize k_TargetBytes = 128 * k_SliceValues * sizeof(int32);
  constexpr int32 k_Foreground = 1;
  constexpr int32 k_Background = 0;
  const StructuringElement se = MakeStructuringElement(KernelType::Ball, {2, 2, 2});
  const std::vector<int32> input = MakeBinaryPattern<int32>(k_DimX, k_DimY, k_DimZ);
  TransferCountingDataStore<int32> inputStore(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{0});
  TransferCountingDataStore<int32> outputStore(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{0});
  auto copyFromBufferResult = inputStore.copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);

  image_processing::detail::MorphologySlabPlan plan;
  auto makeMorphologySlabPlanResult = image_processing::detail::MakeMorphologySlabPlan(inputStore, outputStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, 2, k_TargetBytes, plan);
  SIMPLNX_RESULT_REQUIRE_VALID(makeMorphologySlabPlanResult);
  REQUIRE(plan.output_batch_depth == 52);
  REQUIRE(k_DimZ % plan.output_batch_depth == 48);

  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};
  BinaryMorphScanline<int32> algorithm{inputStore,     outputStore,  SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, MorphOp::Dilate, k_Foreground, k_Background, false, shouldCancel,
                                       messageHandler, k_TargetBytes};
  auto algorithmResult = algorithm();
  SIMPLNX_RESULT_REQUIRE_VALID(algorithmResult);

  std::vector<int32> actual(k_TotalValues);
  auto copyIntoBufferResult = outputStore.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(actual == BinaryOracle(input, k_DimX, k_DimY, k_DimZ, se, MorphOp::Dilate, k_Foreground, k_Background, false));
  REQUIRE(inputStore.readValues() == k_TotalValues);
  REQUIRE(outputStore.writtenValues() == k_TotalValues);
  REQUIRE(inputStore.readBatchSizes() == std::vector<usize>{54 * k_SliceValues, 52 * k_SliceValues, 52 * k_SliceValues, 52 * k_SliceValues, 46 * k_SliceValues});
  REQUIRE(outputStore.writeBatchSizes() == std::vector<usize>{52 * k_SliceValues, 52 * k_SliceValues, 52 * k_SliceValues, 52 * k_SliceValues, 48 * k_SliceValues});
}

TEST_CASE("NXImageProcessing::MorphologyEngine: MorphGradientScanline reads each 256-plane input once", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_DimX = 7;
  constexpr usize k_DimY = 5;
  constexpr usize k_DimZ = 256;
  constexpr usize k_SliceValues = k_DimX * k_DimY;
  constexpr usize k_TotalValues = k_SliceValues * k_DimZ;
  constexpr usize k_TargetBytes = 128 * k_SliceValues * sizeof(int32);
  const StructuringElement se = MakeStructuringElement(KernelType::Ball, {2, 2, 2});
  const std::vector<int32> input = MakePattern<int32>(k_DimX, k_DimY, k_DimZ);
  TransferCountingDataStore<int32> inputStore(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{0});
  TransferCountingDataStore<int32> outputStore(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{0});
  auto copyFromBufferResult = inputStore.copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);

  image_processing::detail::MorphologySlabPlan plan;
  auto makeMorphologySlabPlanResult = image_processing::detail::MakeMorphologySlabPlan(inputStore, outputStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, 2, k_TargetBytes, plan);
  SIMPLNX_RESULT_REQUIRE_VALID(makeMorphologySlabPlanResult);
  REQUIRE(plan.output_batch_depth == 52);
  REQUIRE(k_DimZ % plan.output_batch_depth == 48);

  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};
  MorphGradientScanline<int32> algorithm{inputStore, outputStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, shouldCancel, messageHandler, k_TargetBytes};
  auto algorithmResult = algorithm();
  SIMPLNX_RESULT_REQUIRE_VALID(algorithmResult);

  std::vector<int32> actual(k_TotalValues);
  auto copyIntoBufferResult = outputStore.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(actual == GradientOracle(input, k_DimX, k_DimY, k_DimZ, se));
  REQUIRE(inputStore.readValues() == k_TotalValues);
  REQUIRE(outputStore.writtenValues() == k_TotalValues);
  REQUIRE(inputStore.readBatchSizes() == std::vector<usize>{54 * k_SliceValues, 52 * k_SliceValues, 52 * k_SliceValues, 52 * k_SliceValues, 46 * k_SliceValues});
  REQUIRE(outputStore.writeBatchSizes() == std::vector<usize>{52 * k_SliceValues, 52 * k_SliceValues, 52 * k_SliceValues, 52 * k_SliceValues, 48 * k_SliceValues});
}

TEST_CASE("NXImageProcessing::MorphologyEngine: full-overwrite morphology filters defer output initialization", "[NXImageProcessing][MorphologyEngine]")
{
  DataStructure dataStructure;
  const DataPath inputPath = BuildMorphologyFilterPreflightInput(dataStructure);
  RequireDeferredMorphologyOutputAction<BinaryDilateImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<BinaryErodeImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<BinaryMorphologicalOpeningImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<BinaryMorphologicalClosingImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<GrayscaleDilateImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<GrayscaleErodeImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<GrayscaleMorphologicalOpeningImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<GrayscaleMorphologicalClosingImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<WhiteTopHatImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<BlackTopHatImageFilter>(dataStructure, inputPath);
  RequireDeferredMorphologyOutputAction<MorphologicalGradientImageFilter>(dataStructure, inputPath);
}

TEST_CASE("NXImageProcessing::MorphologyEngine: bounded 2D row blocks and overwide tiles match independent oracles", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_DimX = 9;
  constexpr usize k_DimY = 7;
  constexpr usize k_DimZ = 1;
  constexpr usize k_FullWidthTargetBytes = 216; // six int32 rows => two output rows plus two Y halos across input/output
  constexpr usize k_OverwideTargetBytes = 64;   // three halo rows plus one output row force two-column X tiles
  constexpr int32 k_Foreground = 1;
  constexpr int32 k_Background = 0;
  const StructuringElement se = MakeStructuringElement(KernelType::Ball, {1, 1, 0});
  const std::vector<int32> grayscaleInput = MakePattern<int32>(k_DimX, k_DimY, k_DimZ);
  const std::vector<int32> binaryInput = MakeBinaryPattern<int32>(k_DimX, k_DimY, k_DimZ);

  for(const usize targetBytes : {k_FullWidthTargetBytes, k_OverwideTargetBytes})
  {
    for(const MorphOp op : {MorphOp::Dilate, MorphOp::Erode})
    {
      DataStore<int32> grayscaleStore = MakeStore(grayscaleInput, k_DimX, k_DimY, k_DimZ);
      DataStore<int32> grayscaleOutput(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{0});
      std::atomic_bool shouldCancel{false};
      IFilter::MessageHandler messageHandler{};
      MorphScanline<int32> grayscaleAlgorithm{grayscaleStore, grayscaleOutput, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, op, shouldCancel, messageHandler, targetBytes};
      auto grayscaleAlgorithmResult = grayscaleAlgorithm();
      SIMPLNX_RESULT_REQUIRE_VALID(grayscaleAlgorithmResult);
      std::vector<int32> actual(grayscaleInput.size());
      auto copyIntoBufferResult = grayscaleOutput.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
      SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
      REQUIRE(actual == Oracle(grayscaleInput, k_DimX, k_DimY, k_DimZ, se, op));

      for(const bool boundaryToForeground : {false, true})
      {
        DataStore<int32> binaryStore = MakeStore(binaryInput, k_DimX, k_DimY, k_DimZ);
        DataStore<int32> binaryOutput(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{0});
        BinaryMorphScanline<int32> binaryAlgorithm{binaryStore,    binaryOutput, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, op, k_Foreground, k_Background, boundaryToForeground, shouldCancel,
                                                   messageHandler, targetBytes};
        auto binaryAlgorithmResult = binaryAlgorithm();
        SIMPLNX_RESULT_REQUIRE_VALID(binaryAlgorithmResult);
        auto copyIntoBufferResult2 = binaryOutput.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
        SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult2);
        REQUIRE(actual == BinaryOracle(binaryInput, k_DimX, k_DimY, k_DimZ, se, op, k_Foreground, k_Background, boundaryToForeground));
      }
    }
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: bounded gradient 2D transfers never span the complete plane", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_DimX = 9;
  constexpr usize k_DimY = 7;
  constexpr usize k_DimZ = 1;
  constexpr usize k_TotalValues = k_DimX * k_DimY;
  const std::vector<int32> input = MakePattern<int32>(k_DimX, k_DimY, k_DimZ);
  const StructuringElement se = MakeStructuringElement(KernelType::Ball, {1, 1, 0});

  struct TransferCase
  {
    const char* label;
    usize target_bytes;
    usize maximum_read_values;
    usize maximum_write_values;
  };
  const std::array<TransferCase, 2> transferCases = {{{.label = "full-width blocks", .target_bytes = 216, .maximum_read_values = 9, .maximum_write_values = 18},
                                                      {.label = "overwide X tiles", .target_bytes = 64, .maximum_read_values = 4, .maximum_write_values = 2}}};

  for(const TransferCase& transferCase : transferCases)
  {
    DYNAMIC_SECTION(transferCase.label)
    {
      TransferCountingDataStore<int32> inputStore(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{0});
      TransferCountingDataStore<int32> outputStore(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{0});
      auto copyFromBufferResult = inputStore.copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
      SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);

      std::atomic_bool shouldCancel{false};
      IFilter::MessageHandler messageHandler{};
      MorphGradientScanline<int32> gradient{inputStore, outputStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, shouldCancel, messageHandler, transferCase.target_bytes};
      auto gradientResult = gradient();
      SIMPLNX_RESULT_REQUIRE_VALID(gradientResult);

      std::vector<int32> actual(k_TotalValues);
      auto copyIntoBufferResult = outputStore.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
      SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
      REQUIRE(actual == GradientOracle(input, k_DimX, k_DimY, k_DimZ, se));
      CAPTURE(transferCase.label, inputStore.maxReadValues(), outputStore.maxWriteValues(), outputStore.writtenValues());
      REQUIRE(inputStore.maxReadValues() == transferCase.maximum_read_values);
      REQUIRE(outputStore.maxWriteValues() == transferCase.maximum_write_values);
      REQUIRE(outputStore.writtenValues() == k_TotalValues);
    }
  }

  SECTION("empty structuring element uses bounded zero fills")
  {
    constexpr usize k_TargetBytes = 32;
    constexpr usize k_MaximumWriteValues = k_TargetBytes / sizeof(int32);
    const StructuringElement emptySe = MakeStructuringElement(KernelType::Annulus, {0, 0, 0});
    REQUIRE(emptySe.offsets.empty());

    TransferCountingDataStore<int32> inputStore(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{0});
    TransferCountingDataStore<int32> outputStore(ShapeType{k_DimZ, k_DimY, k_DimX}, ShapeType{1}, int32{7});
    auto copyFromBufferResult2 = inputStore.copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult2);

    std::atomic_bool shouldCancel{false};
    IFilter::MessageHandler messageHandler{};
    MorphGradientScanline<int32> gradient{inputStore, outputStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, emptySe, shouldCancel, messageHandler, k_TargetBytes};
    auto gradientResult2 = gradient();
    SIMPLNX_RESULT_REQUIRE_VALID(gradientResult2);

    std::vector<int32> actual(k_TotalValues);
    auto copyIntoBufferResult2 = outputStore.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult2);
    REQUIRE(actual == std::vector<int32>(k_TotalValues, 0));
    CAPTURE(inputStore.maxReadValues(), outputStore.maxWriteValues(), outputStore.writtenValues());
    REQUIRE(inputStore.maxReadValues() == 0);
    REQUIRE(outputStore.maxWriteValues() == k_MaximumWriteValues);
    REQUIRE(outputStore.writtenValues() == k_TotalValues);
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: fixed-input 2D route requires one output row to fit its allowance", "[NXImageProcessing][MorphologyEngine]")
{
  using image_processing::detail::CanUseFixedMorphologyInput2D;

  REQUIRE(CanUseFixedMorphologyInput2D(/*dimX=*/16, /*totalValues=*/48, /*inputCapacityValues=*/48, /*outputCapacityValues=*/16));
  REQUIRE_FALSE(CanUseFixedMorphologyInput2D(/*dimX=*/17, /*totalValues=*/17, /*inputCapacityValues=*/48, /*outputCapacityValues=*/16));
  REQUIRE_FALSE(CanUseFixedMorphologyInput2D(/*dimX=*/16, /*totalValues=*/49, /*inputCapacityValues=*/48, /*outputCapacityValues=*/16));
}

/**
 * @brief Reports an oversized tuple count without allocating the values.
 *
 * MakeMorphologySlabPlan reads only the store sizes. getSize() multiplies the two
 * virtual counts, so this stub makes the plane-overflow branch reachable.
 */
class OversizedVolumeDataStore : public DataStore<int32>
{
public:
  OversizedVolumeDataStore(usize reportedTupleCount)
  : DataStore<int32>({1}, {1}, 0)
  , m_ReportedShape({reportedTupleCount})
  {
  }

  const TupleShapeType& getTupleShape() const override
  {
    return m_ReportedShape;
  }

private:
  TupleShapeType m_ReportedShape;
};

TEST_CASE("NXImageProcessing::MorphologyEngine: slab planner validates dimensions and store sizes", "[NXImageProcessing][MorphologyEngine]")
{
  auto requireErrorCode = [](const Result<>& result, int32 code) {
    REQUIRE(result.invalid());
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors().front().code == code);
  };

  DataStore<int32> oneValueStore({1}, {1}, 0);
  image_processing::detail::MorphologySlabPlan plan;

  if constexpr(std::numeric_limits<usize>::max() > static_cast<usize>(std::numeric_limits<int64>::max()))
  {
    constexpr usize k_Int64Max = static_cast<usize>(std::numeric_limits<int64>::max());
    const Result<> signedRangeResult =
        image_processing::detail::MakeMorphologySlabPlan(oneValueStore, oneValueStore, SizeVec3Type{k_Int64Max + 1, 1, 1}, 0, image_processing::detail::k_MorphologySlabTargetBytes, plan);
    requireErrorCode(signedRangeResult, -8650);

    const Result<> volumeOverflowResult =
        image_processing::detail::MakeMorphologySlabPlan(oneValueStore, oneValueStore, SizeVec3Type{k_Int64Max, 3, 1}, 0, image_processing::detail::k_MorphologySlabTargetBytes, plan);
    requireErrorCode(volumeOverflowResult, -8651);

    OversizedVolumeDataStore hugeStore(k_Int64Max);
    const Result<> planeOverflowResult =
        image_processing::detail::MakeMorphologySlabPlan(hugeStore, hugeStore, SizeVec3Type{k_Int64Max, 1, 1}, 0, image_processing::detail::k_MorphologySlabTargetBytes, plan);
    requireErrorCode(planeOverflowResult, -8654);
  }

  DataStore<int32> sevenValueStore({7}, {1}, 0);
  DataStore<int32> eightValueStore({8}, {1}, 0);
  const Result<> inputMismatchResult =
      image_processing::detail::MakeMorphologySlabPlan(sevenValueStore, eightValueStore, SizeVec3Type{2, 2, 2}, 1, image_processing::detail::k_MorphologySlabTargetBytes, plan);
  requireErrorCode(inputMismatchResult, -8652);

  const Result<> outputMismatchResult =
      image_processing::detail::MakeMorphologySlabPlan(eightValueStore, sevenValueStore, SizeVec3Type{2, 2, 2}, 1, image_processing::detail::k_MorphologySlabTargetBytes, plan);
  requireErrorCode(outputMismatchResult, -8653);
}

TEST_CASE("NXImageProcessing::MorphologyEngine: slab planner bounds normal batches and retains required large-radius halo", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_DimX = 7;
  constexpr usize k_DimY = 5;
  constexpr usize k_DimZ = 8;
  constexpr usize k_SliceValues = k_DimX * k_DimY;
  constexpr usize k_PlaneBytes = k_SliceValues * sizeof(int32);
  DataStore<int32> inputStore({k_DimZ, k_DimY, k_DimX}, {1}, 0);
  DataStore<int32> outputStore({k_DimZ, k_DimY, k_DimX}, {1}, 0);
  image_processing::detail::MorphologySlabPlan plan;

  constexpr usize k_HappyTargetBytes = 8 * k_PlaneBytes;
  auto makeMorphologySlabPlanResult = image_processing::detail::MakeMorphologySlabPlan(inputStore, outputStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, 1, k_HappyTargetBytes, plan);
  SIMPLNX_RESULT_REQUIRE_VALID(makeMorphologySlabPlanResult);
  REQUIRE(plan.output_batch_depth == 3);
  REQUIRE(plan.max_input_depth == 5);
  REQUIRE((plan.output_batch_depth + plan.max_input_depth) * k_PlaneBytes <= k_HappyTargetBytes);

  constexpr usize k_NormalizedTargetBytes = 12 * k_PlaneBytes;
  auto makeMorphologySlabPlanResult2 = image_processing::detail::MakeMorphologySlabPlan(inputStore, outputStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, 1, k_NormalizedTargetBytes, plan);
  SIMPLNX_RESULT_REQUIRE_VALID(makeMorphologySlabPlanResult2);
  REQUIRE(plan.output_batch_depth == 4);
  REQUIRE(plan.max_input_depth == 6);

  constexpr usize k_OnePlaneTargetBytes = 2 * k_PlaneBytes;
  auto makeMorphologySlabPlanResult3 = image_processing::detail::MakeMorphologySlabPlan(inputStore, outputStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, 1, k_OnePlaneTargetBytes, plan);
  SIMPLNX_RESULT_REQUIRE_VALID(makeMorphologySlabPlanResult3);
  REQUIRE(plan.output_batch_depth == 1);

  constexpr usize k_LargeRadiusDimZ = 4;
  DataStore<int32> shallowInput({k_LargeRadiusDimZ, k_DimY, k_DimX}, {1}, 0);
  DataStore<int32> shallowOutput({k_LargeRadiusDimZ, k_DimY, k_DimX}, {1}, 0);
  constexpr usize k_LargeRadiusTargetBytes = 3 * k_PlaneBytes;
  auto makeMorphologySlabPlanResult4 =
      image_processing::detail::MakeMorphologySlabPlan(shallowInput, shallowOutput, SizeVec3Type{k_DimX, k_DimY, k_LargeRadiusDimZ}, 10, k_LargeRadiusTargetBytes, plan);
  SIMPLNX_RESULT_REQUIRE_VALID(makeMorphologySlabPlanResult4);
  REQUIRE(plan.output_batch_depth == 1);
  REQUIRE(plan.max_input_depth == k_LargeRadiusDimZ);
  REQUIRE((plan.output_batch_depth + plan.max_input_depth) * k_PlaneBytes > k_LargeRadiusTargetBytes);

  std::vector<int32> input(k_DimX * k_DimY * k_LargeRadiusDimZ);
  for(usize i = 0; i < input.size(); ++i)
  {
    input[i] = static_cast<int32>((i * 13) % 37);
  }
  auto copyFromBufferResult = shallowInput.copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
  const StructuringElement se = MakeStructuringElement(KernelType::Box, {1, 1, 10});
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};
  MorphScanline<int32> algorithm{shallowInput, shallowOutput, SizeVec3Type{k_DimX, k_DimY, k_LargeRadiusDimZ}, se, MorphOp::Dilate, shouldCancel, messageHandler, k_LargeRadiusTargetBytes};
  auto algorithmResult = algorithm();
  SIMPLNX_RESULT_REQUIRE_VALID(algorithmResult);
  std::vector<int32> actual(input.size());
  auto copyIntoBufferResult = shallowOutput.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(actual == Oracle(input, k_DimX, k_DimY, k_LargeRadiusDimZ, se, MorphOp::Dilate));
}

TEST_CASE("NXImageProcessing::MorphologyEngine: resident 8-bit plan requires complete dataset-scaled input and output memory", "[NXImageProcessing][MorphologyEngine][WorkingMemory]")
{
  constexpr usize k_DimX = 600;
  constexpr usize k_DimY = 450;
  constexpr usize k_DimZ = 128;
  constexpr usize k_ValueCount = k_DimX * k_DimY * k_DimZ;
  constexpr uint64 k_MiB = 1024ULL * 1024ULL;
  const SizeVec3Type dims{k_DimX, k_DimY, k_DimZ};

  auto requiredResult = image_processing::detail::CalculateMorphologyResidentWorkingMemoryBytes<uint8>(dims);
  SIMPLNX_RESULT_REQUIRE_VALID(requiredResult);
  REQUIRE(requiredResult.value() == 2 * k_ValueCount * sizeof(uint8));
  auto halfResult = image_processing::detail::CalculateMorphologyResidentWorkingMemoryBytes<uint8>(SizeVec3Type{k_DimX, k_DimY, k_DimZ / 2});
  SIMPLNX_RESULT_REQUIRE_VALID(halfResult);
  REQUIRE(halfResult.value() * 2 == requiredResult.value());
  auto calculateMorphologyResidentWorkingMemoryBytesResult = image_processing::detail::CalculateMorphologyResidentWorkingMemoryBytes<uint8>(SizeVec3Type{std::numeric_limits<usize>::max(), 2, 1});
  SIMPLNX_RESULT_REQUIRE_INVALID(calculateMorphologyResidentWorkingMemoryBytesResult);

  auto& manager = CacheMemoryBudgetManager::Instance();
  const uint64 previousBudget = manager.budgetBytes();
  manager.clear();
  manager.setBudgetBytes(128 * k_MiB);
  {
    auto allocationResult = image_processing::detail::ReserveMorphologyResidentWorkingMemory<uint8>(dims);
    SIMPLNX_RESULT_REQUIRE_VALID(allocationResult);
    REQUIRE_FALSE(allocationResult.value().holdsCompleteState());
    REQUIRE(allocationResult.value().reservation.sizeBytes() == 32 * k_MiB);
  }
  REQUIRE(manager.reservedWorkingMemoryBytes() == 0);

  manager.setBudgetBytes(512 * k_MiB);
  {
    auto allocationResult = image_processing::detail::ReserveMorphologyResidentWorkingMemory<uint8>(dims);
    SIMPLNX_RESULT_REQUIRE_VALID(allocationResult);
    REQUIRE(allocationResult.value().holdsCompleteState());
    REQUIRE(allocationResult.value().reservation.sizeBytes() == requiredResult.value());
  }
  REQUIRE(manager.reservedWorkingMemoryBytes() == 0);
  manager.setBudgetBytes(previousBudget);
}

TEST_CASE("NXImageProcessing::MorphologyEngine: resident flat fold is limited to moderate multi-plane neighborhoods", "[NXImageProcessing][MorphologyEngine][WorkingMemory]")
{
  const StructuringElement moderate = MakeStructuringElement(KernelType::Ball, {2, 2, 2});
  const StructuringElement large = MakeStructuringElement(KernelType::Ball, {3, 3, 3});

  REQUIRE(image_processing::detail::ShouldUseMorphologyResidentFlatFold(SizeVec3Type{600, 450, 128}, moderate));
  REQUIRE_FALSE(image_processing::detail::ShouldUseMorphologyResidentFlatFold(SizeVec3Type{600, 450, 1}, moderate));
  REQUIRE_FALSE(image_processing::detail::ShouldUseMorphologyResidentFlatFold(SizeVec3Type{600, 450, 128}, large));
}

TEST_CASE("NXImageProcessing::MorphologyEngine: flat-fold blocks map staged slabs and cropped rings to independent oracles", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr uint8 k_Foreground = 1;
  constexpr uint8 k_Background = 0;
  const StructuringElement se = MakeStructuringElement(KernelType::Ball, {2, 2, 2});
  std::atomic_bool shouldCancel{false};

  const auto extractBlock = [](const std::vector<uint8>& values, const SizeVec3Type& boundDims, const SizeVec3Type& outputOrigin, const SizeVec3Type& outputDims) {
    std::vector<uint8> block(outputDims[0] * outputDims[1] * outputDims[2]);
    for(usize localZ = 0; localZ < outputDims[2]; ++localZ)
    {
      for(usize localY = 0; localY < outputDims[1]; ++localY)
      {
        for(usize localX = 0; localX < outputDims[0]; ++localX)
        {
          block[FlatIndex(localX, localY, localZ, outputDims[0], outputDims[1])] =
              values[FlatIndex(outputOrigin[0] + localX, outputOrigin[1] + localY, outputOrigin[2] + localZ, boundDims[0], boundDims[1])];
        }
      }
    }
    return block;
  };

  SECTION("multi-plane slab uses the full X/Y output at a nonzero Z origin")
  {
    const SizeVec3Type boundDims{7, 6, 8};
    const SizeVec3Type outputOrigin{0, 0, 3};
    const SizeVec3Type outputDims{boundDims[0], boundDims[1], 2};
    constexpr usize k_StagedZLo = 1;
    constexpr usize k_StagedDepth = 6;
    const usize planeValues = boundDims[0] * boundDims[1];
    const std::vector<uint8> grayscaleVolume = MakePattern<uint8>(boundDims[0], boundDims[1], boundDims[2]);
    const std::vector<uint8> binaryVolume = MakeBinaryPattern<uint8>(boundDims[0], boundDims[1], boundDims[2]);
    const std::vector<uint8> grayscaleSlab(grayscaleVolume.cbegin() + static_cast<std::ptrdiff_t>(k_StagedZLo * planeValues),
                                           grayscaleVolume.cbegin() + static_cast<std::ptrdiff_t>((k_StagedZLo + k_StagedDepth) * planeValues));
    const std::vector<uint8> binarySlab(binaryVolume.cbegin() + static_cast<std::ptrdiff_t>(k_StagedZLo * planeValues),
                                        binaryVolume.cbegin() + static_cast<std::ptrdiff_t>((k_StagedZLo + k_StagedDepth) * planeValues));
    const usize outputValues = outputDims[0] * outputDims[1] * outputDims[2];

    std::vector<uint8> grayscaleDilate(outputValues, 255);
    std::vector<uint8> grayscaleErode(outputValues, 255);
    std::vector<uint8> gradient(outputValues, 255);
    std::vector<uint8> binaryDilate(outputValues, 255);
    std::vector<uint8> binaryErode(outputValues, 255);
    image_processing::detail::RunMorphologyFlatFoldBlock<uint8, true>(grayscaleSlab.data(), grayscaleDilate.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, shouldCancel);
    image_processing::detail::RunMorphologyFlatFoldBlock<uint8, false>(grayscaleSlab.data(), grayscaleErode.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, shouldCancel);
    image_processing::detail::RunMorphologyGradientFlatFoldBlock<uint8>(grayscaleSlab.data(), gradient.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, shouldCancel);
    image_processing::detail::RunBinaryMorphologyFlatFoldBlock<uint8, true>(binarySlab.data(), binaryDilate.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, k_Foreground, k_Background,
                                                                            false, shouldCancel);
    image_processing::detail::RunBinaryMorphologyFlatFoldBlock<uint8, false>(binarySlab.data(), binaryErode.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, k_Foreground, k_Background,
                                                                             false, shouldCancel);

    REQUIRE(grayscaleDilate == extractBlock(Oracle(grayscaleVolume, boundDims[0], boundDims[1], boundDims[2], se, MorphOp::Dilate), boundDims, outputOrigin, outputDims));
    REQUIRE(grayscaleErode == extractBlock(Oracle(grayscaleVolume, boundDims[0], boundDims[1], boundDims[2], se, MorphOp::Erode), boundDims, outputOrigin, outputDims));
    REQUIRE(gradient == extractBlock(GradientOracle(grayscaleVolume, boundDims[0], boundDims[1], boundDims[2], se), boundDims, outputOrigin, outputDims));
    REQUIRE(binaryDilate ==
            extractBlock(BinaryOracle(binaryVolume, boundDims[0], boundDims[1], boundDims[2], se, MorphOp::Dilate, k_Foreground, k_Background, false), boundDims, outputOrigin, outputDims));
    REQUIRE(binaryErode ==
            extractBlock(BinaryOracle(binaryVolume, boundDims[0], boundDims[1], boundDims[2], se, MorphOp::Erode, k_Foreground, k_Background, false), boundDims, outputOrigin, outputDims));
  }

  SECTION("one-plane cropped ring uses nonzero padded-space origins")
  {
    const SizeVec3Type boundDims{9, 8, 7};
    const SizeVec3Type outputOrigin{1, 1, 3};
    const SizeVec3Type outputDims{4, 3, 1};
    constexpr usize k_StagedZLo = 1;
    constexpr usize k_StagedDepth = 5;
    const usize planeValues = boundDims[0] * boundDims[1];
    const std::vector<uint8> grayscaleVolume = MakePattern<uint8>(boundDims[0], boundDims[1], boundDims[2]);
    const std::vector<uint8> binaryVolume = MakeBinaryPattern<uint8>(boundDims[0], boundDims[1], boundDims[2]);
    const std::vector<uint8> grayscaleRing(grayscaleVolume.cbegin() + static_cast<std::ptrdiff_t>(k_StagedZLo * planeValues),
                                           grayscaleVolume.cbegin() + static_cast<std::ptrdiff_t>((k_StagedZLo + k_StagedDepth) * planeValues));
    const std::vector<uint8> binaryRing(binaryVolume.cbegin() + static_cast<std::ptrdiff_t>(k_StagedZLo * planeValues),
                                        binaryVolume.cbegin() + static_cast<std::ptrdiff_t>((k_StagedZLo + k_StagedDepth) * planeValues));
    const usize outputValues = outputDims[0] * outputDims[1] * outputDims[2];

    std::vector<uint8> grayscaleDilate(outputValues, 255);
    std::vector<uint8> grayscaleErode(outputValues, 255);
    std::vector<uint8> gradient(outputValues, 255);
    std::vector<uint8> binaryDilate(outputValues, 255);
    std::vector<uint8> binaryErode(outputValues, 255);
    image_processing::detail::RunMorphologyFlatFoldBlock<uint8, true>(grayscaleRing.data(), grayscaleDilate.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, shouldCancel);
    image_processing::detail::RunMorphologyFlatFoldBlock<uint8, false>(grayscaleRing.data(), grayscaleErode.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, shouldCancel);
    image_processing::detail::RunMorphologyGradientFlatFoldBlock<uint8>(grayscaleRing.data(), gradient.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, shouldCancel);
    image_processing::detail::RunBinaryMorphologyFlatFoldBlock<uint8, true>(binaryRing.data(), binaryDilate.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, k_Foreground, k_Background,
                                                                            true, shouldCancel);
    image_processing::detail::RunBinaryMorphologyFlatFoldBlock<uint8, false>(binaryRing.data(), binaryErode.data(), boundDims, k_StagedZLo, outputDims, outputOrigin, se, k_Foreground, k_Background,
                                                                             true, shouldCancel);

    REQUIRE(grayscaleDilate == extractBlock(Oracle(grayscaleVolume, boundDims[0], boundDims[1], boundDims[2], se, MorphOp::Dilate), boundDims, outputOrigin, outputDims));
    REQUIRE(grayscaleErode == extractBlock(Oracle(grayscaleVolume, boundDims[0], boundDims[1], boundDims[2], se, MorphOp::Erode), boundDims, outputOrigin, outputDims));
    REQUIRE(gradient == extractBlock(GradientOracle(grayscaleVolume, boundDims[0], boundDims[1], boundDims[2], se), boundDims, outputOrigin, outputDims));
    REQUIRE(binaryDilate ==
            extractBlock(BinaryOracle(binaryVolume, boundDims[0], boundDims[1], boundDims[2], se, MorphOp::Dilate, k_Foreground, k_Background, true), boundDims, outputOrigin, outputDims));
    REQUIRE(binaryErode ==
            extractBlock(BinaryOracle(binaryVolume, boundDims[0], boundDims[1], boundDims[2], se, MorphOp::Erode, k_Foreground, k_Background, true), boundDims, outputOrigin, outputDims));
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: packed binary blocks match complete-volume independent oracles", "[NXImageProcessing][MorphologyEngine]")
{
  const std::array<bool, 2> boundaryModes = {false, true};
  const auto checkBothOperations = [&](const SizeVec3Type& boundDims, usize stagedZLo, usize stagedDepth, const SizeVec3Type& outputDims, const SizeVec3Type& outputOrigin,
                                       const StructuringElement& se, bool boundaryToForeground, const char* caseName) {
    CheckPackedBinaryMorphologyBlock<true>(boundDims, stagedZLo, stagedDepth, outputDims, outputOrigin, se, boundaryToForeground, caseName);
    CheckPackedBinaryMorphologyBlock<false>(boundDims, stagedZLo, stagedDepth, outputDims, outputOrigin, se, boundaryToForeground, caseName);
  };

  SECTION("full Box radius-1 volumes cross 64-bit word boundaries")
  {
    for(const usize dimX : {usize{63}, usize{64}, usize{65}})
    {
      const SizeVec3Type boundDims{dimX, 4, 3};
      const StructuringElement se = MakeStructuringElement(KernelType::Box, {1, 1, 1});
      for(const bool boundaryToForeground : boundaryModes)
      {
        checkBothOperations(boundDims, 0, boundDims[2], boundDims, SizeVec3Type{0, 0, 0}, se, boundaryToForeground, "full Box r1 word boundary");
      }
    }
  }

  SECTION("all kernel shapes use radius 2")
  {
    const SizeVec3Type boundDims{65, 6, 5};
    for(const KernelType kernel : {KernelType::Box, KernelType::Cross, KernelType::Ball, KernelType::Annulus})
    {
      const StructuringElement se = MakeStructuringElement(kernel, {2, 2, 2});
      for(const bool boundaryToForeground : boundaryModes)
      {
        checkBothOperations(boundDims, 0, boundDims[2], boundDims, SizeVec3Type{0, 0, 0}, se, boundaryToForeground, "full all-shape r2");
      }
    }
  }

  SECTION("asymmetric and zero-Z neighborhoods preserve multi-plane addressing")
  {
    const SizeVec3Type boundDims{67, 6, 5};
    for(const std::array<int32, 3>& radius : {std::array<int32, 3>{3, 1, 2}, std::array<int32, 3>{2, 2, 0}})
    {
      const StructuringElement se = MakeStructuringElement(KernelType::Box, radius);
      for(const bool boundaryToForeground : boundaryModes)
      {
        checkBothOperations(boundDims, 0, boundDims[2], boundDims, SizeVec3Type{0, 0, 0}, se, boundaryToForeground, "full asymmetric or zero-Z");
      }
    }
  }

  SECTION("cropped staged block reaches X Y and Z borders")
  {
    const SizeVec3Type boundDims{64, 6, 8};
    const SizeVec3Type outputOrigin{1, 0, 3};
    const SizeVec3Type outputDims{63, 6, 5};
    const StructuringElement se = MakeStructuringElement(KernelType::Box, {3, 1, 2});
    for(const bool boundaryToForeground : boundaryModes)
    {
      // The staged planes are global Z [1, 8). They contain every in-bounds neighbor needed
      // by output Z [3, 8), while the nonzero stage origin exposes local/global Z mapping.
      checkBothOperations(boundDims, 1, 7, outputDims, outputOrigin, se, boundaryToForeground, "cropped unaligned 63-wide staged block");
    }
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: packed binary rings retain logical planes across wrap", "[NXImageProcessing][MorphologyEngine]")
{
  const SizeVec3Type kBoundDims{65, 2, 8};
  constexpr BinaryMorphWordType k_TailMask = (BinaryMorphWordType{1} << 1) - BinaryMorphWordType{1};
  const image_processing::detail::PackedBinaryPlaneLayout layout = image_processing::detail::MakePackedBinaryPlaneLayout(kBoundDims);
  image_processing::detail::PackedBinaryRing ring(layout, 3);

  BinaryMorphWordType* plane4Ptr = ring.appendPlane(4);
  plane4Ptr[0] = BinaryMorphWordType{0x0123456789ABCDEF};
  plane4Ptr[1] = BinaryMorphWordType{0x13579BDF2468ACE0} & k_TailMask;
  plane4Ptr[2] = BinaryMorphWordType{0x0F0E0D0C0B0A0908};
  plane4Ptr[3] = BinaryMorphWordType{0x2468ACE013579BDF} & k_TailMask;

  BinaryMorphWordType* plane5Ptr = ring.appendPlane(5);
  plane5Ptr[0] = BinaryMorphWordType{0x89ABCDEF01234567};
  plane5Ptr[1] = BinaryMorphWordType{0xFEDCBA9876543211} & k_TailMask;
  plane5Ptr[2] = BinaryMorphWordType{0x76543210FEDCBA98};
  plane5Ptr[3] = BinaryMorphWordType{0xABCDEF0123456781} & k_TailMask;

  BinaryMorphWordType* plane6Ptr = ring.appendPlane(6);
  plane6Ptr[0] = BinaryMorphWordType{0x55AA55AA55AA55AA};
  plane6Ptr[1] = BinaryMorphWordType{0xAAAAAAAAAAAAAAAA} & k_TailMask;
  plane6Ptr[2] = BinaryMorphWordType{0xAA55AA55AA55AA55};
  plane6Ptr[3] = BinaryMorphWordType{0x5555555555555555} & k_TailMask;

  const image_processing::detail::PackedBinaryPlanesView initialView = ring.view();
  REQUIRE(initialView.z_lo == 4);
  REQUIRE(initialView.depth == 3);
  REQUIRE(initialView.capacity == 3);
  REQUIRE(initialView.head == 0);
  REQUIRE(initialView.words != nullptr);
  REQUIRE(initialView.layout.dim_x == 65);
  REQUIRE(initialView.layout.dim_y == 2);
  REQUIRE(initialView.layout.words_per_row == 2);
  REQUIRE(initialView.layout.plane_words == 4);
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(initialView, kBoundDims, 0, 0, 4, false) == BinaryMorphWordType{0x0123456789ABCDEF});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(initialView, kBoundDims, 0, 1, 4, false) == BinaryMorphWordType{0x0F0E0D0C0B0A0908});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(initialView, kBoundDims, 0, 0, 5, false) == BinaryMorphWordType{0x89ABCDEF01234567});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(initialView, kBoundDims, 0, 1, 5, false) == BinaryMorphWordType{0x76543210FEDCBA98});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(initialView, kBoundDims, 0, 0, 6, false) == BinaryMorphWordType{0x55AA55AA55AA55AA});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(initialView, kBoundDims, 0, 1, 6, false) == BinaryMorphWordType{0xAA55AA55AA55AA55});

  BinaryMorphWordType* plane7Ptr = ring.appendPlane(7);
  plane7Ptr[0] = BinaryMorphWordType{0x1111222233334444};
  plane7Ptr[1] = BinaryMorphWordType{0xFFFFFFFFFFFFFFFF} & k_TailMask;
  plane7Ptr[2] = BinaryMorphWordType{0x4444333322221111};
  plane7Ptr[3] = BinaryMorphWordType{0x0000000000000001} & k_TailMask;

  const image_processing::detail::PackedBinaryPlanesView wrappedView = ring.view();
  REQUIRE(wrappedView.z_lo == 5);
  REQUIRE(wrappedView.depth == 3);
  REQUIRE(wrappedView.capacity == 3);
  REQUIRE(wrappedView.head == 1);
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(wrappedView, kBoundDims, 0, 0, 5, false) == BinaryMorphWordType{0x89ABCDEF01234567});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(wrappedView, kBoundDims, 0, 1, 5, false) == BinaryMorphWordType{0x76543210FEDCBA98});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(wrappedView, kBoundDims, 0, 0, 6, false) == BinaryMorphWordType{0x55AA55AA55AA55AA});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(wrappedView, kBoundDims, 0, 1, 6, false) == BinaryMorphWordType{0xAA55AA55AA55AA55});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(wrappedView, kBoundDims, 0, 0, 7, false) == BinaryMorphWordType{0x1111222233334444});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(wrappedView, kBoundDims, 0, 1, 7, false) == BinaryMorphWordType{0x4444333322221111});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(wrappedView, kBoundDims, 1, 0, 5, false) ==
          ((BinaryMorphWordType{0x89ABCDEF01234567} >> 1) | ((BinaryMorphWordType{0xFEDCBA9876543211} & k_TailMask) << 63)));
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(wrappedView, kBoundDims, 0, 0, -1, false) == BinaryMorphWordType{0});
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(wrappedView, kBoundDims, 0, 0, 8, true) == std::numeric_limits<BinaryMorphWordType>::max());

  const StructuringElement boxRadiusOne = MakeStructuringElement(KernelType::Box, {1, 1, 1});
  std::vector<uint8> rawOutput(65ULL * 2, uint8{0xA5});
  std::vector<BinaryMorphWordType> packedOutput(layout.plane_words, BinaryMorphWordType{0xDEADBEEFDEADBEEF});
  std::atomic_bool shouldCancel{true};
  const bool rawCompleted = image_processing::detail::RunPrepackedBinaryMorphologyBlock<uint8, true>(wrappedView, rawOutput.data(), kBoundDims, SizeVec3Type{65, 2, 1}, SizeVec3Type{0, 0, 6},
                                                                                                     boxRadiusOne, uint8{1}, uint8{0}, false, shouldCancel);
  const bool packedCompleted =
      image_processing::detail::RunPrepackedBinaryMorphologyPlane<true>(wrappedView, packedOutput.data(), kBoundDims, SizeVec3Type{0, 0, 6}, boxRadiusOne, false, shouldCancel);
  REQUIRE_FALSE(rawCompleted);
  REQUIRE_FALSE(packedCompleted);
  REQUIRE(std::ranges::all_of(rawOutput, [](uint8 value) { return value == uint8{0xA5}; }));
  REQUIRE(std::ranges::all_of(packedOutput, [](BinaryMorphWordType value) { return value == BinaryMorphWordType{0xDEADBEEFDEADBEEF}; }));

  image_processing::detail::PackedBinaryRing onePlaneRing(layout, 1);
  BinaryMorphWordType* plane2Ptr = onePlaneRing.appendPlane(2);
  plane2Ptr[0] = BinaryMorphWordType{0x0000000000000001};
  plane2Ptr[1] = BinaryMorphWordType{0x0000000000000001} & k_TailMask;
  BinaryMorphWordType* plane3Ptr = onePlaneRing.appendPlane(3);
  plane3Ptr[0] = BinaryMorphWordType{0x8000000000000000};
  plane3Ptr[1] = BinaryMorphWordType{0x0000000000000000} & k_TailMask;

  const image_processing::detail::PackedBinaryPlanesView onePlaneView = onePlaneRing.view();
  REQUIRE(onePlaneView.z_lo == 3);
  REQUIRE(onePlaneView.depth == 1);
  REQUIRE(onePlaneView.capacity == 1);
  REQUIRE(onePlaneView.head == 0);
  REQUIRE(image_processing::detail::ExtractPackedBinaryWord(onePlaneView, kBoundDims, 0, 0, 3, false) == BinaryMorphWordType{0x8000000000000000});
}

TEST_CASE("NXImageProcessing::MorphologyEngine: pre-cancel preserves poisoned scanline outputs", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_DimX = 7;
  constexpr usize k_DimY = 5;
  constexpr usize k_DimZ = 4;
  constexpr usize k_VolumeValues = k_DimX * k_DimY * k_DimZ;
  constexpr int32 k_Poison = 42;
  DataStore<int32> inputStore({k_DimZ, k_DimY, k_DimX}, {1}, 0);
  DataStore<int32> morphStore({k_DimZ, k_DimY, k_DimX}, {1}, k_Poison);
  DataStore<int32> gradientStore({k_DimZ, k_DimY, k_DimX}, {1}, k_Poison);
  DataStore<int32> binaryStore({k_DimZ, k_DimY, k_DimX}, {1}, k_Poison);
  const StructuringElement se = MakeStructuringElement(KernelType::Ball, {1, 1, 1});
  std::atomic_bool shouldCancel{true};
  IFilter::MessageHandler messageHandler{};

  MorphScanline<int32> morphAlgorithm{inputStore, morphStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, MorphOp::Dilate, shouldCancel, messageHandler};
  MorphGradientScanline<int32> gradientAlgorithm{inputStore, gradientStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, shouldCancel, messageHandler};
  BinaryMorphScanline<int32> binaryAlgorithm{inputStore, binaryStore, SizeVec3Type{k_DimX, k_DimY, k_DimZ}, se, MorphOp::Erode, 1, 0, true, shouldCancel, messageHandler};
  auto morphAlgorithmResult = morphAlgorithm();
  SIMPLNX_RESULT_REQUIRE_VALID(morphAlgorithmResult);
  auto gradientAlgorithmResult = gradientAlgorithm();
  SIMPLNX_RESULT_REQUIRE_VALID(gradientAlgorithmResult);
  auto binaryAlgorithmResult = binaryAlgorithm();
  SIMPLNX_RESULT_REQUIRE_VALID(binaryAlgorithmResult);

  std::vector<int32> actual(k_VolumeValues);
  for(AbstractDataStore<int32>* storePtr : std::array<AbstractDataStore<int32>*, 3>{&morphStore, &gradientStore, &binaryStore})
  {
    auto copyIntoBufferResult = storePtr->copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
    REQUIRE(std::ranges::all_of(actual, [](int32 value) { return value == k_Poison; }));
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::MorphologyEngine: fused SafeBorder crop-subtract matches manual oracle", "[NXImageProcessing][MorphologyEngine]", uint8, int32, float32)
{
  using OrderType = image_processing::detail::CropSubtractOrder;

  SECTION("asymmetric 3D, original minus cropped")
  {
    RequireCropSubtractCase<TestType>(SizeVec3Type{5, 3, 2}, {1, 2, 1}, OrderType::OriginalMinusCropped, false);
  }
  SECTION("asymmetric 3D, cropped minus original")
  {
    RequireCropSubtractCase<TestType>(SizeVec3Type{5, 3, 2}, {1, 2, 1}, OrderType::CroppedMinusOriginal, false);
  }
  SECTION("2D with zero Z pad")
  {
    RequireCropSubtractCase<TestType>(SizeVec3Type{4, 3, 1}, {2, 1, 0}, OrderType::OriginalMinusCropped, false);
  }
  SECTION("zero radius")
  {
    RequireCropSubtractCase<TestType>(SizeVec3Type{3, 2, 2}, {0, 0, 0}, OrderType::CroppedMinusOriginal, false);
  }
  SECTION("original/output alias, original minus cropped")
  {
    RequireCropSubtractCase<TestType>(SizeVec3Type{5, 3, 2}, {1, 2, 1}, OrderType::OriginalMinusCropped, true);
  }
  SECTION("original/output alias, cropped minus original")
  {
    RequireCropSubtractCase<TestType>(SizeVec3Type{5, 3, 2}, {1, 2, 1}, OrderType::CroppedMinusOriginal, true);
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: fused SafeBorder crop-subtract honors pre-cancel", "[NXImageProcessing][MorphologyEngine]")
{
  constexpr usize k_DimX = 3;
  constexpr usize k_DimY = 2;
  constexpr usize k_DimZ = 2;
  const SizeVec3Type kDims{k_DimX, k_DimY, k_DimZ};
  constexpr std::array<usize, 3> k_Radius{1, 2, 1};
  constexpr usize k_PaddedX = k_DimX + 2 * k_Radius[0];
  constexpr usize k_PaddedY = k_DimY + 2 * k_Radius[1];
  constexpr usize k_PaddedZ = k_DimZ + 2 * k_Radius[2];
  constexpr int32 k_Poison = 73;
  DataStore<int32> paddedStore({k_PaddedZ, k_PaddedY, k_PaddedX}, {1}, 11);
  DataStore<int32> originalStore({k_DimZ, k_DimY, k_DimX}, {1}, 29);
  DataStore<int32> outputStore({k_DimZ, k_DimY, k_DimX}, {1}, k_Poison);
  std::atomic_bool shouldCancel{true};

  auto cropSubtractFromStoreResult =
      image_processing::detail::CropSubtractFromStore<int32>(paddedStore, originalStore, outputStore, kDims, k_Radius, image_processing::detail::CropSubtractOrder::CroppedMinusOriginal, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(cropSubtractFromStoreResult);

  std::vector<int32> actual(k_DimX * k_DimY * k_DimZ);
  auto copyIntoBufferResult = outputStore.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(std::ranges::all_of(actual, [](int32 value) { return value == k_Poison; }));
}

TEST_CASE("NXImageProcessing::MorphologyEngine: fused SafeBorder crop-subtract uses registered OOC stores", "[NXImageProcessing][MorphologyEngine]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(DataStorageMode::ForceOutOfCore, 0);
  constexpr usize k_DimX = 5;
  constexpr usize k_DimY = 3;
  constexpr usize k_DimZ = 2;
  const SizeVec3Type kDims{k_DimX, k_DimY, k_DimZ};
  constexpr std::array<usize, 3> k_Radius{1, 2, 1};
  constexpr usize k_PaddedX = k_DimX + 2 * k_Radius[0];
  constexpr usize k_PaddedY = k_DimY + 2 * k_Radius[1];
  constexpr usize k_PaddedZ = k_DimZ + 2 * k_Radius[2];
  constexpr usize k_Volume = k_DimX * k_DimY * k_DimZ;
  constexpr usize k_PaddedVolume = k_PaddedX * k_PaddedY * k_PaddedZ;

  DataStructure dataStructure;
  auto paddedStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Padded"}), {k_PaddedZ, k_PaddedY, k_PaddedX}, {1});
  auto originalStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Original"}), {k_DimZ, k_DimY, k_DimX}, {1});
  auto outputStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Output"}), {k_DimZ, k_DimY, k_DimX}, {1});
  REQUIRE(paddedStore != nullptr);
  REQUIRE(originalStore != nullptr);
  REQUIRE(outputStore != nullptr);

  const auto application = Application::Instance();
  REQUIRE(application != nullptr);
  if(application->getIOManager("HDF5-OOC") != nullptr)
  {
    REQUIRE(paddedStore->getStoreType() == IDataStore::StoreType::OutOfCore);
    REQUIRE(originalStore->getStoreType() == IDataStore::StoreType::OutOfCore);
    REQUIRE(outputStore->getStoreType() == IDataStore::StoreType::OutOfCore);
  }

  std::vector<int32> originalValues(k_Volume);
  std::vector<int32> paddedValues(k_PaddedVolume, -901);
  std::vector<int32> expected(k_Volume);
  for(usize z = 0; z < k_DimZ; ++z)
  {
    for(usize y = 0; y < k_DimY; ++y)
    {
      for(usize x = 0; x < k_DimX; ++x)
      {
        const usize index = FlatIndex(x, y, z, k_DimX, k_DimY);
        const usize paddedIndex = FlatIndex(x + k_Radius[0], y + k_Radius[1], z + k_Radius[2], k_PaddedX, k_PaddedY);
        originalValues[index] = static_cast<int32>(31 + index * 3);
        paddedValues[paddedIndex] = static_cast<int32>(originalValues[index] + (index * 7) % 13);
        expected[index] = paddedValues[paddedIndex] - originalValues[index];
      }
    }
  }
  auto copyFromBufferResult = originalStore->copyFromBuffer(0, nonstd::span<const int32>(originalValues.data(), originalValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
  auto copyFromBufferResult2 = paddedStore->copyFromBuffer(0, nonstd::span<const int32>(paddedValues.data(), paddedValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult2);

  std::atomic_bool shouldCancel{false};
  auto cropSubtractFromStoreResult = image_processing::detail::CropSubtractFromStore<int32>(*paddedStore, *originalStore, *outputStore, kDims, k_Radius,
                                                                                            image_processing::detail::CropSubtractOrder::CroppedMinusOriginal, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(cropSubtractFromStoreResult);
  std::vector<int32> actual(k_Volume);
  auto copyIntoBufferResult = outputStore->copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(actual == expected);
}

TEST_CASE("NXImageProcessing::MorphologyEngine: Kernel Radius flat-fold representability", "[NXImageProcessing][MorphologyEngine]")
{
  using namespace image_processing;
  SECTION("Delta exceeds int64")
  {
    StructuringElement se;
    se.radius = {0, 0, 1073741823};
    se.offsets = {{.dx = 0, .dy = 0, .dz = -1073741823}, {.dx = 0, .dy = 0, .dz = 1073741823}};
    const std::array<uint32, 3> radius = {0, 0, 1073741823};
    auto layout = ValidateMorphologyLayout({131072, 131072, 2}, radius, false, 1);
    SIMPLNX_RESULT_REQUIRE_VALID(layout);
    REQUIRE_FALSE(image_processing::detail::ShouldUseMorphologyResidentFlatFold({131072, 131072, 2}, se));
  }
  SECTION("Delta plus volume exceeds int64")
  {
    StructuringElement se;
    se.radius = {0, 0, 4};
    se.offsets = {{.dx = 0, .dy = 0, .dz = -4}, {.dx = 0, .dy = 0, .dz = 4}};
    const std::array<uint32, 3> radius = {0, 0, 4};
    auto layout = ValidateMorphologyLayout({usize{1} << 30, usize{1} << 30, 4}, radius, false, 1);
    SIMPLNX_RESULT_REQUIRE_VALID(layout);
    REQUIRE_FALSE(image_processing::detail::ShouldUseMorphologyResidentFlatFold({usize{1} << 30, usize{1} << 30, 4}, se));
  }
}

TEST_CASE("NXImageProcessing::MorphologyEngine: Kernel Radius layout before allocation", "[NXImageProcessing][MorphologyEngine]")
{
  const std::atomic_bool cancel = false;
  const IFilter::MessageHandler handler;
  SECTION("Safe Border volume")
  {
    DataStructure dataStructure;
    const auto inputPath = morph_test::BuildKernelRadiusMetadata(dataStructure, {3, 3, 1024});
    const auto geomPath = inputPath.getParent().getParent();
    const auto outputPath = inputPath.replaceName("Output");
    image_processing::StructuringElement se;
    se.radius = {100000000, 100000000, 0};
    // The invalid layout returns before resolving or allocating an output or scratch store.
    auto grayscale = image_processing::ExecuteMorphologyCompositeImageFilter(dataStructure, geomPath, inputPath, outputPath, se, image_processing::MorphCompositeOp::Closing, true, cancel, handler);
    SIMPLNX_RESULT_REQUIRE_INVALID(grayscale);
    REQUIRE(grayscale.errors().front().code == image_processing::k_MorphologyVolumeError);
    morph_test::RequireSingleGeometryContext(grayscale.errors().front().message, geomPath);
    auto binary =
        image_processing::ExecuteBinaryMorphologyCompositeImageFilter(dataStructure, geomPath, inputPath, outputPath, se, image_processing::BinaryCompositeOp::Closing, 5, 0, true, cancel, handler);
    SIMPLNX_RESULT_REQUIRE_INVALID(binary);
    REQUIRE(binary.errors().front().code == image_processing::k_MorphologyVolumeError);
    morph_test::RequireSingleGeometryContext(binary.errors().front().message, geomPath);
    REQUIRE_FALSE(dataStructure.containsData(outputPath));
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
  SECTION("All seven execution helpers")
  {
    DataStructure dataStructure;
    const auto inputPath = morph_test::BuildKernelRadiusMetadata(dataStructure, {static_cast<usize>(std::numeric_limits<int64>::max()) - 2, 1, 1});
    const auto geomPath = inputPath.getParent().getParent();
    const auto outputPath = inputPath.replaceName("Output");
    const auto se = image_processing::MakeStructuringElement(image_processing::KernelType::Box, {2, 0, 0});
    // These checks return before dispatch, so no algorithm-path witness or value store is needed.
    std::vector<Result<>> results;
    results.push_back(image_processing::ExecuteMorphologyImageFilter(dataStructure, geomPath, inputPath, outputPath, se, image_processing::MorphOp::Dilate, cancel, handler));
    results.push_back(image_processing::ExecuteObjectMorphologyImageFilter(dataStructure, geomPath, inputPath, outputPath, se, image_processing::ObjectMorphOp::Dilate, 5, 0, cancel, handler));
    results.push_back(image_processing::ExecuteBinaryMorphologyImageFilter(dataStructure, geomPath, inputPath, outputPath, se, image_processing::MorphOp::Dilate, 5, 0, false, cancel, handler));
    results.push_back(image_processing::ExecuteMorphologyCompositeImageFilter(dataStructure, geomPath, inputPath, outputPath, se, image_processing::MorphCompositeOp::Closing, true, cancel, handler));
    results.push_back(
        image_processing::ExecuteBinaryMorphologyCompositeImageFilter(dataStructure, geomPath, inputPath, outputPath, se, image_processing::BinaryCompositeOp::Closing, 5, 0, true, cancel, handler));
    results.push_back(image_processing::ExecuteReconstructionOpenCloseImageFilter(dataStructure, geomPath, inputPath, outputPath, se, image_processing::MorphOp::Erode, false, false, cancel, handler));
    results.push_back(image_processing::ExecuteBinaryOpeningByReconstructionImageFilter(dataStructure, geomPath, inputPath, outputPath, se, 5, 0, false, cancel, handler));
    for(usize i = 0; i < results.size(); ++i)
    {
      DYNAMIC_SECTION("Execution helper " << i)
      {
        const auto& result = results[i];
        SIMPLNX_RESULT_REQUIRE_INVALID(result);
        REQUIRE(result.errors().front().code == image_processing::k_MorphologyCoordinateError);
        morph_test::RequireSingleGeometryContext(result.errors().front().message, geomPath);
      }
    }
    REQUIRE_FALSE(dataStructure.containsData(outputPath));
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::Grayscale morphology: 2D out-of-plane Annulus passthrough", "[NXImageProcessing][MorphologyEngine]", GrayscaleDilateImageFilter, GrayscaleErodeImageFilter,
                   GrayscaleMorphologicalOpeningImageFilter, GrayscaleMorphologicalClosingImageFilter, MorphologicalGradientImageFilter, WhiteTopHatImageFilter, BlackTopHatImageFilter)
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const uint32 radiusZ = GENERATE(0, 1, 2);
  CAPTURE(radiusZ);
  DataStructure ds;
  const DataPath inputPath = morph_test::BuildMorphologyImage<uint8>(ds, 7, 3, 1);
  TestType filter;
  Arguments args;
  args.insertOrAssign(TestType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
  args.insertOrAssign(TestType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(TestType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  morph_test::DefaultKernelParamSetter<TestType>()(args, static_cast<uint64>(morph_test::KernelType::Annulus), {0, 0, radiusZ});
  if constexpr(std::is_same_v<TestType, GrayscaleMorphologicalOpeningImageFilter> || std::is_same_v<TestType, GrayscaleMorphologicalClosingImageFilter> ||
               std::is_same_v<TestType, WhiteTopHatImageFilter> || std::is_same_v<TestType, BlackTopHatImageFilter>)
  {
    args.insertOrAssign(TestType::k_SafeBorder_Key, std::make_any<bool>(GENERATE(false, true)));
  }
  auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  args.insertOrAssign(TestType::k_OutputImageArrayName_Key, std::make_any<std::string>("Empty"));
  morph_test::DefaultKernelParamSetter<TestType>()(args, static_cast<uint64>(morph_test::KernelType::Annulus), {0, 0, 0});
  auto emptyResult = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(emptyResult.result);
  const UInt8ArrayType* emptyPtr = nullptr;
  REQUIRE_NOTHROW(emptyPtr = &ds.getDataRefAs<UInt8ArrayType>(inputPath.replaceName("Empty")));
  const UInt8ArrayType* inputPtr = nullptr;
  const UInt8ArrayType* outputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &ds.getDataRefAs<UInt8ArrayType>(inputPath));
  REQUIRE_NOTHROW(outputPtr = &ds.getDataRefAs<UInt8ArrayType>(inputPath.replaceName("Output")));
  for(usize i = 0; i < 21; ++i)
  {
    CAPTURE(i);
    REQUIRE((*outputPtr)[i] == (*emptyPtr)[i]);
    if constexpr(std::is_same_v<TestType, MorphologicalGradientImageFilter> || std::is_same_v<TestType, WhiteTopHatImageFilter> || std::is_same_v<TestType, BlackTopHatImageFilter>)
    {
      REQUIRE((*outputPtr)[i] == 0);
    }
    else
    {
      REQUIRE((*outputPtr)[i] == (*inputPtr)[i]);
    }
  }
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("NXImageProcessing::MorphologyEngine: 2D out-of-plane Annulus composite pipeline", "[NXImageProcessing][MorphologyEngine]")
{
  const bool safeBorder = GENERATE(false, true);
  const auto firstOp = GENERATE(MorphOp::Erode, MorphOp::Dilate);
  const auto outputMode = GENERATE(image_processing::detail::MorphologyCompositeOutputMode::Morphology, image_processing::detail::MorphologyCompositeOutputMode::OriginalMinusMorphology,
                                   image_processing::detail::MorphologyCompositeOutputMode::MorphologyMinusOriginal);
  const uint32 radiusZ = GENERATE(0, 1, 2);
  CAPTURE(safeBorder, firstOp, outputMode, radiusZ);
  const SizeVec3Type dims{7, 3, 1};
  std::vector<uint8> values(21);
  for(usize i = 0; i < values.size(); ++i)
  {
    values[i] = static_cast<uint8>(3 + (i * 17) % 251);
  }
  auto input = MakeStore(values, 7, 3, 1);
  auto output = MakeStore(std::vector<uint8>(21, 99), 7, 3, 1);
  const auto se = MakeStructuringElement(KernelType::Annulus, {0, 0, static_cast<int32>(radiusZ)});
  auto bytes = CalculateMorphologyCompositePipelineWorkingMemoryBytes<uint8>(dims, se, safeBorder);
  SIMPLNX_RESULT_REQUIRE_VALID(bytes);
  const std::atomic_bool shouldCancel = false;
  auto result =
      ApplyMorphologyCompositePipeline<uint8>(input, output, dims, se, firstOp, firstOp == MorphOp::Erode ? MorphOp::Dilate : MorphOp::Erode, safeBorder, outputMode, shouldCancel, bytes.value());
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  for(usize i = 0; i < values.size(); ++i)
  {
    CAPTURE(i);
    const uint8 expected = outputMode == image_processing::detail::MorphologyCompositeOutputMode::Morphology ? values[i] : 0;
    REQUIRE(output.getValue(i) == expected);
  }
}
