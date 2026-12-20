#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/Geometry/GeometryTransformation.hpp"
#include "simplnx/Utilities/ImageProcessing/ColorToGrayScale.hpp"

#include <catch2/catch.hpp>
#include <fmt/format.h>

using namespace nx::core;

TEST_CASE("simplnx::PreflightLuminosityWeights: validates and describes normalization", "[simplnx][PreflightLuminosityWeights]")
{
  SECTION("A positive non-unit sum shows the effective weights")
  {
    auto result = PreflightLuminosityWeights({2.0F, 7.0F, 1.0F});
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().size() == 1);
    CHECK(result.value().front().name == "Normalized Color Weighting");
    CHECK(result.value().front().value.find("R=0.2") != std::string::npos);
    CHECK(result.value().front().value.find("G=0.7") != std::string::npos);
    CHECK(result.value().front().value.find("B=0.1") != std::string::npos);
    CHECK(result.value().front().value.find("sum to 10") != std::string::npos);
  }
  SECTION("Unit weights need no preflight value")
  {
    auto result = PreflightLuminosityWeights({0.25F, 0.5F, 0.25F});
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.value().empty());
    auto defaults = PreflightLuminosityWeights({0.2125F, 0.7154F, 0.0721F});
    SIMPLNX_RESULT_REQUIRE_VALID(defaults);
    CHECK(defaults.value().empty());
  }
  SECTION("All-zero weights produce a preflight error")
  {
    auto result = PreflightLuminosityWeights({0.0F, 0.0F, 0.0F});
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors().front().code == -10715);
  }
}

TEST_CASE("simplnx::AppendUnchangedAttributeMatricesWarning: reports source paths and excludes aliases by ID", "[simplnx][FilterUtilities]")
{
  DataStructure dataStructure;
  const auto* sourcePtr = DataGroup::Create(dataStructure, "Source");
  REQUIRE(sourcePtr != nullptr);
  const auto* nestedPtr = DataGroup::Create(dataStructure, "Nested", sourcePtr->getId());
  REQUIRE(nestedPtr != nullptr);
  const auto* selectedPtr = AttributeMatrix::Create(dataStructure, "Selected Features", TupleShapeType({3}), sourcePtr->getId());
  REQUIRE(selectedPtr != nullptr);
  REQUIRE(dataStructure.setAdditionalParent(selectedPtr->getId(), nestedPtr->getId()));

  const DataPath selectedPath({"Source", "Selected Features"});
  const DataPath nestedPath({"Source", "Nested"});
  Result<OutputActions> result;

  SECTION("Copied matrices appear in path order")
  {
    REQUIRE(AttributeMatrix::Create(dataStructure, "Other Features", TupleShapeType({2}), nestedPtr->getId()) != nullptr);
    REQUIRE(AttributeMatrix::Create(dataStructure, "Ensemble", TupleShapeType({2}), sourcePtr->getId()) != nullptr);
    AppendUnchangedAttributeMatricesWarning(dataStructure, {selectedPath, nestedPath, DataPath({"Source", "Ensemble"})}, {selectedPath}, "cropped geometry", result);
    REQUIRE(result.warnings().size() == 1);
    CHECK(result.warnings().front().code == -4041);
    CHECK(result.warnings().front().message == "These Attribute Matrices are copied to the cropped geometry unchanged:\n"
                                               "Source/Ensemble\n"
                                               "Source/Nested/Other Features\n"
                                               "If one holds Feature data, its values describe the original geometry. Recompute them. Ensemble arrays retain their stored values. "
                                               "Recompute any Ensemble statistics that depend on the geometry's cells or elements.");
  }

  SECTION("Only excluded matrices are present")
  {
    AppendUnchangedAttributeMatricesWarning(dataStructure, {nestedPath}, {selectedPath}, "cropped geometry", result);
    CHECK(result.warnings().empty());
  }
}

TEST_CASE("simplnx::PreflightColorToGrayScale: rejects inputs with fewer than three color components", "[simplnx][PreflightColorToGrayScale]")
{
  const auto algorithm = GENERATE(ConvertColorToGrayScale::ConversionType::Luminosity, ConvertColorToGrayScale::ConversionType::Average, ConvertColorToGrayScale::ConversionType::Lightness);
  const usize components = GENERATE(usize{1}, usize{2});
  CAPTURE(components);
  DataStructure dataStructure;
  REQUIRE(UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Input", {2}, {components}) != nullptr);
  ConvertColorToGrayScaleInputValues inputValues{};
  inputValues.conversion_algorithm = to_underlying(algorithm);
  inputValues.color_weights = {0.25F, 0.5F, 0.25F};
  inputValues.input_data_array_paths = {DataPath({"Input"})};
  inputValues.output_array_prefix = "Gray";
  auto result = PreflightColorToGrayScale(dataStructure, inputValues);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -10710);
  REQUIRE(result.output_actions.errors().front().message.find("Input") != std::string::npos);
}

TEST_CASE("simplnx::PreflightColorToGrayScale: rejects channels outside the component range", "[simplnx][PreflightColorToGrayScale]")
{
  const usize components = GENERATE(usize{1}, usize{2}, usize{3}, usize{4});
  const bool negative = GENERATE(false, true);
  const int32 channel = negative ? -1 : static_cast<int32>(components);
  CAPTURE(components, channel);
  DataStructure dataStructure;
  REQUIRE(UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Input", {2}, {components}) != nullptr);
  ConvertColorToGrayScaleInputValues inputValues{};
  inputValues.conversion_algorithm = to_underlying(ConvertColorToGrayScale::ConversionType::SingleChannel);
  inputValues.color_channel = channel;
  inputValues.input_data_array_paths = {DataPath({"Input"})};
  inputValues.output_array_prefix = "Gray";
  auto result = PreflightColorToGrayScale(dataStructure, inputValues);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -10711);
  REQUIRE(result.output_actions.errors().front().message.find(fmt::format("Select a channel from 0 to {}.", components - 1)) != std::string::npos);
}

TEST_CASE("simplnx::PreflightGeometryTransformation: rejects node matrices without sixteen elements", "[simplnx][PreflightGeometryTransformation]")
{
  const usize elements = GENERATE(usize{3}, usize{17});
  CAPTURE(elements);
  DataStructure dataStructure;
  REQUIRE(TriangleGeom::Create(dataStructure, "Geometry") != nullptr);
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Matrix", {elements}, {1}) != nullptr);
  ApplyTransformationToGeometryInputValues inputValues{};
  inputValues.selected_geometry_path = DataPath({"Geometry"});
  inputValues.transformation_selection = detail::k_PrecomputedTransformationMatrixIdx;
  inputValues.computed_transformation_matrix = DataPath({"Matrix"});
  auto result = PreflightGeometryTransformation(dataStructure, inputValues);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -82019);
  REQUIRE(result.output_actions.errors().front().message.find("Matrix") != std::string::npos);
}

TEST_CASE("simplnx::PreflightGeometryTransformation: rejects renumbering Feature Ids that are not single-component int32", "[simplnx][PreflightGeometryTransformation]")
{
  // Direct callers bypass the filter's parameter validation, so the helper returns an error instead of throwing.
  const std::string idsKind = GENERATE(std::string("StringArray"), std::string("float32"), std::string("int32 x 2"));
  CAPTURE(idsKind);
  DataStructure dataStructure;
  auto* geometryPtr = TriangleGeom::Create(dataStructure, "Geometry");
  REQUIRE(geometryPtr != nullptr);
  auto* verticesPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Vertices", {3}, {3}, geometryPtr->getId());
  auto* facesPtr = DataArray<IGeometry::MeshIndexType>::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "Faces", {1}, {3}, geometryPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(facesPtr != nullptr);
  (*facesPtr)[1] = 1;
  (*facesPtr)[2] = 2;
  geometryPtr->setVertices(*verticesPtr);
  geometryPtr->setFaceList(*facesPtr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", TupleShapeType({1}), geometryPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geometryPtr->setFaceAttributeMatrix(*faceDataPtr);
  REQUIRE(AttributeMatrix::Create(dataStructure, "FeatureData", TupleShapeType({2}), geometryPtr->getId()) != nullptr);
  if(idsKind == "StringArray")
  {
    REQUIRE(StringArray::CreateWithValues(dataStructure, "Ids", {1}, {"1"}, faceDataPtr->getId()) != nullptr);
  }
  else if(idsKind == "float32")
  {
    REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Ids", {1}, {1}, faceDataPtr->getId()) != nullptr);
  }
  else
  {
    REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Ids", {1}, {2}, faceDataPtr->getId()) != nullptr);
  }

  ApplyTransformationToGeometryInputValues inputValues{};
  inputValues.selected_geometry_path = DataPath({"Geometry"});
  inputValues.transformation_selection = detail::k_TranslationIdx;
  inputValues.translation = {1.0F, 0.0F, 0.0F};
  inputValues.scale = {1.0F, 1.0F, 1.0F};
  inputValues.rotation = {0.0F, 0.0F, 1.0F, 0.0F};
  inputValues.clear_feature_attribute_matrix = true;
  inputValues.renumber_features = true;
  inputValues.feature_attribute_matrix_path = DataPath({"Geometry", "FeatureData"});
  inputValues.feature_ids_path = DataPath({"Geometry", "FaceData", "Ids"});
  IFilter::PreflightResult result;
  REQUIRE_NOTHROW(result = PreflightGeometryTransformation(dataStructure, inputValues));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == -67455);
  CHECK(result.output_actions.errors().front().message.find("Geometry/FaceData/Ids") != std::string::npos);
}

TEST_CASE("simplnx::PreflightColorToGrayScale: rejects arrays with no components", "[simplnx][PreflightColorToGrayScale]")
{
  DataStructure dataStructure;
  REQUIRE(UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Input", {2}, {0}) != nullptr);
  ConvertColorToGrayScaleInputValues inputValues{};
  inputValues.conversion_algorithm = to_underlying(ConvertColorToGrayScale::ConversionType::SingleChannel);
  inputValues.color_channel = 0;
  inputValues.input_data_array_paths = {DataPath({"Input"})};
  auto result = PreflightColorToGrayScale(dataStructure, inputValues);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -10711);
  const auto& message = result.output_actions.errors().front().message;
  REQUIRE(message.find("Input") != std::string::npos);
  REQUIRE(message.find("has no components") != std::string::npos);
  REQUIRE(message.find("Select an array with at least one component.") != std::string::npos);
  REQUIRE(message.find("from 0 to") == std::string::npos);
}
