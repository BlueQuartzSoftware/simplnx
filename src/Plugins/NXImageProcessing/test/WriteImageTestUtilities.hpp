#pragma once

#include "NXImageProcessing/Filters/WriteImageFilter.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/CreateColorMapParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"

#include <filesystem>
#include <span>

/**
 * @namespace write_image_test
 * @brief Provides scalar images and decoded file checks for writer tests on resident and disk stores.
 */
namespace write_image_test
{
using namespace nx::core;

/**
 * @brief Creates a scalar cell array using the active storage preference.
 * @tparam T Element type stored without conversion.
 * @param dataStructure Receives the geometry and array.
 * @param path Identifies the geometry, cell attribute matrix and input array.
 * @param shape Supplies the tuple dimensions in Z, Y, X order.
 * @param samples Supplies one scalar per tuple in X-fastest order.
 */
template <class T>
void CreateScalarImage(DataStructure& dataStructure, const DataPath& path, const ShapeType& shape, std::span<const T> samples)
{
  REQUIRE((shape.size() == 3));
  auto* geometryPtr = ImageGeom::Create(dataStructure, path.getParent().getParent().getTargetName());
  REQUIRE((geometryPtr != nullptr));
  geometryPtr->setDimensions({shape.at(2), shape.at(1), shape.at(0)});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, path.getParent().getTargetName(), shape, geometryPtr->getId());
  REQUIRE((cellsPtr != nullptr));
  geometryPtr->setCellData(*cellsPtr);
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, path, shape, {1});
  REQUIRE((store != nullptr));
  auto* arrayPtr = DataArray<T>::Create(dataStructure, path.getTargetName(), store, cellsPtr->getId());
  REQUIRE((arrayPtr != nullptr));
  REQUIRE((arrayPtr->getDataType() == GetDataType<T>()));
  REQUIRE((arrayPtr->getNumberOfTuples() == samples.size()));
  const auto written = store->copyFromBuffer(0, nonstd::span<const T>(samples.data(), samples.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(written);
}

/**
 * @brief Applies distinct spacing and origin on each axis for plane-mapping checks.
 * @param dataStructure Contains the test geometry named Image Geometry.
 */
void SetGeometry(DataStructure& dataStructure);

/**
 * @brief Checks the persisted geometry and its length unit.
 * @param dataStructure Contains the reloaded geometry.
 * @param dimensions Supplies the expected XYZ dimensions.
 */
void CheckGeometry(const DataStructure& dataStructure, const SizeVec3Type& dimensions);

/**
 * @brief Reads typed scalars after checking the logical layout and backing store.
 * @param dataStructure Contains the source or imported array.
 * @param path Identifies the expected Float32 array.
 * @param shape Supplies the expected tuple shape.
 * @param storage Specifies the expected store type.
 * @return The scalar values in tuple order.
 */
std::vector<float32> ReadSamples(const DataStructure& dataStructure, const DataPath& path, const ShapeType& shape, IDataStore::StoreType storage);

/**
 * @brief Checks the physical HDF5 dataset type and full dimensions.
 * @param file Identifies the backing file.
 * @param datasetPath Identifies the dataset inside the file.
 * @param shape Supplies the expected tuple shape before the scalar component dimension.
 * @param type Specifies the on-disk primitive type.
 */
void CheckDataset(const std::filesystem::path& file, const std::string& datasetPath, const ShapeType& shape, DataType type);

/**
 * @brief Checks the saved array without using the DataStructure reader.
 * @param file Identifies the saved DREAM3D file.
 * @param path Identifies its Float32 array.
 * @param shape Supplies the expected tuple dimensions.
 * @param expected Supplies all expected scalar values.
 */
void CheckSavedSamples(const std::filesystem::path& file, const DataPath& path, const ShapeType& shape, const std::vector<float32>& expected);

/**
 * @brief Builds arguments for an unmodified raw XY slice export.
 * @param input Identifies the source cell array.
 * @param output Specifies the basename and codec.
 * @return Arguments that number slices with three digits.
 */
Arguments WriteArguments(const DataPath& input, const std::filesystem::path& output);

/**
 * @brief Decodes a one-page image after checking its element type, shape and channels.
 * @tparam T Specifies the native decoded element type.
 * @param path Identifies the exported slice.
 * @param width Specifies the expected number of columns.
 * @param height Specifies the expected number of rows.
 * @param components Specifies the expected channels per pixel.
 * @return Decoded elements in image order.
 */
template <class T>
std::vector<T> Decode(const std::filesystem::path& path, usize width, usize height, usize components = 1);

/**
 * @brief Supplies reference quantitative samples for the save and export cases.
 * @param pattern Selects the principal cosine angles, principal sine angles or tangents.
 * @return Six Float32 samples ordered over two XY slices.
 */
std::vector<float32> QuantitativeSamples(usize pattern);

/**
 * @brief Checks exported Float32 slices, projected metadata and the optional display image.
 * @param output Identifies the test output directory.
 * @param expected Supplies six quantitative reference samples.
 * @param storage Specifies the expected backing for the re-read MHA image.
 * @param checkDisplay Enables TIFF and PNG checks for the principal cosine angles.
 */
void CheckQuantitativeSlices(const std::filesystem::path& output, const std::vector<float32>& expected, IDataStore::StoreType storage, bool checkDisplay);

/**
 * @brief Saves and reloads quantitative values before exporting them on the selected writer route.
 * @tparam Scope Verifies algorithm dispatch for each writer call.
 * @param output Receives the DREAM3D file, raw slices and display images.
 * @param pattern Selects the quantitative sample sequence.
 * @param storage Specifies the required source and reloaded store type.
 * @param resolver Selects storage on reload. Null selects the process default.
 * @param scope Selects and checks the writer route.
 */
template <class Scope>
void CheckQuantitativeRoundTrip(const std::filesystem::path& output, usize pattern, IDataStore::StoreType storage, std::shared_ptr<const IDataStoreFormatResolver> resolver, Scope& scope)
{
  const auto expected = QuantitativeSamples(pattern);
  const DataPath path({"Image Geometry", "CellData", pattern == 2 ? "Tangent" : "Radians"});
  const ShapeType shape{2, 1, 3};
  DataStructure source;
  CreateScalarImage<float32>(source, path, shape, expected);
  SetGeometry(source);
  REQUIRE((ReadSamples(source, path, shape, storage) == expected));
  const auto file = output / "quantitative.dream3d";
  const auto saved = dream3d::WriteFile(file, source);
  SIMPLNX_RESULT_REQUIRE_VALID(saved);
  CheckSavedSamples(file, path, shape, expected);
  auto loaded = dream3d::LoadDataStructure(file, std::move(resolver));
  SIMPLNX_RESULT_REQUIRE_VALID(loaded);
  auto& reloaded = loaded.value();
  CheckGeometry(reloaded, {3, 1, 2});
  REQUIRE((ReadSamples(reloaded, path, shape, storage) == expected));

  const WriteImageFilter writer;
  const auto write = [&](const Arguments& args) {
    const auto preflight = writer.preflight(reloaded, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
    const auto result = scope.executeFilter(writer, reloaded, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE(result.result.warnings().empty());
  };
  write(WriteArguments(path, output / "raw.mha"));
  if(pattern == 0)
  {
    write(WriteArguments(path, output / "raw.tif"));
    auto args = WriteArguments(path, output / "display.png");
    args.insertOrAssign(WriteImageFilter::k_CreateColorTable_Key, std::make_any<bool>(true));
    args.insertOrAssign(WriteImageFilter::k_SelectedPreset_Key, std::make_any<CreateColorMapParameter::ValueType>("Grayscale"));
    write(args);
  }
  CheckQuantitativeSlices(output, expected, storage, pattern == 0);
  REQUIRE((ReadSamples(reloaded, path, shape, storage) == expected));
  REQUIRE((ReadSamples(source, path, shape, storage) == expected));
  unit_test::CheckArraysInheritTupleDims(source);
  unit_test::CheckArraysInheritTupleDims(reloaded);
}
} // namespace write_image_test
