#pragma once

#include "NXImageProcessing/Filters/WriteImageFilter.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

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
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, path.getParent().getTargetName(), TupleShapeType::FromStorage(shape), geometryPtr->getId());
  REQUIRE((cellsPtr != nullptr));
  geometryPtr->setCellData(*cellsPtr);
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, path, shape, {1});
  REQUIRE((store != nullptr));
  auto* arrayPtr = DataArray<T>::Create(dataStructure, path.getTargetName(), store, cellsPtr->getId());
  REQUIRE((arrayPtr != nullptr));
  REQUIRE((arrayPtr->getDataType() == GetDataType<T>()));
  REQUIRE((RequireTupleCount(arrayPtr->getNumberOfTuples()) == samples.size()));
  const auto written = store->copyFromBuffer(0, nonstd::span<const T>(samples.data(), samples.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(written);
}

/**
 * @brief Checks the physical HDF5 dataset type and full dimensions.
 * @param file Identifies the backing file.
 * @param datasetPath Identifies the dataset inside the file.
 * @param shape Supplies the expected tuple shape before the scalar component dimension.
 * @param type Specifies the on-disk primitive type.
 */
void CheckDataset(const std::filesystem::path& file, const std::string& datasetPath, const ShapeType& shape, DataType type);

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
} // namespace write_image_test
