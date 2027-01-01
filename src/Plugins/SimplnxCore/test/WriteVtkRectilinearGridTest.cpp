#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <catch2/catch.hpp>

#include "simplnx/Common/Bit.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include "SimplnxCore/Filters/Algorithms/WriteVtkRectilinearGrid.hpp"
#include "SimplnxCore/Filters/WriteVtkRectilinearGridFilter.hpp"
#include "SimplnxCore/utils/VtkUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <istream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
namespace fs = std::filesystem;

using namespace nx::core;
using namespace nx::core::constants;

namespace
{
constexpr usize k_BoolCount = 4097;
const DataPath k_BulkImagePath({"BulkImage"});
const DataPath k_BulkCellDataPath = k_BulkImagePath.createChildPath("CellData");
const DataPath k_BulkBoolPath = k_BulkCellDataPath.createChildPath("BoolValues");

using GridBoundariesType = std::array<std::vector<float32>, 3>;

GridBoundariesType GetInputGridBoundaries(const ImageGeom& imagePtr)
{
  GridBoundariesType boundaries;
  const SizeVec3Type dimensions = imagePtr.getDimensions();
  for(usize axis = 0; axis < boundaries.size(); axis++)
  {
    std::array<usize, 3> index{};
    for(usize i = 0; i <= dimensions[axis]; i++)
    {
      index[axis] = i;
      boundaries[axis].push_back(imagePtr.getPlaneCoordsf(index.data())[axis]);
    }
  }
  return boundaries;
}

void CheckVtkGridHeader(std::istream& computedFile, std::istream& exemplarFile, const GridBoundariesType& boundaries, bool binary)
{
  std::string computedLine;
  std::string exemplarLine;
  // The archived preamble ends with DIMENSIONS. Its second line names the historical writer.
  for(usize line = 0; line < 6; line++)
  {
    REQUIRE(std::getline(computedFile, computedLine));
    REQUIRE(std::getline(exemplarFile, exemplarLine));
    if(line != 1)
    {
      REQUIRE(computedLine == exemplarLine);
    }
  }

  constexpr std::array<char, 3> k_Axes = {'X', 'Y', 'Z'};
  for(usize axis = 0; axis < boundaries.size(); axis++)
  {
    CAPTURE(k_Axes[axis], binary);
    REQUIRE(std::getline(computedFile, computedLine));
    REQUIRE(std::getline(exemplarFile, exemplarLine));
    REQUIRE(computedLine == exemplarLine);
    REQUIRE(computedLine == fmt::format("{}_COORDINATES {} float", k_Axes[axis], boundaries[axis].size()));

    // Only the archived coordinate values are obsolete. They precede the verified cell arrays.
    for(usize i = 0; i < boundaries[axis].size(); i++)
    {
      CAPTURE(i);
      float32 actual = 0;
      if(binary)
      {
        REQUIRE(computedFile.read(reinterpret_cast<char*>(&actual), sizeof(actual)));
        REQUIRE(exemplarFile.ignore(sizeof(actual)));
        if constexpr(endian::native == endian::little)
        {
          actual = nx::core::Byteswap(actual);
        }
      }
      else
      {
        float32 archived = 0;
        REQUIRE(computedFile >> actual);
        REQUIRE(exemplarFile >> archived);
      }
      REQUIRE(actual == boundaries[axis][i]);
    }
    REQUIRE(std::getline(computedFile, computedLine));
    REQUIRE(std::getline(exemplarFile, exemplarLine));
    REQUIRE(computedLine == exemplarLine);
  }
}

void CheckVtkBinaryCellData(std::istream& computedFile, std::istream& exemplarFile)
{
  std::array<char, 16ULL * 1024> computedBytes{};
  std::array<char, 16ULL * 1024> exemplarBytes{};
  do
  {
    computedFile.read(computedBytes.data(), computedBytes.size());
    exemplarFile.read(exemplarBytes.data(), exemplarBytes.size());
    REQUIRE(computedFile.gcount() == exemplarFile.gcount());
    REQUIRE(std::equal(exemplarBytes.begin(), exemplarBytes.begin() + exemplarFile.gcount(), computedBytes.begin()));
  } while(computedFile && exemplarFile);
  REQUIRE(computedFile.eof());
  REQUIRE_FALSE(computedFile.bad());
  REQUIRE(exemplarFile.eof());
  REQUIRE_FALSE(exemplarFile.bad());
}

bool CompareVtkAsciiData(std::istream& computedFile, std::istream& exemplarFile)
{
  std::string computedLine;
  std::string exemplarLine;
  std::string sectionType;
  while(std::getline(exemplarFile, exemplarLine))
  {
    if(!std::getline(computedFile, computedLine))
    {
      return false;
    }
    std::istringstream header(exemplarLine);
    std::string headerName;
    header >> headerName;
    const bool isTypeHeader = headerName == "SCALARS" || headerName == "X_COORDINATES" || headerName == "Y_COORDINATES" || headerName == "Z_COORDINATES";
    if(isTypeHeader)
    {
      std::string nameOrCount;
      if(!(header >> nameOrCount >> sectionType))
      {
        return false;
      }
    }
    std::istringstream computedTokens(computedLine);
    std::istringstream exemplarTokens(exemplarLine);
    std::string computedToken;
    std::string exemplarToken;
    while(exemplarTokens >> exemplarToken)
    {
      if(!(computedTokens >> computedToken))
      {
        return false;
      }
      if(computedToken == exemplarToken)
      {
        continue;
      }
      if(isTypeHeader || (sectionType != "float" && sectionType != "double"))
      {
        return false;
      }
      const usize digitStart = exemplarToken.front() == '-' || exemplarToken.front() == '+' ? 1 : 0;
      const usize decimalPoint = exemplarToken.find('.');
      const auto isDigit = [](char character) { return character >= '0' && character <= '9'; };
      if(decimalPoint == std::string::npos || decimalPoint <= digitStart || exemplarToken.size() - decimalPoint - 1 != 6 ||
         !std::all_of(exemplarToken.begin() + static_cast<std::string::difference_type>(digitStart), exemplarToken.begin() + static_cast<std::string::difference_type>(decimalPoint), isDigit) ||
         !std::all_of(exemplarToken.begin() + static_cast<std::string::difference_type>(decimalPoint) + 1, exemplarToken.end(), isDigit))
      {
        return false;
      }
      try
      {
        usize parsedCharacters = 0;
        const std::string roundedToken = sectionType == "float" ? fmt::format("{:f}", std::stof(computedToken, &parsedCharacters)) : fmt::format("{:f}", std::stod(computedToken, &parsedCharacters));
        if(parsedCharacters != computedToken.size() || roundedToken != exemplarToken)
        {
          return false;
        }
      } catch(const std::invalid_argument&)
      {
        return false;
      } catch(const std::out_of_range&)
      {
        return false;
      }
    }
    if(computedTokens >> computedToken)
    {
      return false;
    }
  }
  return exemplarFile.eof() && !exemplarFile.bad() && !std::getline(computedFile, computedLine) && computedFile.eof() && !computedFile.bad();
}

class VtkFailOnLaterReadStore : public DataStore<bool>
{
public:
  explicit VtkFailOnLaterReadStore(int32 errorCode)
  : DataStore<bool>(ShapeType{k_BoolCount}, ShapeType{1}, false)
  , m_ErrorCode(errorCode)
  {
  }

  Result<> copyIntoBuffer(usize offset, nonstd::span<bool> buffer) const override
  {
    if(++m_ReadCount == 2)
    {
      return MakeErrorResult(m_ErrorCode, "Injected VTK writer second-page read failure");
    }
    return DataStore<bool>::copyIntoBuffer(offset, buffer);
  }

private:
  int32 m_ErrorCode;
  mutable usize m_ReadCount = 0;
};

BoolArrayType& CreateBulkBoolInput(DataStructure& dataStructure, std::shared_ptr<AbstractDataStore<bool>> store = nullptr)
{
  auto* imagePtr = ImageGeom::Create(dataStructure, k_BulkImagePath.getTargetName());
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({k_BoolCount, 1, 1});
  REQUIRE(imagePtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  REQUIRE(imagePtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, k_BulkCellDataPath.getTargetName(), TupleShapeType({1, 1, k_BoolCount}), imagePtr->getId());
  REQUIRE(cellAmPtr != nullptr);
  imagePtr->setCellData(*cellAmPtr);
  if(store == nullptr)
  {
    store = std::make_shared<DataStore<bool>>(cellAmPtr->getShape().requireDimensions(), ShapeType{1}, false);
  }
  auto* valuesPtr = BoolArrayType::Create(dataStructure, k_BulkBoolPath.getTargetName(), std::move(store), cellAmPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  for(usize valueIdx = 0; valueIdx < k_BoolCount; valueIdx++)
  {
    (*valuesPtr)[valueIdx] = valueIdx % 3 == 1;
  }
  return *valuesPtr;
}

Arguments CreateWriterArguments(const fs::path& outputPath, bool binary)
{
  Arguments args;
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_WriteBinaryFile_Key, std::make_any<bool>(binary));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_BulkImagePath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{k_BulkBoolPath}));
  return args;
}

void AppendCoordinatesAscii(std::string& expected, const std::string& axis, usize count)
{
  expected += fmt::format("{} {} float\n", axis, count);
  for(usize idx = 0; idx < count; idx++)
  {
    expected += fmt::format("{:.9g} ", static_cast<float32>(idx));
    if(idx % 20 == 0 && idx != 0)
    {
      expected += "\n";
    }
  }
  expected += "\n";
}

void AppendBigEndianFloat(std::string& expected, float32 value)
{
  const uint32 bits = std::bit_cast<uint32>(value);
  expected.push_back(static_cast<char>((bits >> 24U) & 0xFFU));
  expected.push_back(static_cast<char>((bits >> 16U) & 0xFFU));
  expected.push_back(static_cast<char>((bits >> 8U) & 0xFFU));
  expected.push_back(static_cast<char>(bits & 0xFFU));
}

void AppendCoordinatesBinary(std::string& expected, const std::string& axis, usize count)
{
  expected += fmt::format("{} {} float\n", axis, count);
  for(usize idx = 0; idx < count; idx++)
  {
    AppendBigEndianFloat(expected, static_cast<float32>(idx));
  }
  expected += "\n";
}

std::string ExpectedBulkVtk(bool binary)
{
  std::string expected =
      fmt::format("# vtk DataFile Version 2.0\nData set from DREAM3D-NX SimplnxCore version 7.0.0\n{}\n\nDATASET RECTILINEAR_GRID\nDIMENSIONS 4098 2 2\n", binary ? "BINARY" : "ASCII");
  if(binary)
  {
    AppendCoordinatesBinary(expected, "X_COORDINATES", k_BoolCount + 1);
    AppendCoordinatesBinary(expected, "Y_COORDINATES", 2);
    AppendCoordinatesBinary(expected, "Z_COORDINATES", 2);
  }
  else
  {
    AppendCoordinatesAscii(expected, "X_COORDINATES", k_BoolCount + 1);
    AppendCoordinatesAscii(expected, "Y_COORDINATES", 2);
    AppendCoordinatesAscii(expected, "Z_COORDINATES", 2);
  }
  expected += "CELL_DATA 4097\nSCALARS BoolValues char 1\nLOOKUP_TABLE default\n";
  for(usize valueIdx = 0; valueIdx < k_BoolCount; valueIdx++)
  {
    const int value = valueIdx % 3 == 1 ? 1 : 0;
    if(binary)
    {
      expected.push_back(static_cast<char>(value));
    }
    else
    {
      if(valueIdx % 20 == 0 && valueIdx > 0)
      {
        expected += "\n";
      }
      expected += fmt::format(" {:d}", value);
    }
  }
  expected += "\n";
  return expected;
}
} // namespace

TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: ASCII comparison preserves exemplar precision", "[SimplnxCore][WriteVtkRectilinearGridFilter][VtkAsciiComparison]")
{
  unit_test::LoadPlugins();

  const auto compare = [](const std::string& computed, const std::string& exemplar) {
    std::istringstream computedFile(computed);
    std::istringstream exemplarFile(exemplar);
    return CompareVtkAsciiData(computedFile, exemplarFile);
  };
  const auto compareData = [&compare](const std::string& computed, const std::string& exemplar) {
    const std::string header = "SCALARS Values double 1\nLOOKUP_TABLE default\n";
    return compare(header + computed, header + exemplar);
  };
  CHECK(compare("SCALARS Values float 1\n -1 1e-7 1.2345674\n", "SCALARS Values float 1\n -1.000000 0.000000 1.234567\n"));
  CHECK_FALSE(compareData("1.234568\n", "1.234567\n"));
  CHECK_FALSE(compareData("1 2\n", "1.000000\n"));
  CHECK_FALSE(compareData("1\n", "1.000000 2.000000\n"));
  CHECK_FALSE(compareData("1\nextra\n", "1.000000\n"));
  CHECK_FALSE(compareData("1\n", "1.000000\nextra\n"));
  CHECK_FALSE(compare("SCALARS Other float 1\n", "SCALARS Values float 1\n"));
  CHECK_FALSE(compareData("1.0\n", "1\n"));
  CHECK_FALSE(compareData("1\n", "1.00000\n"));
  CHECK_FALSE(compareData("1junk\n", "1.000000\n"));
  CHECK_FALSE(compareData("invalid\n", "1.000000\n"));
  CHECK_FALSE(compareData("1e999\n", "1.000000\n"));

  CHECK(compare("SCALARS Values float 1\n3.5833335\n", "SCALARS Values float 1\n3.583333\n"));
  CHECK_FALSE(compare("SCALARS Values float 1\n3.5833335\n", "SCALARS Values float 1\n3.583334\n"));
  CHECK(compareData("3.5833335\n", "3.583334\n"));
  CHECK_FALSE(compareData("3.5833335\n", "3.583333\n"));

  for(const std::string axis : {"X_COORDINATES", "Y_COORDINATES", "Z_COORDINATES"})
  {
    CAPTURE(axis);
    const std::string header = axis + " 1 float\n";
    CHECK(compare(header + "3.5833335\n", header + "3.583333\n"));
  }
  for(const std::string type : {"char", "unsigned_char", "short", "unsigned_short", "int", "unsigned_int", "long", "unsigned_long"})
  {
    CAPTURE(type);
    const std::string header = "SCALARS Values " + type + " 1\n";
    CHECK(compare(header + "1\n", header + "1\n"));
    CHECK_FALSE(compare(header + "1\n", header + "1.000000\n"));
  }
  CHECK(compare("X_COORDINATES 1 float\n3.5833335\nSCALARS Values double 1\nLOOKUP_TABLE default\n3.5833335\n",
                "X_COORDINATES 1 float\n3.583333\nSCALARS Values double 1\nLOOKUP_TABLE default\n3.583334\n"));
  CHECK_FALSE(compare("SCALARS Values float 1\n3.5833335\nSCALARS Ids int 1\nLOOKUP_TABLE default\n1\n", "SCALARS Values float 1\n3.583333\nSCALARS Ids int 1\nLOOKUP_TABLE default\n1.000000\n"));
}

TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: ASCII small coordinates", "[SimplnxCore][WriteVtkRectilinearGridFilter][VtkAsciiCoordinates]")
{
  DataStructure dataStructure;
  const DataPath imagePath({"SmallImage"});
  const DataPath cellPath = imagePath.createChildPath("CellData");
  const DataPath valuesPath = cellPath.createChildPath("Values");
  auto* imagePtr = ImageGeom::Create(dataStructure, imagePath.getTargetName());
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({3, 3, 3});
  REQUIRE(imagePtr->setSpacing({1.0e-7F, 1.0e-7F, 1.0e-7F}).valid());
  REQUIRE(imagePtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, cellPath.getTargetName(), TupleShapeType({3, 3, 3}), imagePtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imagePtr->setCellData(*cellDataPtr);
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, valuesPath, {3, 3, 3}, {1});
  auto* valuesPtr = Float32ArrayType::Create(dataStructure, valuesPath.getTargetName(), store, cellDataPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  valuesPtr->fill(0.0F);

  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "VtkAsciiSmallCoordinates.vtk";
  const WriteVtkRectilinearGridFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_WriteBinaryFile_Key, std::make_any<bool>(false));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(imagePath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{valuesPath}));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  std::ifstream output(outputPath);
  REQUIRE(output.is_open());
  std::string line;
  while(std::getline(output, line) && line != "X_COORDINATES 4 float")
  {
  }
  REQUIRE(line == "X_COORDINATES 4 float");
  // Three cells beginning at zero have four boundaries, one spacing apart.
  constexpr std::array<double, 4> k_Expected = {0.0, 1.0e-7, 2.0e-7, 3.0e-7};
  for(const std::string axis : {"X", "Y", "Z"})
  {
    if(axis != "X")
    {
      std::string header;
      usize count = 0;
      std::string type;
      REQUIRE(output >> header >> count >> type);
      REQUIRE(header == axis + "_COORDINATES");
      REQUIRE(count == 4);
      REQUIRE(type == "float");
    }
    for(usize index = 0; index < k_Expected.size(); index++)
    {
      CAPTURE(axis, index);
      double actual = 0.0;
      REQUIRE(output >> actual);
      CHECK(actual == Approx(k_Expected[index]).margin(2.0e-14));
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: ASCII floating point round trip", "[SimplnxCore][WriteVtkRectilinearGridFilter][VtkAsciiFloats]", float32, float64)
{
  unit_test::LoadPlugins();

  // The serialization oracle is the identity: parsing must recover each input
  // exactly, including values smaller than six fixed decimal places can retain.
  // 1/3 has no short decimal form, so it needs the full precision of each type.
  constexpr std::array<TestType, 4> k_ExpectedValues = {static_cast<TestType>(1.0e-7), static_cast<TestType>(123456.789), static_cast<TestType>(-2.5e-12), static_cast<TestType>(1.0 / 3.0)};
  const DataPath imagePath({"FloatImage"});
  const DataPath cellPath = imagePath.createChildPath("CellData");
  const DataPath valuesPath = cellPath.createChildPath("Values");
  const ShapeType tupleShape = {1, 1, 4};

  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, imagePath.getTargetName());
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({4, 1, 1});
  REQUIRE(imagePtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  REQUIRE(imagePtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, cellPath.getTargetName(), TupleShapeType::FromStorage(tupleShape), imagePtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imagePtr->setCellData(*cellDataPtr);
  auto store = data_store_utilities::CreateDataStore<TestType>(dataStructure, valuesPath, tupleShape, {1});
  auto* valuesPtr = DataArray<TestType>::Create(dataStructure, valuesPath.getTargetName(), store, cellDataPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  auto copyResult = store->copyFromBuffer(0, nonstd::span<const TestType>(k_ExpectedValues.data(), k_ExpectedValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyResult);

  const std::string vtkType = std::is_same_v<TestType, float32> ? "float" : "double";
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / ("VtkAsciiFloats_" + vtkType + ".vtk");
  const WriteVtkRectilinearGridFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_WriteBinaryFile_Key, std::make_any<bool>(false));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(imagePath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{valuesPath}));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  std::ifstream output(outputPath);
  REQUIRE(output.is_open());
  std::string line;
  while(std::getline(output, line) && line != "SCALARS Values " + vtkType + " 1")
  {
  }
  REQUIRE(line == "SCALARS Values " + vtkType + " 1");
  REQUIRE(std::getline(output, line));
  REQUIRE(line == "LOOKUP_TABLE default");
  for(usize index = 0; index < k_ExpectedValues.size(); index++)
  {
    CAPTURE(vtkType, index);
    TestType actual = 0;
    REQUIRE(output >> actual);
    CHECK(actual == k_ExpectedValues[index]);
  }
  output >> std::ws;
  REQUIRE(output.eof());
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: Valid Filter Execution", "[SimplnxCore][WriteVtkRectilinearGridFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Small_IN100_dream3d_v3.tar.gz", "Small_IN100.dream3d");

  const nx::core::unit_test::TestFileSentinel testDataSentinel1(nx::core::unit_test::k_TestFilesDir, "vtk_rectilinear_grid_writer.tar.gz", "vtk_rectilinear_grid_writer");
  // Read input DREAM3D File
  auto exemplarFilePath = fs::path(fmt::format("{}/Small_IN100.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);
  const auto* inputImagePtr = dataStructure.getDataAs<ImageGeom>(k_DataContainerPath);
  REQUIRE(inputImagePtr != nullptr);
  const GridBoundariesType boundaries = GetInputGridBoundaries(*inputImagePtr);

  // Instantiate the filter, and an Arguments Object
  WriteVtkRectilinearGridFilter filter;
  Arguments args;

  fs::path exemplarOutputPath = fs::path(fmt::format("{}/vtk_rectilinear_grid_writer/vtk_rectilinear_grid.vtk", unit_test::k_TestFilesDir));
  fs::path computedOutputPath(fmt::format("{}/vtk_rectilinear_grid_writer/vtk_rectilinear_grid.vtk", unit_test::k_BinaryTestOutputDir));
  fs::path exemplarBinaryOutputPath = fs::path(fmt::format("{}/vtk_rectilinear_grid_writer/vtk_rectilinear_grid_binary.vtk", unit_test::k_TestFilesDir));
  fs::path computedBinaryOutputPath(fmt::format("{}/vtk_rectilinear_grid_writer/vtk_rectilinear_grid_binary.vtk", unit_test::k_BinaryTestOutputDir));

  MultiArraySelectionParameter::ValueType selectedArrayPaths = {k_ConfidenceIndexArrayPath, k_EulersArrayPath, k_FitArrayPath, k_ImageQualityArrayPath, k_PhasesArrayPath, k_SEMSignalArrayPath};

  // write out ascii vtk file
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedOutputPath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_WriteBinaryFile_Key, std::make_any<bool>(false));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_DataContainerPath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedArrayPaths));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // write out binary vtk file
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedBinaryOutputPath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_WriteBinaryFile_Key, std::make_any<bool>(true));

  preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  {
    std::ifstream computedFile(computedOutputPath);
    std::ifstream exemplarFile(exemplarOutputPath);
    CheckVtkGridHeader(computedFile, exemplarFile, boundaries, false);
    REQUIRE(CompareVtkAsciiData(computedFile, exemplarFile));
  }
  {
    std::ifstream computedFile(computedBinaryOutputPath, std::ios::binary);
    std::ifstream exemplarFile(exemplarBinaryOutputPath, std::ios::binary);
    CheckVtkGridHeader(computedFile, exemplarFile, boundaries, true);
    CheckVtkBinaryCellData(computedFile, exemplarFile);
  }

  // Remove the test files since they can get quite large.
  std::error_code errorCode;
  std::filesystem::remove_all(fmt::format("{}/vtk_rectilinear_grid_writer", unit_test::k_BinaryTestOutputDir), errorCode);

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: InValid Filter Execution", "[SimplnxCore][WriteVtkRectilinearGridFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Small_IN100_dream3d_v3.tar.gz", "Small_IN100.dream3d");

  // Read input DREAM3D File
  auto exemplarFilePath = fs::path(fmt::format("{}/Small_IN100.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  // Instantiate the filter, and an Arguments Object
  WriteVtkRectilinearGridFilter filter;
  Arguments args;

  fs::path computedOutputPath(fmt::format("{}/NX_vtk_rectilinear_grid.vtk", unit_test::k_BinaryTestOutputDir));

  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedOutputPath));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_WriteBinaryFile_Key, std::make_any<bool>(false));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_DataContainerPath));

  SECTION("No Selected Arrays")
  {
    args.insertOrAssign(WriteVtkRectilinearGridFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{}));
  }
  SECTION("Mismatching Tuples in Selected Arrays")
  {
    args.insertOrAssign(WriteVtkRectilinearGridFilter::k_SelectedDataArrayPaths_Key,
                        std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{
                            k_CrystalStructuresArrayPath, k_ConfidenceIndexArrayPath, k_EulersArrayPath, k_FitArrayPath, k_ImageQualityArrayPath, k_PhasesArrayPath, k_SEMSignalArrayPath}));
  }
  SECTION("Selected Arrays are not Cell Level Arrays")
  {
    args.insertOrAssign(WriteVtkRectilinearGridFilter::k_SelectedDataArrayPaths_Key,
                        std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{k_CrystalStructuresArrayPath}));
  }

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: Bulk bool page bytes and failure propagation", "[SimplnxCore][WriteVtkRectilinearGridFilter]")
{
  unit_test::LoadPlugins();

  SECTION("binary and ASCII output have independent exact bool payload oracles")
  {
    DataStructure dataStructure;
    auto& source = CreateBulkBoolInput(dataStructure);
    WriteVtkRectilinearGridFilter filter;

    for(const bool binary : {false, true})
    {
      const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / (binary ? "bulk_bool_binary.vtk" : "bulk_bool_ascii.vtk");
      const auto executeResult = filter.execute(dataStructure, CreateWriterArguments(outputPath, binary));
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
      std::ifstream output(outputPath, std::ios::binary);
      const std::string actual(std::istreambuf_iterator<char>(output), {});
      REQUIRE(actual == ExpectedBulkVtk(binary));
      std::error_code error;
      fs::remove(outputPath, error);
    }

    for(usize valueIdx = 0; valueIdx < k_BoolCount; valueIdx++)
    {
      REQUIRE(source[valueIdx] == (valueIdx % 3 == 1));
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("second bool source page failure reaches the filter result")
  {
    constexpr int32 k_SourceError = -91931;
    DataStructure dataStructure;
    auto failingStore = std::make_shared<VtkFailOnLaterReadStore>(k_SourceError);
    CreateBulkBoolInput(dataStructure, failingStore);
    const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "bulk_bool_read_failure.vtk";

    WriteVtkRectilinearGridFilter filter;
    const auto executeResult = filter.execute(dataStructure, CreateWriterArguments(outputPath, true));
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)
    REQUIRE(std::any_of(executeResult.result.errors().cbegin(), executeResult.result.errors().cend(), [](const Error& error) { return error.code == -2090; }));
    REQUIRE(std::any_of(executeResult.result.errors().cbegin(), executeResult.result.errors().cend(), [](const Error& error) { return error.code == -2091; }));
    std::error_code error;
    fs::remove(outputPath, error);
  }
}

TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: SIMPL Backwards Compatibility", "[SimplnxCore][WriteVtkRectilinearGridFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "WriteVtkRectilinearGridFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<WriteVtkRectilinearGridFilter>::uuid);
  CHECK(args.value<FileSystemPathParameter::ValueType>(WriteVtkRectilinearGridFilter::k_OutputFile_Key) == fs::path("/test/export/scan.vtk"));
  CHECK(args.value<bool>(WriteVtkRectilinearGridFilter::k_WriteBinaryFile_Key) == true);
  CHECK(args.value<std::vector<DataPath>>(WriteVtkRectilinearGridFilter::k_SelectedDataArrayPaths_Key) ==
        std::vector<DataPath>{DataPath({"ScanGrid", "Cells", "Phases"}), DataPath({"ScanGrid", "Cells", "Confidence"})});
  CHECK(args.value<DataPath>(WriteVtkRectilinearGridFilter::k_ImageGeometryPath_Key) == DataPath({"ScanGrid"}));
}

TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: Legacy scalar component limits", "[SimplnxCore][WriteVtkRectilinearGridFilter]")
{
  const usize components = GENERATE(1, 2, 3, 4, 5, 6, 9);
  const bool binary = GENERATE(false, true);
  CAPTURE(components, binary);
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({1, 1, 1});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", TupleShapeType({1, 1, 1}), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  const DataPath arrayPath({"Image", "Cells", "Values"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, arrayPath, ShapeType{1, 1, 1}, ShapeType{components});
  auto* valuesPtr = Float32ArrayType::Create(dataStructure, "Values", store, cellsPtr->getId());
  REQUIRE(valuesPtr != nullptr);

  WriteVtkRectilinearGridFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_OutputFile_Key,
                      std::make_any<FileSystemPathParameter::ValueType>(fs::path(unit_test::k_BinaryTestOutputDir.view()) / "component_limits_RectilinearGrid.vtk"));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_WriteBinaryFile_Key, std::make_any<bool>(binary));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(WriteVtkRectilinearGridFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{arrayPath}));

  // Independent format oracle: legacy VTK SCALARS permits 1 through 4 components.
  // Counts 5, 6 and 9 must be rejected before a file can be written, for either encoding.
  IFilter::PreflightResult result;
  REQUIRE_NOTHROW(result = filter.preflight(dataStructure, args));
  if(components <= 4)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    REQUIRE(result.output_actions.errors()[0].code == -12073);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: Legacy header dimension limits", "[SimplnxCore][WriteVtkRectilinearGridFilter]")
{
  constexpr usize k_MaxPointDimension = std::numeric_limits<int32>::max();
  const auto [dims, tuples, expectedError] = GENERATE_COPY(table<SizeVec3Type, usize, int32>({
      {SizeVec3Type(1300, 1300, 1300), 2197000000ULL, 0},
      {SizeVec3Type(k_MaxPointDimension, 1, 1), 1, -12075},
      {SizeVec3Type(1, k_MaxPointDimension, 1), 1, -12075},
      {SizeVec3Type(1, 1, k_MaxPointDimension), 1, -12075},
      {SizeVec3Type(3000000, 3000000, 3000000), 1, -12076},
  }));
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, k_BulkImagePath.getTargetName());
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions(dims);

  // Use metadata only. For the rejected cases no matching value buffer is needed.
  auto storeResult = EmptyDataStore<bool>::Create({tuples}, {1}, "");
  SIMPLNX_RESULT_REQUIRE_VALID(storeResult);
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, k_BulkCellDataPath.getTargetName(), TupleShapeType({tuples}), imagePtr->getId());
  REQUIRE(cellAmPtr != nullptr);
  imagePtr->setCellData(*cellAmPtr);
  std::shared_ptr<AbstractDataStore<bool>> store = std::move(storeResult.value());
  auto* arrayPtr = BoolArrayType::Create(dataStructure, k_BulkBoolPath.getTargetName(), std::move(store), cellAmPtr->getId());
  REQUIRE(arrayPtr != nullptr);

  const auto outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "vtk_layout_limit.vtk";
  const WriteVtkRectilinearGridFilter filter;
  const auto result = filter.preflight(dataStructure, CreateWriterArguments(outputPath, true));
  if(expectedError == 0)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors()[0].code == expectedError);
  }
}

TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: Header describes large rectilinear grids", "[SimplnxCore][WriteVtkRectilinearGridFilter]")
{
  const bool binary = GENERATE(false, true);
  const auto [cellsPerAxis, shapeRecord, cellRecord] = GENERATE(table<usize, std::string, std::string>({
      {1289, "DIMENSIONS 1290 1290 1290", "CELL_DATA 2141700569"},
      {1290, "EXTENT 0 1290 0 1290 0 1290", "CELL_DATA 2146689000"},
      {1300, "EXTENT 0 1300 0 1300 0 1300", "CELL_DATA 2197000000"},
  }));
  CAPTURE(binary, cellsPerAxis);
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, k_BulkImagePath.getTargetName());
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({cellsPerAxis, cellsPerAxis, cellsPerAxis});
  // With no selected arrays the writer emits the grid coordinates and CELL_DATA line without a cell payload.
  const auto path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "vtk_layout_header.dat";
  WriteVtkRectilinearGridInputValues inputs{.output_file = path, .write_binary_file = binary, .image_geometry_path = k_BulkImagePath};
  const std::atomic_bool cancel = false;
  const IFilter::MessageHandler messages;

  const auto result = WriteVtkRectilinearGrid(dataStructure, messages, cancel, &inputs)();
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  std::ifstream stream(path, std::ios::binary);
  REQUIRE(stream.is_open());
  const std::string header{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
  stream.close();
  CHECK(fs::remove(path));
  CHECK(header.find("\n" + shapeRecord + "\n") != std::string::npos);
  CHECK(header.ends_with("\n" + cellRecord + "\n"));
}

#ifdef __linux__
TEMPLATE_TEST_CASE("SimplnxCore::WriteVtkRectilinearGridFilter: a short binary write has its own code", "[SimplnxCore][WriteVtkRectilinearGridFilter]", bool, int32)
{
  DataStructure dataStructure;
  REQUIRE(unit_test::CreateTestDataArray<TestType>(dataStructure, "Values", {2}, {1}) != nullptr);
  // The unbuffered device fails on the write itself, before the stream is closed.
  const auto closeStream = [](FILE* file) { std::ignore = std::fclose(file); };
  const std::unique_ptr<FILE, decltype(closeStream)> stream(std::fopen("/dev/full", "wb"), closeStream);
  REQUIRE(stream != nullptr);
  REQUIRE(std::setvbuf(stream.get(), nullptr, _IONBF, 0) == 0);
  const auto result = WriteVtkDataArrayFunctor{}.operator()<TestType>(stream.get(), true, dataStructure, DataPath({"Values"}), {});
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == -12078);
}
#endif
