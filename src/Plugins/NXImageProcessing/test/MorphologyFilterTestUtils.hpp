#pragma once

#include <catch2/catch.hpp>

#include "ItkGoldenTestUtils.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/MorphologyEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/StructuringElement.hpp"

#include <nonstd/span.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace morph_test
{
using namespace nx::core;
using nx::core::image_processing::KernelType;
using nx::core::image_processing::MakeStructuringElement;
using nx::core::image_processing::MorphOp;
using nx::core::image_processing::SEOffset;
using nx::core::image_processing::StructuringElement;

//------------------------------------------------------------------------------
// simplnx flat index for voxel (x,y,z): X fastest-moving, then Y, then Z.
inline usize FlatIndex(usize x, usize y, usize z, usize dimX, usize dimY)
{
  return z * (dimY * dimX) + y * dimX + x;
}

/**
 * @brief Builds an ImageGeom "Image Geometry" (dims dimX x dimY x dimZ) with cell AttributeMatrix "CellData"
 *        and a scalar cell array "Input" of element type T, filled with a deterministic non-monotonic pattern
 *        (a gradient + coarse checkerboard + pseudo-noise, all in [0,199] so it is representable in every
 *        scalar type). Non-monotonic so the morphology winner varies per voxel and is not a fixed neighbor.
 *        Returns the input array DataPath; the geometry and cell-data-matrix paths derive from it.
 */
template <class T>
inline DataPath BuildMorphologyImage(DataStructure& dataStructure, usize dimX, usize dimY, usize dimZ)
{
  const ShapeType cellShape = {dimZ, dimY, dimX};
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({dimX, dimY, dimZ});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType::FromStorage(cellShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, inputPath, cellShape, {1});
  auto* arrayPtr = DataArray<T>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  auto& ref = arrayPtr->getDataStoreRef();

  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        const usize gradient = x + 2 * y + 3 * z;
        const usize block = (((x / 4) + (y / 4) + (z / 4)) % 2 == 0) ? 0 : 41;
        const usize noise = (x * 131 + y * 57 + z * 29) % 37;
        const usize value = (gradient + block + noise) % 200;
        ref.setValue(FlatIndex(x, y, z, dimX, dimY), static_cast<T>(value));
      }
    }
  }
  return inputPath;
}

/**
 * @brief Builds an ImageGeom "Image Geometry" (dim^3) with cell AttributeMatrix "CellData" and a scalar cell
 *        array "Input" of integer element type T, filled via BULK copyFromBuffer (never a per-element setValue
 *        loop, so it is fast for large out-of-core volumes) with a STRICTLY binary pattern: a coarse
 *        8-voxel-block 3D checkerboard alternates @p foreground / @p background (only those two values, as the
 *        binary morphology filters require). The blocks are far larger than any test radius, so solid
 *        all-foreground and all-background windows exist (exercising both the Dilate any() and Erode all()
 *        branches). Returns the input array DataPath.
 */
template <class T>
inline DataPath BuildBinaryPatternImage(DataStructure& dataStructure, usize dim, T foreground, T background)
{
  const ShapeType cellShape = {dim, dim, dim};
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({dim, dim, dim});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType::FromStorage(cellShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, inputPath, cellShape, {1});
  auto* arrayPtr = DataArray<T>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  auto& ref = arrayPtr->getDataStoreRef();

  const usize total = ref.getSize();
  constexpr usize k_ChunkValues = 65536;
  auto buffer = std::make_unique<T[]>(k_ChunkValues);
  for(usize start = 0; start < total; start += k_ChunkValues)
  {
    const usize count = std::min(k_ChunkValues, total - start);
    for(usize i = 0; i < count; ++i)
    {
      const usize flatIndex = start + i;
      const usize x = flatIndex % dim;
      const usize y = (flatIndex / dim) % dim;
      const usize z = flatIndex / (dim * dim);
      buffer[i] = (((x / 8) + (y / 8) + (z / 8)) % 2 == 0) ? foreground : background;
    }
    Result<> writeResult = ref.copyFromBuffer(start, nonstd::span<const T>(buffer.get(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }
  return inputPath;
}

/**
 * @brief Builds an ImageGeom "Image Geometry" (dimX x dimY x dimZ) with cell AttributeMatrix "CellData" and a
 *        scalar cell array "Input" of integer element type T holding a STRICTLY binary label pattern -- only
 *        @p foreground and @p background values, arranged as a coarse 4-voxel-block 3D checkerboard so the
 *        image has solid foreground regions (surviving windows for erosion), solid background regions, and
 *        many fg/bg boundaries (so dilation/erosion meaningfully change values). Returns the input array path.
 *
 * A strictly binary input is REQUIRED: this plugin's binary morphology façade accepts a strictly
 * {foreground, background} image, and it emits one. The façade's binary-input safeguard REJECTS a non-binary
 * (multi-label) input at execution. Each filter's "Rejects non-binary input at execute" test covers that path.
 */
template <class T>
inline DataPath BuildBinaryLabelImage(DataStructure& dataStructure, usize dimX, usize dimY, usize dimZ, T foreground, T background)
{
  const ShapeType cellShape = {dimZ, dimY, dimX};
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({dimX, dimY, dimZ});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType::FromStorage(cellShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, inputPath, cellShape, {1});
  auto* arrayPtr = DataArray<T>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  auto& ref = arrayPtr->getDataStoreRef();

  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        const bool on = (((x / 4) + (y / 4) + (z / 4)) % 2 == 0);
        ref.setValue(FlatIndex(x, y, z, dimX, dimY), on ? foreground : background);
      }
    }
  }
  return inputPath;
}

/**
 * @brief Sets the KernelType (ChoicesParameter, uint64) + KernelRadius (VectorUInt32) on a shared Arguments.
 *        Injected into the parity/oracle helpers so Task 6's composite morphology filters (Open/Close/...),
 *        which share the same kernel-parameter shape, can reuse the exact same driver with their own keys.
 */
using KernelParamSetterType = std::function<void(Arguments&, uint64 kernelType, const std::vector<uint32>& radius)>;

/**
 * @brief Default kernel-parameter setter for any filter exposing k_KernelType_Key / k_KernelRadius_Key with
 *        the grayscale-morphology semantics (a ChoicesParameter index + an X/Y/Z uint32 radius).
 */
template <class NewFilterT>
inline KernelParamSetterType DefaultKernelParamSetter()
{
  return [](Arguments& args, uint64 kernelType, const std::vector<uint32>& radius) {
    args.insertOrAssign(NewFilterT::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(kernelType)));
    args.insertOrAssign(NewFilterT::k_KernelRadius_Key, std::make_any<VectorUInt32ParameterType::ValueType>(radius));
  };
}

/**
 * @brief Kernel-parameter setter for the COMPOSITE morphology filters, which additionally expose a
 *        Safe Border bool (@c k_SafeBorder_Key). Sets kernel type + radius like @ref DefaultKernelParamSetter
 *        and pins Safe Border to @p safeBorder. Pass @c false to validate the skip-OOB composition oracle.
 */
template <class NewFilterT>
inline KernelParamSetterType CompositeKernelParamSetter(bool safeBorder)
{
  return [safeBorder](Arguments& args, uint64 kernelType, const std::vector<uint32>& radius) {
    args.insertOrAssign(NewFilterT::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(kernelType)));
    args.insertOrAssign(NewFilterT::k_KernelRadius_Key, std::make_any<VectorUInt32ParameterType::ValueType>(radius));
    args.insertOrAssign(NewFilterT::k_SafeBorder_Key, std::make_any<bool>(safeBorder));
  };
}

/**
 * @brief Kernel-parameter setter for the BINARY morphology filters (Binary Dilate/Erode), which additionally
 *        expose Foreground/Background (Float64) and Boundary To Foreground (Bool). Sets kernel type + radius
 *        like @ref DefaultKernelParamSetter and pins the foreground/background values and the boundary mode.
 *        Task 5's binary composites reuse it (same kernel + fg/bg/boundary shape).
 */
template <class NewFilterT>
inline KernelParamSetterType BinaryKernelParamSetter(float64 foreground, float64 background, bool boundaryToForeground)
{
  return [foreground, background, boundaryToForeground](Arguments& args, uint64 kernelType, const std::vector<uint32>& radius) {
    args.insertOrAssign(NewFilterT::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(kernelType)));
    args.insertOrAssign(NewFilterT::k_KernelRadius_Key, std::make_any<VectorUInt32ParameterType::ValueType>(radius));
    args.insertOrAssign(NewFilterT::k_ForegroundValue_Key, std::make_any<float64>(foreground));
    args.insertOrAssign(NewFilterT::k_BackgroundValue_Key, std::make_any<float64>(background));
    args.insertOrAssign(NewFilterT::k_BoundaryToForeground_Key, std::make_any<bool>(boundaryToForeground));
  };
}

//------------------------------------------------------------------------------
/**
 * @brief Preflight-rejection check for a MULTI-COMPONENT (non-scalar) input. Builds a valid ImageGeom
 *        "Image Geometry" + cell AttributeMatrix "CellData" holding a 3-component cell array "Input" of element
 *        type T -- its tuple count still equals the geometry's cell count, so the ONLY preflight violation is
 *        the non-scalar component count. Points @p NewFilterT at that array, sets otherwise-valid geom/input/
 *        output + kernel arguments via @p setKernelParams (Box r{1,1,1}), and asserts preflight is INVALID with
 *        @p expectedErrorCode from component-shape validation.
 */
template <class NewFilterT, class T>
inline void RequirePreflightRejectsNonScalar(int32 expectedErrorCode, const KernelParamSetterType& setKernelParams)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dim = 4;
  const ShapeType cellShape = {k_Dim, k_Dim, k_Dim};
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({k_Dim, k_Dim, k_Dim});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType::FromStorage(cellShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, inputPath, cellShape, {3}); // 3-component (non-scalar)
  DataArray<T>::Create(dataStructure, "Input", store, cellAmPtr->getId());

  NewFilterT filter;
  Arguments args;
  args.insertOrAssign(NewFilterT::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(NewFilterT::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(NewFilterT::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  setKernelParams(args, static_cast<uint64>(KernelType::Box), {1, 1, 1});

  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().front().code == expectedErrorCode);
}

//------------------------------------------------------------------------------
// A single (radius, image-dims) parity configuration (the kernel shape is iterated separately).
struct MorphCase
{
  const char* label;
  std::vector<uint32> radius;
  usize dim_x;
  usize dim_y;
  usize dim_z;
};

namespace detail
{
// Drives @p filter with a shared Arguments over the standard geom/input/output keys plus the injected kernel
// parameters. The function then requires that preflight and execute succeed. It reads the key constants from
// NewFilterT.
template <class NewFilterT>
inline void RunFilter(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, uint64 kernelType, const std::vector<uint32>& radius, const KernelParamSetterType& setKernelParams)
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(NewFilterT::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(NewFilterT::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(NewFilterT::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  setKernelParams(args, kernelType, radius);
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}
} // namespace detail

/**
 * @brief Computed-expected check for ANY kernel shape, including Annulus and a zero-radius axis. Runs
 *        @p NewFilterT with @p kernelType at @p radius and asserts the output equals an INDEPENDENT oracle:
 *        for each voxel,
 *        gather the in-bounds neighbors of MakeStructuringElement(kernelType, radius) (skip-OOB boundary) and
 *        fold by max (Dilate) / min (Erode). Grayscale morphology only selects an existing input value, so
 *        exact equality holds for float types too. Storage is forced in-core (small correctness image).
 *
 * @pre @p kernelType + @p radius must yield a NON-empty structuring element. A degenerate empty SE (e.g.
 *      Annulus {0,0,0}) triggers the engine's passthrough (output == input), which this max/min oracle does
 *      NOT model -- use @ref RunMorphologyEmptySEPassthrough for that path instead.
 */
template <class NewFilterT, class T>
inline void RunMorphologyComputedExpected(const std::function<DataPath(DataStructure&, usize, usize, usize)>& buildImage, usize dimX, usize dimY, usize dimZ, KernelType kernelType,
                                          const std::array<int32, 3>& radius, MorphOp op, const KernelParamSetterType& setKernelParams)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = buildImage(dataStructure, dimX, dimY, dimZ);

  // Snapshot the input BEFORE running the filter (the filter writes a separate Output array, but read the
  // input independently so the oracle never depends on filter state).
  const auto& inStore = dataStructure.getDataRefAs<DataArray<T>>(inputPath).getDataStoreRef();
  std::vector<T> input(inStore.getSize());
  for(usize i = 0; i < input.size(); ++i)
  {
    input[i] = inStore.getValue(i);
  }

  NewFilterT filter;
  detail::RunFilter<NewFilterT>(filter, dataStructure, inputPath, static_cast<uint64>(kernelType), {static_cast<uint32>(radius[0]), static_cast<uint32>(radius[1]), static_cast<uint32>(radius[2])},
                                setKernelParams);

  // Independent oracle over the SAME offsets, but a plain triple-loop with explicit OOB skipping --
  // structurally independent of the engine's slab streaming / moving histogram.
  const StructuringElement se = MakeStructuringElement(kernelType, radius);
  REQUIRE_FALSE(se.offsets.empty()); // guard: this oracle does not model the empty-SE passthrough
  const bool dilate = (op == MorphOp::Dilate);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<T>>(outputPath).getDataStoreRef();

  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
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
          const T v = input[FlatIndex(static_cast<usize>(nx), static_cast<usize>(ny), static_cast<usize>(nz), dimX, dimY)];
          acc = dilate ? std::max(acc, v) : std::min(acc, v);
        }
        const usize idx = FlatIndex(x, y, z, dimX, dimY);
        INFO("radius={" << radius[0] << "," << radius[1] << "," << radius[2] << "} op=" << (dilate ? "Dilate" : "Erode") << " voxel=(" << x << "," << y << "," << z << ")");
        REQUIRE(outStore.getValue(idx) == acc);
      }
    }
  }
}

//------------------------------------------------------------------------------
/**
 * @brief Independent BINARY-morphology oracle. For each output voxel it iterates the SE offsets and computes
 *        fgCount = (# in-bounds neighbors == @p fg) + (# out-of-bounds neighbors iff @p boundaryToForeground),
 *        then emits Dilate = (fgCount > 0 ? fg : bg) and Erode = (fgCount == |SE| ? fg : bg). This is the same
 *        semantics the engine's validated BinaryOracle uses, factored into the shared test util so the filter
 *        tests (and Task 5's binary composites) can assert against it. Deliberately a plain triple-loop with
 *        explicit OOB handling, structurally independent of the engine's slab streaming / moving accumulator,
 *        and equality-based so a neighbor that is neither fg nor bg correctly counts as non-foreground.
 *
 * @pre @p se has a non-empty offset list (the empty-SE passthrough is a distinct engine path).
 */
template <class T>
inline std::vector<T> BinaryMorphologyFgOracle(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const StructuringElement& se, MorphOp op, T fg, T bg, bool boundaryToForeground)
{
  const bool dilate = (op == MorphOp::Dilate);
  const usize numOffsets = se.offsets.size();
  std::vector<T> output(input.size());
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        usize fgCount = 0;
        for(const SEOffset& off : se.offsets)
        {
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
          if(input[FlatIndex(static_cast<usize>(nx), static_cast<usize>(ny), static_cast<usize>(nz), dimX, dimY)] == fg)
          {
            ++fgCount;
          }
        }
        const bool isForeground = dilate ? fgCount > 0 : fgCount == numOffsets;
        output[FlatIndex(x, y, z, dimX, dimY)] = isForeground ? fg : bg;
      }
    }
  }
  return output;
}

/**
 * @brief The composite binary-morphology operation a binary composite filter computes; mirrors the façade's
 *        BinaryCompositeOp but kept local so the test util does not depend on the façade header.
 */
enum class BinaryCompositeKind
{
  Opening,
  Closing
};

//------------------------------------------------------------------------------
/**
 * @brief Independent computed-expected oracle for a COMPOSITE binary-morphology filter, composed from two
 *        @ref BinaryMorphologyFgOracle passes (the same fg-count SE-gather the primitive oracle uses):
 *          - Opening = binaryErode(boundaryToForeground=true) then binaryDilate(boundaryToForeground=false)
 *          - Closing = binaryDilate(boundaryToForeground=false) then binaryErode(boundaryToForeground=true)
 *        Both passes write @p bg for non-foreground voxels; for a valid Closing input @p bg is the filter's
 *        internal background (0, or the type max when @p fg is 0), which the caller passes explicitly. This
 *        models the NON-padded composition (SafeBorder == false for Closing; Opening never pads), so a
 *        Closing caller MUST drive the filter with Safe Border == false. The SafeBorder cross-storage OOC
 *        check validates the padded SafeBorder == true convention.
 *
 * @pre @p se has a non-empty offset list (the empty-SE passthrough is a distinct engine path).
 */
template <class T>
inline std::vector<T> BinaryMorphologyCompositeFgOracle(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const StructuringElement& se, BinaryCompositeKind kind, T fg, T bg)
{
  if(kind == BinaryCompositeKind::Opening)
  {
    const std::vector<T> eroded = BinaryMorphologyFgOracle<T>(input, dimX, dimY, dimZ, se, MorphOp::Erode, fg, bg, /*boundaryToForeground=*/true);
    return BinaryMorphologyFgOracle<T>(eroded, dimX, dimY, dimZ, se, MorphOp::Dilate, fg, bg, /*boundaryToForeground=*/false);
  }
  const std::vector<T> dilated = BinaryMorphologyFgOracle<T>(input, dimX, dimY, dimZ, se, MorphOp::Dilate, fg, bg, /*boundaryToForeground=*/false);
  return BinaryMorphologyFgOracle<T>(dilated, dimX, dimY, dimZ, se, MorphOp::Erode, fg, bg, /*boundaryToForeground=*/true);
}

/**
 * @brief Computed-expected check for a COMPOSITE binary-morphology filter (Opening/Closing), the binary
 *        analogue of @ref RunMorphologyCompositeComputedExpected. Builds a binary image via @p buildImage,
 *        runs @p NewFilterT with @p kernelType at @p radius (its kernel/fg[/bg][/safeBorder] parameters set by
 *        @p setKernelParams), and asserts the output equals the INDEPENDENT @ref BinaryMorphologyCompositeFgOracle.
 *        The oracle models the NON-padded composition, so a Closing caller MUST drive Safe Border == false
 *        (Opening never pads). The oracle covers every kernel, including Annulus and a zero-radius axis.
 *        Storage is forced in-core (small image).
 *
 * @p bg is the background the oracle writes for non-foreground voxels: the user Background Value for Opening,
 * or the filter's internal background (0, or the type max when @p fg is 0) for Closing; it MUST equal the
 * background value present in the @p buildImage input.
 *
 * @pre @p kernelType + @p radius yield a NON-empty structuring element.
 */
template <class NewFilterT, class T>
inline void RunBinaryMorphologyCompositeComputedExpected(const std::function<DataPath(DataStructure&, usize, usize, usize)>& buildImage, usize dimX, usize dimY, usize dimZ, KernelType kernelType,
                                                         const std::array<int32, 3>& radius, BinaryCompositeKind kind, T fg, T bg, const KernelParamSetterType& setKernelParams)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = buildImage(dataStructure, dimX, dimY, dimZ);

  // Snapshot the input independently of the filter (which writes a separate "Output" array).
  const auto& inStore = dataStructure.getDataRefAs<DataArray<T>>(inputPath).getDataStoreRef();
  std::vector<T> input(inStore.getSize());
  for(usize i = 0; i < input.size(); ++i)
  {
    input[i] = inStore.getValue(i);
  }

  NewFilterT filter;
  detail::RunFilter<NewFilterT>(filter, dataStructure, inputPath, static_cast<uint64>(kernelType), {static_cast<uint32>(radius[0]), static_cast<uint32>(radius[1]), static_cast<uint32>(radius[2])},
                                setKernelParams);

  const StructuringElement se = MakeStructuringElement(kernelType, radius);
  REQUIRE_FALSE(se.offsets.empty()); // guard: this oracle does not model the empty-SE passthrough

  const std::vector<T> expected = BinaryMorphologyCompositeFgOracle<T>(input, dimX, dimY, dimZ, se, kind, fg, bg);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<T>>(outputPath).getDataStoreRef();
  REQUIRE(outStore.getSize() == expected.size());
  for(usize i = 0; i < expected.size(); ++i)
  {
    INFO("binary composite computed-expected index=" << i);
    REQUIRE(outStore.getValue(i) == expected[i]);
  }
}

//------------------------------------------------------------------------------
/**
 * @brief Single skip-OOB structuring-element fold over a flat input buffer: for each voxel, gather the
 *        in-bounds SE neighbors (dropping out-of-image ones) and fold by max (Dilate) or min (Erode).
 *        This is the SAME independent oracle primitive @ref RunMorphologyComputedExpected asserts against,
 *        factored out so the composite oracle below can COMPOSE it (open/close/tophat/gradient are just two
 *        folds plus a subtract). Returns a full dimX*dimY*dimZ buffer. Grayscale morphology only ever selects
 *        an existing input value, so this is exact for float types too.
 *
 * @pre @p se has a non-empty offset list (the empty-SE passthrough is a distinct engine path).
 */
template <class T>
inline std::vector<T> MorphologyFoldOracle(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const StructuringElement& se, MorphOp op)
{
  const bool dilate = (op == MorphOp::Dilate);
  std::vector<T> output(input.size());
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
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
          const T v = input[FlatIndex(static_cast<usize>(nx), static_cast<usize>(ny), static_cast<usize>(nz), dimX, dimY)];
          acc = dilate ? std::max(acc, v) : std::min(acc, v);
        }
        output[FlatIndex(x, y, z, dimX, dimY)] = acc;
      }
    }
  }
  return output;
}

/**
 * @brief The composite grayscale-morphology operation a composite filter computes; mirrors the façade's
 *        MorphCompositeOp but kept local so the test util does not depend on the façade header.
 */
enum class CompositeKind
{
  Opening,
  Closing,
  WhiteTopHat,
  BlackTopHat,
  Gradient
};

/**
 * @brief Computed-expected check for a COMPOSITE morphology filter (Opening/Closing/WhiteTopHat/BlackTopHat/
 *        Gradient). Runs @p NewFilterT with @p kernelType at @p radius and asserts the output equals an
 *        INDEPENDENT oracle composed from @ref MorphologyFoldOracle (the same skip-OOB SE-gather the
 *        primitive oracle uses) plus, for the difference forms, an elementwise subtract:
 *          - Opening     = Dilate(Erode(in));  Closing = Erode(Dilate(in))
 *          - WhiteTopHat = in - Opening(in);    BlackTopHat = Closing(in) - in
 *          - Gradient    = Dilate(in) - Erode(in)
 *        Equality is EXACT: each fold selects an existing value and the subtract is a single exact op
 *        (integer differences are exact; float differences here are a single exact operation). Storage is
 *        forced in-core (small correctness image). The oracle covers every kernel, including Annulus and a
 *        zero-radius axis.
 *
 * The oracle models the skip-OOB (extremum-fill at the true image edge) composition, i.e. SafeBorder == false.
 * The caller MUST therefore drive the filter with Safe Border set false (pass @ref CompositeKernelParamSetter
 * with @c safeBorder=false as @p setKernelParams).
 *
 * @pre @p kernelType + @p radius must yield a NON-empty structuring element.
 */
template <class NewFilterT, class T>
inline void RunMorphologyCompositeComputedExpected(const std::function<DataPath(DataStructure&, usize, usize, usize)>& buildImage, usize dimX, usize dimY, usize dimZ, KernelType kernelType,
                                                   const std::array<int32, 3>& radius, CompositeKind kind, const KernelParamSetterType& setKernelParams)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = buildImage(dataStructure, dimX, dimY, dimZ);

  // Snapshot the input independently of the filter (which writes a separate "Output" array).
  const auto& inStore = dataStructure.getDataRefAs<DataArray<T>>(inputPath).getDataStoreRef();
  std::vector<T> input(inStore.getSize());
  for(usize i = 0; i < input.size(); ++i)
  {
    input[i] = inStore.getValue(i);
  }

  NewFilterT filter;
  detail::RunFilter<NewFilterT>(filter, dataStructure, inputPath, static_cast<uint64>(kernelType), {static_cast<uint32>(radius[0]), static_cast<uint32>(radius[1]), static_cast<uint32>(radius[2])},
                                setKernelParams);

  const StructuringElement se = MakeStructuringElement(kernelType, radius);
  REQUIRE_FALSE(se.offsets.empty()); // guard: this oracle does not model the empty-SE passthrough

  std::vector<T> expected(input.size());
  switch(kind)
  {
  case CompositeKind::Opening: {
    expected = MorphologyFoldOracle<T>(MorphologyFoldOracle<T>(input, dimX, dimY, dimZ, se, MorphOp::Erode), dimX, dimY, dimZ, se, MorphOp::Dilate);
    break;
  }
  case CompositeKind::Closing: {
    expected = MorphologyFoldOracle<T>(MorphologyFoldOracle<T>(input, dimX, dimY, dimZ, se, MorphOp::Dilate), dimX, dimY, dimZ, se, MorphOp::Erode);
    break;
  }
  case CompositeKind::WhiteTopHat: {
    const std::vector<T> opening = MorphologyFoldOracle<T>(MorphologyFoldOracle<T>(input, dimX, dimY, dimZ, se, MorphOp::Erode), dimX, dimY, dimZ, se, MorphOp::Dilate);
    for(usize i = 0; i < input.size(); ++i)
    {
      expected[i] = static_cast<T>(input[i] - opening[i]);
    }
    break;
  }
  case CompositeKind::BlackTopHat: {
    const std::vector<T> closing = MorphologyFoldOracle<T>(MorphologyFoldOracle<T>(input, dimX, dimY, dimZ, se, MorphOp::Dilate), dimX, dimY, dimZ, se, MorphOp::Erode);
    for(usize i = 0; i < input.size(); ++i)
    {
      expected[i] = static_cast<T>(closing[i] - input[i]);
    }
    break;
  }
  case CompositeKind::Gradient: {
    const std::vector<T> dilated = MorphologyFoldOracle<T>(input, dimX, dimY, dimZ, se, MorphOp::Dilate);
    const std::vector<T> eroded = MorphologyFoldOracle<T>(input, dimX, dimY, dimZ, se, MorphOp::Erode);
    for(usize i = 0; i < input.size(); ++i)
    {
      expected[i] = static_cast<T>(dilated[i] - eroded[i]);
    }
    break;
  }
  }

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<T>>(outputPath).getDataStoreRef();
  REQUIRE(outStore.getSize() == expected.size());
  for(usize i = 0; i < expected.size(); ++i)
  {
    INFO("composite computed-expected index=" << i);
    REQUIRE(outStore.getValue(i) == expected[i]);
  }
}

/**
 * @brief Degenerate empty-structuring-element passthrough (first user-reachable path for the engine's
 *        offsets.empty() branch). An Annulus of radius {0,0,0} rasterizes to an EMPTY SE (outer == inner
 *        shell, center excluded), so both Dilate and Erode must pass the input through unchanged rather than
 *        emitting the fold identity. Runs @p NewFilterT with Annulus {0,0,0} and asserts output == input
 *        exactly. Op-independent (passthrough is identical for Dilate and Erode). Storage forced in-core.
 */
template <class NewFilterT, class T>
inline void RunMorphologyEmptySEPassthrough(const std::function<DataPath(DataStructure&, usize, usize, usize)>& buildImage, usize dimX, usize dimY, usize dimZ,
                                            const KernelParamSetterType& setKernelParams)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  // Sanity: confirm Annulus {0,0,0} really is the empty-SE case this test targets.
  REQUIRE(MakeStructuringElement(KernelType::Annulus, {0, 0, 0}).offsets.empty());

  DataStructure dataStructure;
  const DataPath inputPath = buildImage(dataStructure, dimX, dimY, dimZ);

  // Snapshot the input independently, then run the filter (which writes a separate "Output" array).
  const auto& inStore = dataStructure.getDataRefAs<DataArray<T>>(inputPath).getDataStoreRef();
  std::vector<T> input(inStore.getSize());
  for(usize i = 0; i < input.size(); ++i)
  {
    input[i] = inStore.getValue(i);
  }

  NewFilterT filter;
  detail::RunFilter<NewFilterT>(filter, dataStructure, inputPath, static_cast<uint64>(KernelType::Annulus), {0, 0, 0}, setKernelParams);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<T>>(outputPath).getDataStoreRef();
  REQUIRE(outStore.getSize() == input.size());
  for(usize i = 0; i < input.size(); ++i)
  {
    INFO("empty-SE passthrough index=" << i);
    REQUIRE(outStore.getValue(i) == input[i]);
  }
}

//------------------------------------------------------------------------------
/**
 * @brief Real-image md5 golden for a SameAsInputType grayscale/binary morphology filter (plan Sec.3/4/6).
 *
 * The helper reads @p inputFile (uint8) through our reader, then runs @p FilterT with the case's kernel parameters.
 * @p setKernelParams supplies those parameters -- @ref DefaultKernelParamSetter for the grayscale primitives,
 * @ref CompositeKernelParamSetter(true) for the grayscale composites, or a binary setter that also pins
 * Foreground/Safe Border. The helper then applies the DURABLE md5 golden: our output's md5 must equal
 * @p committedMd5 (md5-validity-first, plan Sec.4). The case is pinned ForceInCore.
 */
template <class FilterT>
inline void RunMorphologyMd5ItkGolden(const std::string& inputFile, const std::string& committedMd5, uint64 kernelType, const std::vector<uint32>& radius, const KernelParamSetterType& setKernelParams)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  const DataPath geom({"Image Geometry"});
  const DataPath cellData = geom.createChildPath("CellData");
  const DataPath input = cellData.createChildPath("Input");
  const DataPath output = cellData.createChildPath("Output");

  // --- read input through OUR reader ---
  DataStructure dataStructure;
  const Result<> readInput = ip_golden::ReadInputImage(dataStructure, ip_golden::InputPath(inputFile), geom, "CellData", "Input");
  SIMPLNX_RESULT_REQUIRE_VALID(readInput);

  // --- run OUR filter with the case's kernel parameters ---
  Arguments args;
  args.insertOrAssign(FilterT::k_InputImageGeomPath_Key, std::make_any<DataPath>(geom));
  args.insertOrAssign(FilterT::k_InputImageDataPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(FilterT::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  setKernelParams(args, kernelType, radius);
  FilterT filter;
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // --- (A) DURABLE golden: md5-validity-first (plan Sec.4) -- our output's md5 must equal the committed hash. ---
  const std::string ourMd5 = ip_golden::ComputeMd5Hash(dataStructure, output);
  INFO(fmt::format("{} md5: ours='{}' committed='{}'", inputFile, ourMd5, committedMd5));
  REQUIRE(ourMd5 == committedMd5);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace morph_test

namespace morph_test
{
/**
 * @brief Sets common morphology parameters on a scalar image for radius validation tests.
 * @tparam FilterT Filter with kernel parameters.
 * @param inputPath Scalar input array path.
 * @param radius X, Y and Z radii in cells.
 * @param safeBorder Enables padding when the filter supports it.
 * @return Complete arguments with fixed foreground, background and object values where applicable.
 */
template <class FilterT>
Arguments KernelRadiusTestArguments(const DataPath& inputPath, const std::vector<uint32>& radius, bool safeBorder = false)
{
  Arguments args = FilterT().getDefaultArguments();
  args.insertOrAssign(FilterT::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
  args.insertOrAssign(FilterT::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterT::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(FilterT::k_KernelType_Key, std::make_any<uint64>(static_cast<uint64>(KernelType::Box)));
  args.insertOrAssign(FilterT::k_KernelRadius_Key, std::make_any<std::vector<uint32>>(radius));
  if constexpr(requires { FilterT::k_SafeBorder_Key; })
  {
    args.insertOrAssign(FilterT::k_SafeBorder_Key, std::make_any<bool>(safeBorder));
  }
  if constexpr(requires { FilterT::k_ForegroundValue_Key; })
  {
    args.insertOrAssign(FilterT::k_ForegroundValue_Key, std::make_any<float64>(5));
  }
  if constexpr(requires { FilterT::k_BackgroundValue_Key; })
  {
    args.insertOrAssign(FilterT::k_BackgroundValue_Key, std::make_any<float64>(0));
  }
  if constexpr(requires { FilterT::k_ObjectValue_Key; })
  {
    args.insertOrAssign(FilterT::k_ObjectValue_Key, std::make_any<float64>(5));
  }
  return args;
}

/**
 * @brief Checks the shared radius boundary without constructing a large kernel.
 * @tparam FilterT Filter with kernel parameters.
 */
template <class FilterT>
void RequireKernelRadiusPreflight()
{
  const auto application = Application::GetOrCreateInstance();
  REQUIRE(application != nullptr);
  const unit_test::PreferencesSentinel prefs(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const DataPath inputPath = BuildMorphologyImage<uint8>(dataStructure, 3, 1, 1);
  const std::array<std::vector<uint32>, 2> invalidRadii = {{{std::numeric_limits<uint32>::max(), 0, 0}, {0, 2147483647u, 0}}};
  FilterT filter;
  for(usize i = 0; i < invalidRadii.size(); ++i)
  {
    DYNAMIC_SECTION("Invalid radius axis " << i)
    {
      auto result = filter.preflight(dataStructure, KernelRadiusTestArguments<FilterT>(inputPath, invalidRadii[i]));
      SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
      REQUIRE(result.output_actions.errors().front().code == image_processing::k_KernelRadiusRangeError);
      const auto& message = result.output_actions.errors().front().message;
      REQUIRE(message.find(i == 0 ? "X" : "Y") != std::string::npos);
      REQUIRE(message.find(std::to_string(invalidRadii[i][i])) != std::string::npos);
      REQUIRE(message.find("2147483646") != std::string::npos);
      auto executeResult = filter.execute(dataStructure, KernelRadiusTestArguments<FilterT>(inputPath, invalidRadii[i]));
      SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
      REQUIRE(executeResult.result.errors().front().code == image_processing::k_KernelRadiusRangeError);
      REQUIRE_FALSE(dataStructure.containsData(inputPath.replaceName("Output")));
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(inputPath));
      const auto& input = dataStructure.getDataRefAs<UInt8ArrayType>(inputPath);
      for(usize x = 0; x < 3; ++x)
      {
        REQUIRE(input[x] == (x + ((x * 131) % 37)) % 200);
      }
    }
  }
  SECTION("Last representable Z radius")
  {
    auto result = filter.preflight(dataStructure, KernelRadiusTestArguments<FilterT>(inputPath, {0, 0, 2147483646u}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

/**
 * @brief Checks a hand-calculated one-dimensional morphology result for both algorithm paths.
 * @tparam FilterT Filter with kernel parameters.
 * @param expected Hand-calculated output for input values {5, 0, 5}.
 */
template <class FilterT>
void RequireOrdinaryKernelRadius(const std::array<uint8, 3>& expected)
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  const DataPath inputPath = BuildMorphologyImage<uint8>(dataStructure, 3, 1, 1);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(inputPath));
  auto& input = dataStructure.getDataRefAs<UInt8ArrayType>(inputPath);
  const std::array<uint8, 3> values = {5, 0, 5};
  auto writeResult = input.getDataStoreRef().copyFromBuffer(0, nonstd::span<const uint8>(values));
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  FilterT filter;
  auto args = KernelRadiusTestArguments<FilterT>(inputPath, {1, 0, 0});
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto outputPath = inputPath.replaceName("Output");
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(outputPath));
  const auto& output = dataStructure.getDataRefAs<UInt8ArrayType>(outputPath);
  for(usize i = 0; i < expected.size(); ++i)
  {
    REQUIRE(output[i] == expected[i]);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace morph_test

namespace morph_test
{
/**
 * @brief Creates scalar input metadata without allocating image values.
 * @param ds Receives the geometry, cell matrix and input placeholder.
 * @param dims X, Y and Z image extents in cells.
 * @return Input array path.
 */
inline DataPath BuildKernelRadiusMetadata(DataStructure& dataStructure, const SizeVec3Type& dims)
{
  const ShapeType shape = {dims[2], dims[1], dims[0]};
  auto* geomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  geomPtr->setDimensions(dims);
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType::FromStorage(shape), geomPtr->getId());
  geomPtr->setCellData(*cellsPtr);
  auto store = EmptyDataStore<uint8>::Create(shape, {1}, "");
  SIMPLNX_RESULT_REQUIRE_VALID(store);
  DataArray<uint8>::Create(dataStructure, "Input", std::move(store.value()), cellsPtr->getId());
  return DataPath({"Image Geometry", "CellData", "Input"});
}

/**
 * @brief Requires exactly one quoted geometry-path suffix in a diagnostic.
 * @param message Error message to inspect.
 * @param geometryPath Selected Image Geometry path.
 */
inline void RequireSingleGeometryContext(const std::string& message, const DataPath& geometryPath)
{
  const auto context = "Image Geometry: '" + geometryPath.toString() + "'";
  const auto first = message.find(context);
  REQUIRE(first != std::string::npos);
  REQUIRE(message.find(context, first + context.size()) == std::string::npos);
}

/**
 * @brief Checks that preflight rejects an unrepresentable Safe Border volume.
 * @tparam FilterT Filter with Safe Border support.
 */
template <class FilterT>
void RequireKernelRadiusLayoutPreflight()
{
  DataStructure dataStructure;
  const auto inputPath = BuildKernelRadiusMetadata(dataStructure, {3, 3, 1024});
  FilterT filter;
  auto result = filter.preflight(dataStructure, KernelRadiusTestArguments<FilterT>(inputPath, {100000000, 100000000, 0}, true));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == image_processing::k_MorphologyVolumeError);
  REQUIRE(result.output_actions.errors().front().message.find("volume") != std::string::npos);
  const auto geometryPath = inputPath.getParent().getParent();
  RequireSingleGeometryContext(result.output_actions.errors().front().message, geometryPath);
  // Public execute repeats preflight and must preserve one copy of the geometry context.
  auto executeResult = filter.execute(dataStructure, KernelRadiusTestArguments<FilterT>(inputPath, {100000000, 100000000, 0}, true));
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().front().code == image_processing::k_MorphologyVolumeError);
  RequireSingleGeometryContext(executeResult.result.errors().front().message, geometryPath);
  REQUIRE_FALSE(dataStructure.containsData(inputPath.replaceName("Output")));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace morph_test
