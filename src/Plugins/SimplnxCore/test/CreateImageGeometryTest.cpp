#include "SimplnxCore/Filters/CreateImageGeometryFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include <catch2/catch.hpp>
#include <filesystem>
#include <fstream>
#include <limits>

using namespace nx::core;
using namespace nx::core::constants;

namespace fs = std::filesystem;

namespace create_image_geometry_unit_test
{

const fs::path k_DataDir = "test/data";
const fs::path k_TestFile = "CreateImageGeometry_Test.dream3d";

} // namespace create_image_geometry_unit_test

TEST_CASE("SimplnxCore::CreateImageGeometryFilter", "[SimplnxCore]")
{
  unit_test::LoadPlugins();

  // Instantiate the filter, a DataStructure object and an Arguments Object

  std::vector<usize> imageDims = {40, 60, 80};
  std::vector<float32> imageSpacing = {0.10F, 2.0F, 33.0F};
  std::vector<float32> imageOrigin = {0.0F, 22.0F, 77.0F};

  VectorUInt64ParameterType::ValueType inputDims = {imageDims[0], imageDims[1], imageDims[2]};

  DataStructure dataStructure = nx::core::unit_test::CreateAllPrimitiveTypes(imageDims);
  //  DataGroup* levelZeroGroup = DataGroup::Create(dataStructure, Complexk_LevelZero);
  //  DataGroup* levelOneGroup = DataGroup::Create(dataStructure, Complexk_LevelOne, levelZeroGroup->getId());
  const std::string kImageGeometryName("[Image Geometry]");
  DataPath selectedDataGroupPath({k_LevelZero, k_LevelOne, kImageGeometryName});
  Arguments args;
  // Create default Parameters for the filter.
  args.insertOrAssign(CreateImageGeometryFilter::k_GeometryDataPath_Key, std::make_any<DataPath>(selectedDataGroupPath));
  args.insertOrAssign(CreateImageGeometryFilter::k_Dimensions_Key, std::make_any<std::vector<uint64_t>>(inputDims));
  args.insertOrAssign(CreateImageGeometryFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(imageOrigin));
  args.insertOrAssign(CreateImageGeometryFilter::k_Spacing_Key, std::make_any<VectorFloat32ParameterType::ValueType>(imageSpacing));

  CreateImageGeometryFilter filter;

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Execute the filter and check the result
  executeResult = filter.execute(dataStructure, args);
  REQUIRE(executeResult.result.valid() == false);

#if 0
  fs::path filePath = SIMPLNX_BUILD_DIR / CreateImageGeometryUnitTest::k_DataDir / CreateImageGeometryUnitTest::k_TestFile;

  H5::FileWriter::ResultType result = H5::FileWriter::CreateFile(filePath);
  REQUIRE(result.valid());

  H5::FileWriter& fileWriter = *(result.value());
  REQUIRE(fileWriter.isValid());

  herr_t err;
  err = dataStructure.writeHdf5(fileWriter);
  REQUIRE(err >= 0);
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CreateImageGeometryFilter: SIMPL Backwards Compatibility", "[SimplnxCore][CreateImageGeometryFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "CreateImageGeometryFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "CreateImageGeometryFilter.json"},
  };

  for(const auto& [label, fixturePath] : fixtures)
  {
    DYNAMIC_SECTION(label)
    {
      auto pipelineResult = Pipeline::FromSIMPLFile(fixturePath, filterListPtr);
      REQUIRE(pipelineResult.valid());

      auto& pipeline = pipelineResult.value();
      REQUIRE(pipeline.size() == 1);

      auto* pipelineFilterPtr = dynamic_cast<PipelineFilter*>(pipeline.at(0));
      REQUIRE(pipelineFilterPtr != nullptr);

      const IFilter* filterPtr = pipelineFilterPtr->getFilter();
      REQUIRE(filterPtr != nullptr);
      REQUIRE(filterPtr->uuid() == FilterTraits<CreateImageGeometryFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      CHECK(args.value<DataPath>(CreateImageGeometryFilter::k_GeometryDataPath_Key) == DataPath({"DataContainer"}));
      // Complex type (UInt64Vec3FilterParameterConverter) - verified by successful pipeline loading
      // Complex type (FloatVec3FilterParameterConverter) - verified by successful pipeline loading
      // Complex type (FloatVec3FilterParameterConverter) - verified by successful pipeline loading
    }
  }
}

TEST_CASE("SimplnxCore::CreateImageGeometryFilter: Numeric domain regression", "[SimplnxCore][CreateImageGeometryFilter][NumericDomainRed]")
{
  const auto row = GENERATE(0, 1, 2, 3);
  CAPTURE(row);
  DataStructure dataStructure;
  CreateImageGeometryFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CreateImageGeometryFilter::k_Dimensions_Key, VectorUInt64ParameterType::ValueType{2, 2, 2});
  args.insertOrAssign(CreateImageGeometryFilter::k_GeometryDataPath_Key, DataPath({"Created"}));

  const float32 nan = std::numeric_limits<float32>::quiet_NaN();
  const std::vector<VectorFloat32ParameterType::ValueType> spacings = {{0, 1, 1}, {1, -1, 1}, {1, 1, nan}, {1, 1, 1}};
  args.insertOrAssign(CreateImageGeometryFilter::k_Spacing_Key, spacings[row]);
  args.insertOrAssign(CreateImageGeometryFilter::k_Origin_Key, VectorFloat32ParameterType::ValueType{0, row == 3 ? std::numeric_limits<float32>::infinity() : 0, 0});
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == (row >= 2 ? k_NumberNotFinite : k_NumberBelowLowerBound));
  CHECK(result.output_actions.errors()[0].message.find(row == 3 ? "Origin" : "Spacing") != std::string::npos);
  CHECK(result.output_actions.errors()[0].message.find(row == 0 ? "X" : row == 2 ? "Z" : "Y") != std::string::npos);
}

TEST_CASE("SimplnxCore::CreateImageGeometryFilter: Positive creation dimensions", "[SimplnxCore][CreateImageGeometryFilter][CountParameterDomains]")
{

  DataStructure ds;
  CreateImageGeometryFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CreateImageGeometryFilter::k_GeometryDataPath_Key, DataPath({"Created"}));
  args.insertOrAssign(CreateImageGeometryFilter::k_Dimensions_Key, std::vector<uint64>{1, 1, 1});
  args.insertOrAssign(CreateImageGeometryFilter::k_Spacing_Key, std::vector<float32>{1, 1, 1});
  args.insertOrAssign(CreateImageGeometryFilter::k_Origin_Key, std::vector<float32>{0, 0, 0});
  const auto axis = GENERATE(0, 1, 2);
  CAPTURE(axis);
  std::vector<uint64> dims = {1, 1, 1};
  dims[axis] = 0;
  args.insertOrAssign(CreateImageGeometryFilter::k_Dimensions_Key, dims);
  const int32 expectedCode = k_NumberBelowLowerBound;

  auto result = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors()[0].code == expectedCode);
  CHECK(result.output_actions.errors()[0].message.find(std::string(1, "XYZ"[axis])) != std::string::npos);
  CHECK(result.output_actions.errors()[0].message.find("Dimensions") != std::string::npos);
  CHECK(result.output_actions.errors()[0].message.find("value is 0") != std::string::npos);
}

TEST_CASE("SimplnxCore::CreateImageGeometryFilter: Creation count boundaries", "[SimplnxCore][GeometryCountControls]")
{

  DataStructure ds;
  CreateImageGeometryFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CreateImageGeometryFilter::k_GeometryDataPath_Key, DataPath({"Created"}));
  args.insertOrAssign(CreateImageGeometryFilter::k_Dimensions_Key, std::vector<uint64>{2, 3, 1});
  args.insertOrAssign(CreateImageGeometryFilter::k_Spacing_Key, std::vector<float32>{2, 3, 4});
  args.insertOrAssign(CreateImageGeometryFilter::k_Origin_Key, std::vector<float32>{-1, 0, 1});
  SECTION("Upper metadata boundary")
  {
    args.insertOrAssign(CreateImageGeometryFilter::k_Dimensions_Key, std::vector<uint64>{std::numeric_limits<uint64>::max(), 1, 1});
    auto result = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    const auto* action = dynamic_cast<const CreateImageGeometryAction*>(result.output_actions.value().actions[0].get());
    REQUIRE(action != nullptr);
    CHECK(action->dims() == std::vector<usize>{std::numeric_limits<usize>::max(), 1, 1});
  }
  SECTION("Ordinary geometry")
  {
    auto result = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(DataPath({"Created"})));
    const auto& geom = ds.getDataRefAs<ImageGeom>(DataPath({"Created"}));
    CHECK(geom.getDimensions() == SizeVec3Type{2, 3, 1});
    CHECK(geom.getSpacing() == FloatVec3Type{2, 3, 4});
    CHECK(geom.getOrigin() == FloatVec3Type{-1, 0, 1});
    CHECK(geom.getCellDataRef().getShape() == ShapeType{1, 3, 2});
    const auto bounds = geom.getBoundingBoxf();
    CHECK(bounds.getMinPoint() == FloatVec3Type{-1, 0, 1});
    CHECK(bounds.getMaxPoint() == FloatVec3Type{3, 9, 5});
    unit_test::CheckArraysInheritTupleDims(ds);
  }
}

TEST_CASE("SimplnxCore::CreateImageGeometryFilter: Public count vector length", "[SimplnxCore][GeometryCountControls]")
{
  DataStructure ds;
  CreateImageGeometryFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CreateImageGeometryFilter::k_GeometryDataPath_Key, DataPath({"Created"}));
  args.insertOrAssign(CreateImageGeometryFilter::k_Dimensions_Key, std::vector<uint64>{1, 1});
  auto result = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors()[0].code == -1);
  CHECK(filter.parameters().at(CreateImageGeometryFilter::k_Dimensions_Key)->humanName() == "Dimensions");
  CHECK(result.output_actions.errors()[0].message == "VectorParameter requires size 3. Received size 2.");
}
