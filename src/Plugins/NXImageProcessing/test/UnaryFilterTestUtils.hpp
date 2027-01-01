#pragma once

#include <catch2/catch.hpp>

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ip_test
{
using namespace nx::core;

/**
 * @brief Verifies that a scalar-only image filter rejects a three-component selection during parameter validation.
 */
template <class FilterT, class T>
inline void RequirePreflightRejectsNonScalarInput()
{
  DataStructure dataStructure;
  const ShapeType tupleShape{4, 4, 4};
  const DataPath geometryPath({"Image Geometry"});
  const DataPath inputPath = geometryPath.createChildPath("Cell Data").createChildPath("Input");
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, geometryPath.getTargetName());
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({4, 4, 4});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType::FromStorage(tupleShape), imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);

  auto store = data_store_utilities::CreateDataStoreWithFormat<T>("", tupleShape, {3}, IDataAction::Mode::Preflight);
  auto* inputPtr = DataArray<T>::Create(dataStructure, inputPath.getTargetName(), store, cellDataPtr->getId());
  REQUIRE(inputPtr != nullptr);

  const FilterT filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FilterT::k_InputImageGeomPath_Key, std::make_any<DataPath>(geometryPath));
  args.insertOrAssign(FilterT::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  const auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  REQUIRE(result.output_actions.errors().front().code == filter_parameter::constants::k_ValidateTupleShapeValue);
}

/**
 * @brief Builds an ImageGeom "Image Geometry" with cell AttributeMatrix "CellData" and a cell array
 *        "Input" of element type T, filled with a ramp: value(i) = startValue + step * i.
 *        Filled via bulk copyFromBuffer in bounded chunks so it is fast in-core AND out-of-core
 *        (never a per-element setValue loop) and allocates only a fixed chunk buffer.
 *        The element type is a template parameter so integer-only filters (e.g. Not) can use int32,
 *        and `step` lets domain-restricted ops (Acos/Asin need [-1,1], Log/Sqrt need >=0) get in-range data.
 */
template <class T>
inline DataPath BuildRampImage(DataStructure& dataStructure, usize dim, double startValue = 0.0, double step = 1.0)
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
  std::cout << "  [build] filling " << dim << "^3 ramp (" << total << " values) via bulk I/O..." << '\n';
  constexpr usize k_ChunkValues = 65536;
  auto buffer = std::make_unique<T[]>(k_ChunkValues);
  for(usize start = 0; start < total; start += k_ChunkValues)
  {
    const usize count = std::min(k_ChunkValues, total - start);
    for(usize i = 0; i < count; ++i)
    {
      buffer[i] = static_cast<T>(startValue + step * static_cast<double>(start + i));
    }
    Result<> writeResult = ref.copyFromBuffer(start, nonstd::span<const T>(buffer.get(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }
  return inputPath;
}

/**
 * @brief Builds an ImageGeom "Image Geometry" with cell AttributeMatrix "CellData" and a SCALAR (1-component)
 *        cell array "Input" of element type T holding exactly @p values (one cell per value). Where
 *        @ref BuildRampImage lays down a monotonic ramp, this pins ARBITRARY values so a test can place an input
 *        exactly on a math domain edge (|x|>1 for acos/asin, a negative for sqrt/log, ~pi/2 for tan, a huge
 *        magnitude for exp/square). The geometry's cell count equals values.size(), so the shared
 *        PreflightImageFilter geometry check passes. Values are written with per-element setValue (the count is
 *        tiny, so the bulk-I/O ramp path is unnecessary here).
 */
template <class T>
inline DataPath BuildScalarValuesImage(DataStructure& dataStructure, const std::vector<T>& values)
{
  const usize n = values.size();
  const ShapeType cellShape = {1, 1, n};
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({n, 1, 1});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType::FromStorage(cellShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, inputPath, cellShape, {1});
  auto* arrayPtr = DataArray<T>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  auto& ref = arrayPtr->getDataStoreRef();
  for(usize i = 0; i < n; ++i)
  {
    ref.setValue(i, values[i]);
  }
  return inputPath;
}

/**
 * @brief Selects the input and output arrays for a pointwise filter test.
 * @tparam FilterT Filter with the standard pointwise image parameters.
 * @param inputPath Cell array in the test image geometry.
 * @return Arguments that create a sibling array named "Output".
 */
template <class FilterT>
Arguments PointwiseFilterArguments(const DataPath& inputPath)
{
  Arguments args;
  args.insertOrAssign(FilterT::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(FilterT::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterT::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  return args;
}

/**
 * @brief Checks the preflight output before the filter processes the test data.
 * @tparam FilterT Filter with the standard pointwise image parameters.
 * @param dataStructure Contains the test image geometry.
 * @param inputPath Array of test values.
 * @param expectedType Expected output element type.
 * @param tupleShape Expected output tuple dimensions.
 * @param componentShape Expected output component dimensions.
 * @return Path of the created output array.
 */
template <class FilterT>
DataPath RunMappedPointwiseFilter(DataStructure& dataStructure, const DataPath& inputPath, DataType expectedType, const ShapeType& tupleShape, const ShapeType& componentShape)
{
  const FilterT filter;
  const auto args = PointwiseFilterArguments<FilterT>(inputPath);
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.value().actions.size() == 1);
  const auto* actionPtr = dynamic_cast<const CreateArrayAction*>(preflight.output_actions.value().actions.front().get());
  REQUIRE(actionPtr != nullptr);
  REQUIRE(actionPtr->type() == expectedType);
  REQUIRE(actionPtr->dims().requireDimensions() == tupleShape);
  REQUIRE(actionPtr->componentDims() == componentShape);
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  return inputPath.replaceName("Output");
}

/**
 * @brief Runs a pointwise unary NXImageProcessing filter (preflight + execute) on @p inputPath, writing the result
 *        to sibling array "Output", and returns that output DataPath. Requires the three boilerplate key constants
 *        every pointwise filter exposes. The caller owns the storage-mode setup (a domain-edge test pins
 *        ForceInCore). A test uses this helper to check a single crafted input.
 */
template <class FilterT>
inline DataPath RunPointwiseFilter(DataStructure& dataStructure, const DataPath& inputPath)
{
  FilterT filter;
  const auto args = PointwiseFilterArguments<FilterT>(inputPath);
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  return inputPath.replaceName("Output");
}

using PointwiseFilterRunnerType = DataPath(DataStructure&, const DataPath&);

/** @brief Compares the filter's output for Ramp-Zero-One-Float.nrrd with the specified ITK baseline image. */
void CheckItkRampBaseline(PointwiseFilterRunnerType& runFilter, std::string_view baselineFile, float64 tolerance);

/** @brief Compares the filter's output for Ramp-Zero-One-Float.nrrd with the specified ITK MD5 hash. */
void CheckItkRampMd5(PointwiseFilterRunnerType& runFilter, std::string_view expectedHash);
} // namespace ip_test
