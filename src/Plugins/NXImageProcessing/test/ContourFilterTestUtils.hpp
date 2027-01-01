#pragma once

#include <catch2/catch.hpp>

#include "ItkGoldenTestUtils.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ContourEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/StructuringElement.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Reusable test utilities for the radius-1 CONTOUR engine + its filters. Task 2 (Binary Contour) uses these;
// Task 3 (Label Contour) reuses the SAME oracle/builders/parity driver with its own predicate + param setter,
// so everything here is generic over the per-voxel predicate and the filter's parameter-key constants.
namespace contour_test
{
using namespace nx::core;
using nx::core::image_processing::BinaryContourPredicate;
using nx::core::image_processing::MakeContourNeighborOffsets;
using nx::core::image_processing::SEOffset;

//------------------------------------------------------------------------------
// simplnx flat index for voxel (x,y,z): X fastest-moving, then Y, then Z.
inline usize FlatIndex(usize x, usize y, usize z, usize dimX, usize dimY)
{
  return z * (dimY * dimX) + y * dimX + x;
}

//------------------------------------------------------------------------------
/**
 * @brief Deterministic BINARY volume: a coarse 3-voxel-block 3D checkerboard alternating @p fg / @p bg. The
 *        3-voxel blocks are large enough that a fg block has genuine interior voxels (their face-neighbors are
 *        all foreground, so they must become background), while every block boundary is a fg/bg contour, and
 *        the block at the origin TOUCHES the image edges (so the "out-of-bounds neighbors are ignored" border
 *        rule is exercised). Only the two values @p fg / @p bg appear.
 */
template <class T>
inline std::vector<T> MakeContourPattern(usize dimX, usize dimY, usize dimZ, T fg, T bg)
{
  std::vector<T> v(dimX * dimY * dimZ);
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        const bool on = (((x / 3) + (y / 3) + (z / 3)) % 2 == 0);
        v[FlatIndex(x, y, z, dimX, dimY)] = on ? fg : bg;
      }
    }
  }
  return v;
}

/**
 * @brief Deterministic MULTI-LABEL volume cycling {bg=0, fg=1, 2, 3} by coarse 3-voxel block, so non-foreground
 *        labels (2, 3) are present and must be PASSED THROUGH unchanged (never treated as background) -- the key
 *        distinguishing behavior of the contour predicate versus binary morphology. Foreground is label 1.
 */
template <class T>
inline std::vector<T> MakeMultiLabelContourPattern(usize dimX, usize dimY, usize dimZ)
{
  std::vector<T> v(dimX * dimY * dimZ);
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        const usize label = ((x / 3) + (y / 3) + (z / 3)) % 4; // 0(bg),1(fg),2,3
        v[FlatIndex(x, y, z, dimX, dimY)] = static_cast<T>(label);
      }
    }
  }
  return v;
}

//------------------------------------------------------------------------------
/**
 * @brief Independent CONTOUR oracle. For each voxel it gathers ONLY the in-bounds neighbors of
 *        @p neighborOffsets (out-of-bounds offsets dropped, exactly like the engine and ITK) via a plain
 *        triple-nested loop, then applies @p predicate. Deliberately a different traversal from the engine's
 *        Z-slab streaming / parallel plane body, so a slab/stride/transpose/OOB bug in the engine cannot hide.
 *        Generic over the predicate, so Task 3's Label contour reuses it by passing its own predicate.
 */
template <class T, class PredicateT>
inline std::vector<T> ContourGatherOracle(const std::vector<T>& input, usize dimX, usize dimY, usize dimZ, const std::vector<SEOffset>& neighborOffsets, const PredicateT& predicate)
{
  std::vector<T> output(input.size());
  std::vector<T> neighbors;
  neighbors.reserve(neighborOffsets.size());
  for(usize z = 0; z < dimZ; ++z)
  {
    for(usize y = 0; y < dimY; ++y)
    {
      for(usize x = 0; x < dimX; ++x)
      {
        const T center = input[FlatIndex(x, y, z, dimX, dimY)];
        neighbors.clear();
        for(const SEOffset& off : neighborOffsets)
        {
          const int64 nx = static_cast<int64>(x) + off.dx;
          const int64 ny = static_cast<int64>(y) + off.dy;
          const int64 nz = static_cast<int64>(z) + off.dz;
          if(nx < 0 || nx >= static_cast<int64>(dimX) || ny < 0 || ny >= static_cast<int64>(dimY) || nz < 0 || nz >= static_cast<int64>(dimZ))
          {
            continue; // out-of-bounds neighbor ignored
          }
          neighbors.push_back(input[FlatIndex(static_cast<usize>(nx), static_cast<usize>(ny), static_cast<usize>(nz), dimX, dimY)]);
        }
        output[FlatIndex(x, y, z, dimX, dimY)] = predicate(center, nonstd::span<const T>(neighbors.data(), neighbors.size()));
      }
    }
  }
  return output;
}

//------------------------------------------------------------------------------
/**
 * @brief Builds an ImageGeom "Image Geometry" (dimX x dimY x dimZ) with cell AttributeMatrix "CellData" and a
 *        scalar cell array "Input" of integer type T holding @ref MakeContourPattern (binary fg/bg). Returns the
 *        input array DataPath; the geometry/cell-data paths derive from it. Uses per-element setValue (small
 *        correctness images).
 */
template <class T>
inline DataPath BuildBinaryContourImage(DataStructure& dataStructure, usize dimX, usize dimY, usize dimZ, T foreground, T background)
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

  const std::vector<T> pattern = MakeContourPattern<T>(dimX, dimY, dimZ, foreground, background);
  for(usize i = 0; i < pattern.size(); ++i)
  {
    ref.setValue(i, pattern[i]);
  }
  return inputPath;
}

/**
 * @brief Like @ref BuildBinaryContourImage but with @ref MakeMultiLabelContourPattern (labels {0,1,2,3}), so a
 *        parity/oracle test can confirm non-foreground labels pass through unchanged. Foreground is label 1.
 */
template <class T>
inline DataPath BuildMultiLabelContourImage(DataStructure& dataStructure, usize dimX, usize dimY, usize dimZ)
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

  const std::vector<T> pattern = MakeMultiLabelContourPattern<T>(dimX, dimY, dimZ);
  for(usize i = 0; i < pattern.size(); ++i)
  {
    ref.setValue(i, pattern[i]);
  }
  return inputPath;
}

/**
 * @brief Builds a large cubic (dim^3) binary contour image filled via BULK copyFromBuffer (no per-element
 *        setValue loop, so it is fast for large out-of-core volumes): a coarse 8-voxel-block 3D checkerboard of
 *        @p foreground / @p background. Used by the large-OOC filter test. Returns the input array DataPath.
 */
template <class T>
inline DataPath BuildBinaryContourImageBulk(DataStructure& dataStructure, usize dim, T foreground, T background)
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
 * @brief Builds a large cubic (dim^3) MULTI-LABEL contour image filled via BULK copyFromBuffer: a coarse
 *        8-voxel-block 3D pattern cycling labels {0(bg), 1, 2, 3} so several distinct regions share faces (and
 *        the background region is present). Used by the large-OOC label-contour filter test. Returns the input
 *        array DataPath.
 */
template <class T>
inline DataPath BuildMultiLabelContourImageBulk(DataStructure& dataStructure, usize dim)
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
      buffer[i] = static_cast<T>(((x / 8) + (y / 8) + (z / 8)) % 4); // 0(bg),1,2,3
    }
    Result<> writeResult = ref.copyFromBuffer(start, nonstd::span<const T>(buffer.get(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }
  return inputPath;
}

//------------------------------------------------------------------------------
/**
 * @brief Sets a contour filter's parameters on a shared Arguments. Injected into the parity driver so Task 3's
 *        Label contour (which has Fully Connected + Background but no Foreground) can reuse the same driver with
 *        its own setter.
 */
using ContourParamSetterType = std::function<void(Arguments&)>;

/**
 * @brief Parameter setter for the BINARY contour filter (Fully Connected + Foreground + Background).
 */
template <class NewFilterT>
inline ContourParamSetterType BinaryContourParamSetter(bool fullyConnected, float64 foreground, float64 background)
{
  return [fullyConnected, foreground, background](Arguments& args) {
    args.insertOrAssign(NewFilterT::k_FullyConnected_Key, std::make_any<bool>(fullyConnected));
    args.insertOrAssign(NewFilterT::k_ForegroundValue_Key, std::make_any<float64>(foreground));
    args.insertOrAssign(NewFilterT::k_BackgroundValue_Key, std::make_any<float64>(background));
  };
}

/**
 * @brief Parameter setter for the LABEL contour filter (Fully Connected + Background; no Foreground).
 */
template <class NewFilterT>
inline ContourParamSetterType LabelContourParamSetter(bool fullyConnected, float64 background)
{
  return [fullyConnected, background](Arguments& args) {
    args.insertOrAssign(NewFilterT::k_FullyConnected_Key, std::make_any<bool>(fullyConnected));
    args.insertOrAssign(NewFilterT::k_BackgroundValue_Key, std::make_any<float64>(background));
  };
}

//------------------------------------------------------------------------------
// Real-image md5 golden helper (plan Task 6) for our contour filter. The helper reads the real input image, runs
// the filter, and asserts that the output md5 equals the committed hash. The contour filters are SameAsInput
// (the output shares the input geometry, with no axis collapse), so the output lives at
// "Image Geometry"/"CellData"/"Output". @p setParams injects the case's filter parameters
// (BinaryContourParamSetter / LabelContourParamSetter). The case is pinned ForceInCore.
template <class FilterT>
inline void RunContourMd5ItkGolden(const std::string& inputFile, const std::string& committedMd5, const ContourParamSetterType& setParams)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  const DataPath geom({"Image Geometry"});
  const DataPath cellData = geom.createChildPath("CellData");
  const DataPath input = cellData.createChildPath("Input");
  const DataPath output = cellData.createChildPath("Output");

  const auto makeArgs = [&] {
    Arguments args;
    args.insertOrAssign(FilterT::k_InputImageGeomPath_Key, std::make_any<DataPath>(geom));
    args.insertOrAssign(FilterT::k_InputImageDataPath_Key, std::make_any<DataPath>(input));
    args.insertOrAssign(FilterT::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    setParams(args);
    return args;
  };

  // --- run OUR filter (every Result bound to a local: SIMPLNX_RESULT_REQUIRE_VALID evaluates its argument
  //     multiple times, so an inline read/execute call would run twice and the second run would fail) ---
  DataStructure dataStructure;
  const Result<> readInput = ip_golden::ReadInputImage(dataStructure, ip_golden::InputPath(inputFile), geom, "CellData", "Input");
  SIMPLNX_RESULT_REQUIRE_VALID(readInput);
  const Arguments args = makeArgs();
  FilterT filter;
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // --- (A) DURABLE golden: md5 (plan Sec.4 md5-validity-first) ---
  const std::string ourMd5 = ip_golden::ComputeMd5Hash(dataStructure, output);
  INFO(fmt::format("contour md5: ours='{}' committed='{}' (input={})", ourMd5, committedMd5, inputFile));
  REQUIRE(ourMd5 == committedMd5);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace contour_test
