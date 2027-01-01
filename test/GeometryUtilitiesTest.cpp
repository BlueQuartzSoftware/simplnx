#include "simplnx/Utilities/GeometryUtilities.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/Geometry/GeometryTransformation.hpp"
#include <catch2/catch.hpp>
#include <limits>
using namespace nx::core;
TEST_CASE("GeometryUtilities: Finite vector domains", "[simplnx][GeometryUtilities]")
{
  const auto axis = GENERATE(0, 1, 2);
  const auto value = GENERATE(0.0f, -1.0f, std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::infinity());
  std::vector<float32> values = {1, 1, 1};
  values[axis] = value;
  auto positive = geometry_utilities::ValidatePositiveFiniteVector(values, "Spacing", -1);
  SIMPLNX_RESULT_REQUIRE_INVALID(positive);
  CHECK(positive.errors()[0].code == -1);
  CHECK(positive.errors()[0].message.find("XYZ"[axis]) != std::string::npos);
  auto finite = geometry_utilities::ValidateFiniteVector(values, "Origin", -2);
  if(std::isfinite(value))
  {
    SIMPLNX_RESULT_REQUIRE_VALID(finite);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(finite);
    CHECK(finite.errors()[0].code == -2);
    CHECK(finite.errors()[0].message.find("XYZ"[axis]) != std::string::npos);
  }
}
TEST_CASE("GeometryUtilities: Checked padded dimensions", "[simplnx][GeometryUtilities]")
{
  const auto row = GENERATE(0, 1, 2, 3, 4, 5);
  SizeVec3Type dims = {1, 1, 1};
  std::array<std::array<int32, 2>, 3> padding = {{{0, 0}, {0, 0}, {0, 0}}};
  std::array<bool, 3> active = {true, true, true};
  const int32 max = std::numeric_limits<int32>::max();
  if(row == 0)
  {
    padding[0] = {max, max};
    active = {true, false, false};
  }
  if(row == 1)
  {
    dims[0] = std::numeric_limits<usize>::max();
    padding[0] = {1, 0};
  }
  if(row == 2)
  {
    padding = {{{max, max}, {max, max}, {max, max}}};
  }
  if(row == 3)
  {
    padding = {{{1, 2}, {3, 4}, {5, 6}}};
    dims = {2, 3, 4};
  }
  if(row == 4)
  {
    padding[1] = {-1, -1};
    active = {true, false, true};
  }
  auto result = geometry_utilities::ComputePaddedDimensions(dims, padding, active);
  if(row == 1 || row == 2)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors()[0].code == (row == 1 ? -86025 : -86026));
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.value() == (row == 0 ? SizeVec3Type{4294967295ULL, 1, 1} : row == 3 ? SizeVec3Type{5, 10, 15} : SizeVec3Type{1, 1, 1}));
  }
}

TEST_CASE("GeometryUtilities: Image dimension product", "[simplnx][GeometryUtilities]")
{
  const auto dimensions =
      GENERATE((std::array<uint64, 3>{1, 1, 1}), (std::array<uint64, 3>{2, 3, 5}), (std::array<uint64, 3>{std::numeric_limits<usize>::max(), 1, 1}), (std::array<uint64, 3>{uint64{1} << 63, 2, 1}));
  const bool overflow = dimensions[0] == uint64{1} << 63;
  auto result = geometry_utilities::ValidateImageDimensionProduct(dimensions, "Exact Dimensions", -1);
  if(overflow)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == -1);
    CHECK(result.errors()[0].message.find("Exact Dimensions") != std::string::npos);
    CHECK(result.errors()[0].message.find("too many cells") != std::string::npos);
    CHECK(result.errors()[0].message.find(std::to_string(dimensions[0])) != std::string::npos);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.value() == SizeVec3Type{static_cast<usize>(dimensions[0]), static_cast<usize>(dimensions[1]), static_cast<usize>(dimensions[2])});
  }
}

TEST_CASE("GeometryUtilities: Internal geometry and byte-count contracts", "[simplnx][GeometryUtilities]")
{
  DataStructure ds;
  SECTION("Internal stand-in")
  {
    auto result = CreateImageGeometryAction(DataPath({"Placeholder"}), {0, 1, 1}, {0, 0, 0}, {1, 1, 1}, "Cells", IGeometry::LengthUnit::Micrometer).apply(ds, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  SECTION("Action byte count")
  {
    auto result = CreateArrayAction(DataType::int32, TupleShapeType({usize{1} << 31, usize{1} << 31}), {1}, DataPath({"Too Large"})).apply(ds, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors()[0].code == -270);
    CHECK(result.errors()[0].message.find("byte") != std::string::npos);
  }
}

TEST_CASE("simplnx::GeometryTransformation: matrix columns and interpolation have distinct codes", "[simplnx][GeometryTransformation]")
{
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({2, 3, 4});
  ApplyTransformationToGeometryInputValues values;
  values.selected_geometry_path = DataPath({"Image"});
  values.transformation_selection = nx::core::detail::k_ManualTransformationMatrixIdx;
  const bool badColumns = GENERATE(false, true);
  values.manual_matrix_table_data.resize(4, std::vector<float64>(badColumns ? 3 : 4, 0.0));
  values.cell_attribute_matrix_path = DataPath({"Image", "Missing"});
  const auto result = PreflightGeometryTransformation(dataStructure, values);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == (badColumns ? -82006 : -82007));
}
