#include "SimplnxCore/Filters/ReadHDF5DatasetFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/ReadHDF5DatasetParameter.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <catch2/catch.hpp>

#include <filesystem>
#include <fstream>
#include <functional>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
constexpr hsize_t k_Compdimprod = 72;
constexpr hsize_t k_Tupledimprod = 40;
const std::string k_FilePath = unit_test::k_BinaryDir.str() + "/ImportHDF5DatasetTest.h5";

//  Uses Raw Pointers to save data to the data file

template <typename T, uint8 Dims = 1>
void WritePointerArrayDataset(nx::core::hdf5::H5GroupIO& ptrGroupWriter)
{
  std::string dsetName = nx::core::hdf5::support::HdfTypeForPrimitiveAsStr<T>();
  std::vector<usize> dims = {};

  if constexpr(Dims == 1)
  {
    dsetName = "Pointer1DArrayDataset<" + dsetName + ">";
    dims = {k_Compdimprod * k_Tupledimprod};
  }
  if constexpr(Dims == 2)
  {
    dsetName = "Pointer2DArrayDataset<" + dsetName + ">";
    dims = {10, (k_Compdimprod * k_Tupledimprod) / 10};
  }
  if constexpr(Dims == 3)
  {
    dsetName = "Pointer3DArrayDataset<" + dsetName + ">";
    dims = {10, 8, (k_Compdimprod * k_Tupledimprod) / 10 / 8};
  }
  if constexpr(Dims == 4)
  {
    dsetName = "Pointer4DArrayDataset<" + dsetName + ">";
    dims = {10, 8, 6, (k_Compdimprod * k_Tupledimprod) / 10 / 8 / 6};
  }

  hsize_t tSize = std::accumulate(dims.cbegin(), dims.cend(), static_cast<usize>(1), std::multiplies<hsize_t>());
  std::vector<T> data(tSize);
  for(hsize_t i = 0; i < tSize; ++i)
  {
    data[i] = static_cast<T>(i * 5);
  }

  auto dsetWriter = ptrGroupWriter.createDataset(dsetName);
  auto result = dsetWriter.writeSpan(dims, nonstd::span<const T>{data});
  SIMPLNX_RESULT_REQUIRE_VALID(result);
}

template <typename T>
constexpr auto k_WritePointer1DArrayDataset = &WritePointerArrayDataset<T, 1>;

template <typename T>
constexpr auto k_WritePointer2DArrayDataset = &WritePointerArrayDataset<T, 2>;

template <typename T>
constexpr auto k_WritePointer3DArrayDataset = &WritePointerArrayDataset<T, 3>;

template <typename T>
constexpr auto k_WritePointer4DArrayDataset = &WritePointerArrayDataset<T, 4>;

void WriteHdF5File()
{
  if(fs::exists(k_FilePath))
  {
    if(!fs::remove(k_FilePath))
    {
      REQUIRE(0 == 1);
    }
  }

  nx::core::hdf5::H5FileIO fileWriter = nx::core::hdf5::H5FileIO::WriteFile(k_FilePath);
  REQUIRE(fileWriter.isValid());

  // Create the Pointer group
  auto ptrGroupWriter = fileWriter.createGroup("Pointer");

  k_WritePointer1DArrayDataset<int8>(ptrGroupWriter);
  k_WritePointer1DArrayDataset<uint8>(ptrGroupWriter);
  k_WritePointer1DArrayDataset<int16>(ptrGroupWriter);
  k_WritePointer1DArrayDataset<uint16>(ptrGroupWriter);
  k_WritePointer1DArrayDataset<int32>(ptrGroupWriter);
  k_WritePointer1DArrayDataset<uint32>(ptrGroupWriter);
  k_WritePointer1DArrayDataset<int64>(ptrGroupWriter);
  k_WritePointer1DArrayDataset<uint64>(ptrGroupWriter);
  k_WritePointer1DArrayDataset<float32>(ptrGroupWriter);
  k_WritePointer1DArrayDataset<float64>(ptrGroupWriter);

  k_WritePointer2DArrayDataset<int8>(ptrGroupWriter);
  k_WritePointer2DArrayDataset<uint8>(ptrGroupWriter);
  k_WritePointer2DArrayDataset<int16>(ptrGroupWriter);
  k_WritePointer2DArrayDataset<uint16>(ptrGroupWriter);
  k_WritePointer2DArrayDataset<int32>(ptrGroupWriter);
  k_WritePointer2DArrayDataset<uint32>(ptrGroupWriter);
  k_WritePointer2DArrayDataset<int64>(ptrGroupWriter);
  k_WritePointer2DArrayDataset<uint64>(ptrGroupWriter);
  k_WritePointer2DArrayDataset<float32>(ptrGroupWriter);
  k_WritePointer2DArrayDataset<float64>(ptrGroupWriter);

  k_WritePointer3DArrayDataset<int8>(ptrGroupWriter);
  k_WritePointer3DArrayDataset<uint8>(ptrGroupWriter);
  k_WritePointer3DArrayDataset<int16>(ptrGroupWriter);
  k_WritePointer3DArrayDataset<uint16>(ptrGroupWriter);
  k_WritePointer3DArrayDataset<int32>(ptrGroupWriter);
  k_WritePointer3DArrayDataset<uint32>(ptrGroupWriter);
  k_WritePointer3DArrayDataset<int64>(ptrGroupWriter);
  k_WritePointer3DArrayDataset<uint64>(ptrGroupWriter);
  k_WritePointer3DArrayDataset<float32>(ptrGroupWriter);
  k_WritePointer3DArrayDataset<float64>(ptrGroupWriter);

  k_WritePointer4DArrayDataset<int8>(ptrGroupWriter);
  k_WritePointer4DArrayDataset<uint8>(ptrGroupWriter);
  k_WritePointer4DArrayDataset<int16>(ptrGroupWriter);
  k_WritePointer4DArrayDataset<uint16>(ptrGroupWriter);
  k_WritePointer4DArrayDataset<int32>(ptrGroupWriter);
  k_WritePointer4DArrayDataset<uint32>(ptrGroupWriter);
  k_WritePointer4DArrayDataset<int64>(ptrGroupWriter);
  k_WritePointer4DArrayDataset<uint64>(ptrGroupWriter);
  k_WritePointer4DArrayDataset<float32>(ptrGroupWriter);
  k_WritePointer4DArrayDataset<float64>(ptrGroupWriter);
}

void TestFilterPreflight(ReadHDF5DatasetFilter& filter)
{
  Arguments args;
  DataStructure dataStructure;
  DataGroup::Create(dataStructure, constants::k_LevelZero);
  std::string levelZeroAMName = constants::k_LevelZero.str() + "AM";
  AttributeMatrix::Create(dataStructure, levelZeroAMName, TupleShapeType({k_Compdimprod * k_Tupledimprod}));
  const std::optional<DataPath> levelZeroPath = DataPath::FromString(constants::k_LevelZero.view());
  REQUIRE(levelZeroPath.has_value());

  ReadHDF5DatasetParameter::ValueType val = {.parent = levelZeroPath, .input_file = "", .datasets = {}};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  // Check empty file path error
  auto results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Check incorrect extension error
  val = {.parent = levelZeroPath, .input_file = "foo.txt", .datasets = {}};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Check non-existent file error
  val = {.parent = levelZeroPath, .input_file = "foo.h5", .datasets = {}};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Put in the correct file path
  val = {.parent = levelZeroPath, .input_file = k_FilePath, .datasets = {}};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  // Check no datasets checked error
  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Check empty dataset path error
  std::list<ReadHDF5DatasetParameter::DatasetImportInfo> importInfoList;
  ReadHDF5DatasetParameter::DatasetImportInfo importInfo;
  importInfo.component_dimensions = "";
  importInfo.tuple_dimensions = "";
  importInfo.data_set_path = "";
  importInfoList.push_back(importInfo);
  val = {.parent = levelZeroPath, .input_file = k_FilePath, .datasets = importInfoList};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Check incorrect dataset path error
  importInfoList.clear();
  importInfo.data_set_path = "/Foo";
  importInfoList.push_back(importInfo);
  val = {.parent = levelZeroPath, .input_file = k_FilePath, .datasets = importInfoList};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Fill in Dataset Path with a valid path so that we can continue our error checks
  importInfoList.clear();
  std::string typeStr = nx::core::hdf5::support::HdfTypeForPrimitiveAsStr<int8>();
  importInfo.data_set_path = "Pointer/Pointer1DArrayDataset<" + typeStr + ">";
  importInfoList.push_back(importInfo);
  val = {.parent = levelZeroPath, .input_file = k_FilePath, .datasets = importInfoList};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  // Check empty component dimensions
  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Check incorrect component dimensions
  importInfoList.clear();
  importInfo.component_dimensions = "(abcdg 635w";
  importInfoList.push_back(importInfo);
  val = {.parent = levelZeroPath, .input_file = k_FilePath, .datasets = importInfoList};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Check empty tuple dimensions
  importInfoList.clear();
  importInfo.component_dimensions = "12, 6";
  importInfoList.push_back(importInfo);
  val = {.parent = levelZeroPath, .input_file = k_FilePath, .datasets = importInfoList};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));
  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Check incorrect tuple dimensions
  importInfoList.clear();
  importInfo.tuple_dimensions = "(abcdg 635w";
  importInfoList.push_back(importInfo);
  val = {.parent = levelZeroPath, .input_file = k_FilePath, .datasets = importInfoList};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Check empty parent attribute matrix/data group
  val = {.parent = std::optional<DataPath>{}, .input_file = k_FilePath, .datasets = importInfoList};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));
  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(results.output_actions)

  // Check correct Attribute Matrix parent / dimensions
  importInfoList.clear();
  importInfo.component_dimensions = "1";
  importInfo.tuple_dimensions = "2880";
  importInfoList.push_back(importInfo);
  val = {.parent = DataPath::FromString(levelZeroAMName), .input_file = k_FilePath, .datasets = importInfoList};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));
  results = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(results.output_actions)
}

std::string CreateVectorString(const ShapeType& vec)
{
  std::string str = "(";
  for(int i = 0; i < vec.size(); i++)
  {
    str.append(string_utilities::Number(vec[i]));
    if(i < vec.size() - 1)
    {
      str.append(",");
    }
  }
  str.append(")");

  return str;
}

template <typename T>
void DatasetTest(ReadHDF5DatasetFilter& filter, const std::list<ReadHDF5DatasetParameter::DatasetImportInfo>& importInfoList, bool useParentGroup, bool resultsValid)
{
  if(importInfoList.empty())
  {
    return;
  }

  std::string typeStr = nx::core::hdf5::support::HdfTypeForPrimitiveAsStr<T>();

  DataStructure dataStructure;
  DataGroup* levelZeroGroupPtr = DataGroup::Create(dataStructure, constants::k_LevelZero);
  std::optional<DataPath> parentGroup{};
  if(useParentGroup)
  {
    parentGroup = {unit_test::RequireValue(DataPath::FromString(constants::k_LevelZero.view()))};
  }

  std::list<ReadHDF5DatasetParameter::DatasetImportInfo> dsetInfoList = importInfoList;
  for(ReadHDF5DatasetParameter::DatasetImportInfo& info : dsetInfoList)
  {
    info.data_set_path = string_utilities::Replace(info.data_set_path, "@TYPE_STRING@", typeStr);
  }

  Arguments args;
  ReadHDF5DatasetParameter::ValueType val = {.parent = parentGroup, .input_file = k_FilePath, .datasets = dsetInfoList};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key.str(), std::make_any<ReadHDF5DatasetParameter::ValueType>(val));

  // Execute Dataset Test
  if(dsetInfoList.size() > 1)
  {
    std::string statusMessage = "Starting Multiple Dataset Test: ";
    std::string dsetPathsStr;
    std::string cDimsVectorStr;
    std::string tDimsStr;
    for(const auto& info : dsetInfoList)
    {
      dsetPathsStr.append(info.data_set_path + "\n");
      std::string cDimsStr = info.component_dimensions;
      cDimsVectorStr.append(cDimsStr + "\n");
      tDimsStr.append(info.tuple_dimensions + "\n");
    }

    statusMessage.append("Dataset Paths = \n" + dsetPathsStr);
    statusMessage.append("tDims = " + tDimsStr + "\n");
    statusMessage.append("cDims = \n" + cDimsVectorStr);
  }
  else
  {
  }

  auto result = filter.execute(dataStructure, args);
  REQUIRE(result.result.valid() == resultsValid);

  // If we got through without errors, validate the results
  if(resultsValid)
  {
    for(const auto& info : dsetInfoList)
    {
      // Calculate the total number of tuples
      std::string tDimsStr = info.tuple_dimensions;
      std::vector<std::string> tDims = string_utilities::Split(tDimsStr, ',');
      usize tDimsProduct = 1;
      for(const auto& tDim : tDims)
      {
        usize tdim = std::stoi(tDim);
        tDimsProduct = tDimsProduct * tdim;
      }

      std::string cDimsStr = info.component_dimensions;
      std::vector<std::string> tokens = string_utilities::Split(cDimsStr, ',');
      ShapeType cDims;
      cDims.reserve(tokens.size());
      for(const auto& token : tokens)
      {
        cDims.push_back(std::stoi(token));
      }

      // Calculate the total number of components
      usize cDimsProduct = 1;
      for(usize cDim : cDims)
      {
        cDimsProduct = cDimsProduct * cDim;
      }

      std::string dsetPath = info.data_set_path;
      std::string dsetName = string_utilities::Replace(dsetPath, "/Pointer/", "");
      auto dataArrayPath = unit_test::RequireValue(DataPath::FromString(constants::k_LevelZero.str() + "/" + dsetName));
      auto da = dataStructure.getSharedDataAs<DataArray<T>>(dataArrayPath);
      REQUIRE(da != nullptr);
      auto daNumTuples = RequireTupleCount(da->getNumberOfTuples());
      auto daNumComponents = da->getNumberOfComponents();
      usize totalArrayValues = daNumTuples * daNumComponents;
      REQUIRE(totalArrayValues == tDimsProduct * cDimsProduct);

      // Bulk-read into local buffer to avoid per-element OOC overhead
      std::vector<T> buf(totalArrayValues);
      auto daReadResult = da->getDataStoreRef().copyIntoBuffer(0, nonstd::span<T>(buf.data(), totalArrayValues));
      SIMPLNX_RESULT_REQUIRE_VALID(daReadResult);
      for(usize i = 0; i < totalArrayValues; ++i)
      {
        T value = buf[i];
        REQUIRE(value == static_cast<T>(i * 5));
      }
    }
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

void TestFilterExecute(ReadHDF5DatasetFilter& filter)
{
  //  // ******************* Test Reading Data *************************************

  // Create tuple and component dimensions for all tests
  std::vector<ShapeType> tDimsVector;
  std::vector<ShapeType> cDimsVector;

  // Add 1D, 2D, 3D, and 4D tuple and component dimensions that test all 4 possibilities:
  // 1. Tuple dimensions and component dimensions are both valid
  // 2. Tuple dimensions are valid, but component dimensions are invalid
  // 3. Tuple dimensions are invalid, but component dimensions are valid
  // 4. Neither tuple dimensions or component dimensions are valid

  tDimsVector.push_back(ShapeType{k_Tupledimprod});
  cDimsVector.push_back(ShapeType{k_Compdimprod});

  tDimsVector.push_back(ShapeType{10, 4});
  cDimsVector.push_back(ShapeType{12, 6});

  tDimsVector.push_back(ShapeType{2, 2, 10});
  cDimsVector.push_back(ShapeType{4, 3, 6});

  tDimsVector.push_back(ShapeType{2, 2, 5, 2});
  cDimsVector.push_back(ShapeType{4, 3, 3, 2});

  tDimsVector.push_back(ShapeType{k_Tupledimprod - 1});
  cDimsVector.push_back(ShapeType{k_Compdimprod - 1});

  tDimsVector.push_back(ShapeType{k_Tupledimprod - 1, 34});
  cDimsVector.push_back(ShapeType{k_Compdimprod - 1, 56});

  tDimsVector.push_back(ShapeType{k_Tupledimprod - 1, 23, 654});
  cDimsVector.push_back(ShapeType{k_Compdimprod - 1, 56, 12});

  tDimsVector.push_back(ShapeType{k_Tupledimprod - 1, 98, 12, 45});
  cDimsVector.push_back(ShapeType{k_Compdimprod - 1, 43, 12, 53});

  // Execute all combinations of tests
  for(const auto& tDims : tDimsVector)
  {
    for(const auto& cDims : cDimsVector)
    {
      usize amTupleCount = 1;
      for(usize tDim : tDims)
      {
        amTupleCount *= tDim;
      }

      usize cDimsProd = 1;
      for(usize cDim : cDims)
      {
        cDimsProd *= cDim;
      }

      // Figure out our error code based on the dimensions coming in
      bool resultsValid = true;
      if(k_Tupledimprod * k_Compdimprod != amTupleCount * cDimsProd)
      {
        resultsValid = false;
      }

      std::list<ReadHDF5DatasetParameter::DatasetImportInfo> importInfoList;
      ReadHDF5DatasetParameter::DatasetImportInfo info;
      info.component_dimensions = fmt::format("{}", fmt::join(cDims, ", "));
      info.tuple_dimensions = fmt::format("{}", fmt::join(tDims, ", "));

      std::vector<std::string> dsetPaths;
      dsetPaths.emplace_back("/Pointer/Pointer1DArrayDataset<@TYPE_STRING@>");
      dsetPaths.emplace_back("/Pointer/Pointer2DArrayDataset<@TYPE_STRING@>");
      dsetPaths.emplace_back("/Pointer/Pointer3DArrayDataset<@TYPE_STRING@>");
      dsetPaths.emplace_back("/Pointer/Pointer4DArrayDataset<@TYPE_STRING@>");

      // Run 1D Array Tests
      info.data_set_path = dsetPaths[0];
      importInfoList.push_back(info);
      DatasetTest<int8>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint8>(filter, importInfoList, true, resultsValid);
      DatasetTest<int16>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint16>(filter, importInfoList, true, resultsValid);
      DatasetTest<int32>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint32>(filter, importInfoList, true, resultsValid);
      DatasetTest<int64>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint64>(filter, importInfoList, true, resultsValid);
      DatasetTest<float32>(filter, importInfoList, true, resultsValid);
      DatasetTest<float64>(filter, importInfoList, true, resultsValid);

      importInfoList.clear();

      // Run 2D Array Tests
      info.data_set_path = dsetPaths[1];
      importInfoList.push_back(info);
      DatasetTest<int8>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint8>(filter, importInfoList, true, resultsValid);
      DatasetTest<int16>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint16>(filter, importInfoList, true, resultsValid);
      DatasetTest<int32>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint32>(filter, importInfoList, true, resultsValid);
      DatasetTest<int64>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint64>(filter, importInfoList, true, resultsValid);
      DatasetTest<float32>(filter, importInfoList, true, resultsValid);
      DatasetTest<float64>(filter, importInfoList, true, resultsValid);

      importInfoList.clear();

      // Run 3D Array Tests
      info.data_set_path = dsetPaths[2];
      importInfoList.push_back(info);
      DatasetTest<int8>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint8>(filter, importInfoList, true, resultsValid);
      DatasetTest<int16>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint16>(filter, importInfoList, true, resultsValid);
      DatasetTest<int32>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint32>(filter, importInfoList, true, resultsValid);
      DatasetTest<int64>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint64>(filter, importInfoList, true, resultsValid);
      DatasetTest<float32>(filter, importInfoList, true, resultsValid);
      DatasetTest<float64>(filter, importInfoList, true, resultsValid);

      importInfoList.clear();

      // Run 4D Array Tests
      info.data_set_path = dsetPaths[3];
      importInfoList.push_back(info);
      DatasetTest<int8>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint8>(filter, importInfoList, true, resultsValid);
      DatasetTest<int16>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint16>(filter, importInfoList, true, resultsValid);
      DatasetTest<int32>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint32>(filter, importInfoList, true, resultsValid);
      DatasetTest<int64>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint64>(filter, importInfoList, true, resultsValid);
      DatasetTest<float32>(filter, importInfoList, true, resultsValid);
      DatasetTest<float64>(filter, importInfoList, true, resultsValid);

      importInfoList.clear();

      // Test every possible set of 2 datasets
      for(int a = 0; a < dsetPaths.size(); a++)
      {
        for(int b = a + 1; b < dsetPaths.size(); b++)
        {
          info.data_set_path = dsetPaths[a];
          importInfoList.push_back(info);
          info.data_set_path = dsetPaths[b];
          importInfoList.push_back(info);

          DatasetTest<int8>(filter, importInfoList, true, resultsValid);
          DatasetTest<uint8>(filter, importInfoList, true, resultsValid);
          DatasetTest<int16>(filter, importInfoList, true, resultsValid);
          DatasetTest<uint16>(filter, importInfoList, true, resultsValid);
          DatasetTest<int32>(filter, importInfoList, true, resultsValid);
          DatasetTest<uint32>(filter, importInfoList, true, resultsValid);
          DatasetTest<int64>(filter, importInfoList, true, resultsValid);
          DatasetTest<uint64>(filter, importInfoList, true, resultsValid);
          DatasetTest<float32>(filter, importInfoList, true, resultsValid);
          DatasetTest<float64>(filter, importInfoList, true, resultsValid);

          importInfoList.clear();
        }
      }

      // Test every possible set of 3 datasets
      for(int a = 0; a < dsetPaths.size(); a++)
      {
        for(int b = a + 1; b < dsetPaths.size(); b++)
        {
          for(int c = b + 1; c < dsetPaths.size(); c++)
          {
            info.data_set_path = dsetPaths[a];
            importInfoList.push_back(info);
            info.data_set_path = dsetPaths[b];
            importInfoList.push_back(info);
            info.data_set_path = dsetPaths[c];
            importInfoList.push_back(info);

            DatasetTest<int8>(filter, importInfoList, true, resultsValid);
            DatasetTest<uint8>(filter, importInfoList, true, resultsValid);
            DatasetTest<int16>(filter, importInfoList, true, resultsValid);
            DatasetTest<uint16>(filter, importInfoList, true, resultsValid);
            DatasetTest<int32>(filter, importInfoList, true, resultsValid);
            DatasetTest<uint32>(filter, importInfoList, true, resultsValid);
            DatasetTest<int64>(filter, importInfoList, true, resultsValid);
            DatasetTest<uint64>(filter, importInfoList, true, resultsValid);
            DatasetTest<float32>(filter, importInfoList, true, resultsValid);
            DatasetTest<float64>(filter, importInfoList, true, resultsValid);

            importInfoList.clear();
          }
        }
      }

      importInfoList.clear();

      // Test the set of 4 datasets
      info.data_set_path = dsetPaths[0];
      importInfoList.push_back(info);
      info.data_set_path = dsetPaths[1];
      importInfoList.push_back(info);
      info.data_set_path = dsetPaths[2];
      importInfoList.push_back(info);
      info.data_set_path = dsetPaths[3];
      importInfoList.push_back(info);

      DatasetTest<int8>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint8>(filter, importInfoList, true, resultsValid);
      DatasetTest<int16>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint16>(filter, importInfoList, true, resultsValid);
      DatasetTest<int32>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint32>(filter, importInfoList, true, resultsValid);
      DatasetTest<int64>(filter, importInfoList, true, resultsValid);
      DatasetTest<uint64>(filter, importInfoList, true, resultsValid);
      DatasetTest<float32>(filter, importInfoList, true, resultsValid);
      DatasetTest<float64>(filter, importInfoList, true, resultsValid);
    }
  }
}
} // namespace

TEST_CASE("SimplnxCore::ReadHDF5DatasetFilter Filter")
{
  unit_test::LoadPlugins();

  {
    WriteHdF5File();

    ReadHDF5DatasetFilter filter;
    TestFilterPreflight(filter);
    TestFilterExecute(filter);
  }

  if(fs::exists(k_FilePath))
  {
    if(!fs::remove(k_FilePath))
    {
      REQUIRE(0 == 1);
    }
  }
}

TEST_CASE("SimplnxCore::ReadHDF5DatasetFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ReadHDF5DatasetFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ReadHDF5DatasetFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ReadHDF5DatasetFilter>::uuid);
  const auto& import = args.valueRef<ReadHDF5DatasetParameter::ValueType>(ReadHDF5DatasetFilter::k_ImportHDF5File_Key);
  CHECK(import.input_file == "/test/path/file.h5");
  CHECK(import.parent == DataPath({"DataContainer", "CellData"}));
  REQUIRE(import.datasets.size() == 2);
  CHECK(import.datasets.front().data_set_path == "/data/array1");
  CHECK(import.datasets.front().component_dimensions == "1");
  CHECK(import.datasets.back().data_set_path == "/data/directions");
  CHECK(import.datasets.back().component_dimensions == "3");
}

TEST_CASE("SimplnxCore::ReadHDF5Dataset: Dimension RED tokens", "[SimplnxCore][ReadHDF5Dataset][DimensionRed]")
{
  WriteHdF5File();
  ReadHDF5DatasetFilter filter;
  DataStructure dataStructure;
  const bool components = GENERATE(true, false);
  const bool negative = GENERATE(false, true);
  auto args = filter.getDefaultArguments();
  ReadHDF5DatasetParameter::DatasetImportInfo info;
  // Query the established fixture name instead of depending on the HDF5 spelling for int32.
  info.data_set_path = "/Pointer/Pointer1DArrayDataset<" + hdf5::support::HdfTypeForPrimitiveAsStr<int32>() + ">";
  if(components)
  {
    info.component_dimensions = negative ? "-1" : "72abc";
    info.tuple_dimensions = "40";
  }
  else
  {
    info.component_dimensions = "72";
    info.tuple_dimensions = negative ? "-1" : "40x";
  }
  ReadHDF5DatasetParameter::ValueType value = {.parent = std::nullopt, .input_file = k_FilePath, .datasets = {info}};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key, std::make_any<ReadHDF5DatasetParameter::ValueType>(value));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == (components ? -20010 : -20012));
}

TEST_CASE("SimplnxCore::ReadHDF5Dataset: Dimension grammar, products and inherited controls", "[SimplnxCore][ReadHDF5Dataset]")
{
  const fs::path input = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "Hdf5DimensionBoundaries.h5";
  {
    auto file = hdf5::H5FileIO::WriteFile(input);
    REQUIRE(file.isValid());
    auto dataset = file.createDataset("Values");
    const std::vector<int32> values = {1, 2, 3, 4, 5, 6};
    auto written = dataset.writeSpan<int32>({6}, values);
    SIMPLNX_RESULT_REQUIRE_VALID(written);
    auto empty = file.createDataset("Empty");
    auto created = empty.createEmptyDataset<int32>({0});
    SIMPLNX_RESULT_REQUIRE_VALID(created);
  }
  ReadHDF5DatasetFilter filter;
  DataStructure dataStructure;
  ReadHDF5DatasetParameter::DatasetImportInfo info;
  info.data_set_path = "/Values";
  info.component_dimensions = "3";
  info.tuple_dimensions = "2";
  std::optional<DataPath> parent;
  int32 expectedCode = 0;
  std::string phrase;
  SECTION("Token grammar and old empty codes")
  {
    const bool components = GENERATE(true, false);
    const std::string text = GENERATE(std::string("3abc"), std::string("2x"), std::string("-1"), std::string("+1"), std::string(""), std::string(",3"), std::string("3,"), std::string("3,,4"),
                                      std::string("1e3"), std::string("18446744073709551616"));
    CAPTURE(components, text);
    (components ? info.component_dimensions : info.tuple_dimensions) = text;
    if(text.empty())
    {
      expectedCode = components ? -20009 : -20011;
    }
    else
    {
      expectedCode = components ? -20010 : -20012;
    }
    phrase = text.empty() ? "empty" : "token '";
  }
  SECTION("Component zero")
  {
    info.component_dimensions = "0";
    expectedCode = -79009;
    phrase = "cannot be 0";
  }
  SECTION("Per-shape overflow")
  {
    const bool components = GENERATE(true, false);
    (components ? info.component_dimensions : info.tuple_dimensions) = "4294967296,4294967296";
    expectedCode = -79001;
    phrase = "dimensions [Y=4294967296, X=4294967296] have a product";
  }
  SECTION("Combined overflow")
  {
    info.component_dimensions = "4294967296";
    info.tuple_dimensions = "8589934592";
    expectedCode = -79004;
    phrase = "8589934592 times component count 4294967296";
  }
  SECTION("Output already exists")
  {
    REQUIRE(DataGroup::Create(dataStructure, "Values") != nullptr);
    expectedCode = -20014;
    phrase = "already exists";
  }
  SECTION("Unsigned decimal above INT_MAX reaches dataset count comparison")
  {
    info.component_dimensions = "3000000000";
    expectedCode = -20013;
    phrase = "3000000000";
  }
  SECTION("Whitespace control")
  {
    info.component_dimensions = " 3 ";
    info.tuple_dimensions = " 2 ";
  }
  SECTION("Empty dataset and zero tuples")
  {
    info.data_set_path = "/Empty";
    info.tuple_dimensions = "0";
  }
  SECTION("A pending parent delays only the size comparison")
  {
    const DataPath table({"Parent"});
    REQUIRE(AttributeMatrix::Create(dataStructure, "Parent", TupleShapeType::ExecutionDependent()) != nullptr);
    const auto check = [&](const DataStructure& ds, const std::string& components) {
      auto inputInfo = info;
      inputInfo.component_dimensions = components;
      ReadHDF5DatasetParameter::ValueType request = {.parent = table, .input_file = input.string(), .datasets = {inputInfo}};
      auto args = filter.getDefaultArguments();
      args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key, std::make_any<ReadHDF5DatasetParameter::ValueType>(request));
      return filter.preflight(ds, args);
    };
    const auto pending = check(dataStructure, "3");
    SIMPLNX_RESULT_REQUIRE_VALID(pending.output_actions);
    const auto applied = pending.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    const auto& array = unit_test::GetRequiredData<Int32ArrayType>(dataStructure, table.createChildPath("Values"));
    CHECK_FALSE(array.getNumberOfTuples().has_value());
    CHECK(array.getNumberOfComponents() == 3);
    DataStructure preview;
    REQUIRE(AttributeMatrix::Create(preview, "Parent", TupleShapeType::ExecutionDependent()) != nullptr);
    const auto indivisible = check(preview, "4");
    SIMPLNX_RESULT_REQUIRE_INVALID(indivisible.output_actions);
    CHECK(indivisible.output_actions.errors().front().code == -20013);
    const auto malformed = check(preview, "3x");
    SIMPLNX_RESULT_REQUIRE_INVALID(malformed.output_actions);
    CHECK(malformed.output_actions.errors().front().code == -20010);
    for(const usize rows : {2U, 3U})
    {
      DataStructure resolved;
      REQUIRE(AttributeMatrix::Create(resolved, "Parent", TupleShapeType({rows})) != nullptr);
      const auto final = check(resolved, "3");
      if(rows == 2)
      {
        SIMPLNX_RESULT_REQUIRE_VALID(final.output_actions);
      }
      else
      {
        SIMPLNX_RESULT_REQUIRE_INVALID(final.output_actions);
        CHECK(final.output_actions.errors().front().code == -20013);
      }
    }
    return;
  }
  SECTION("Ignored tuple string and inherited zero tuples")
  {
    const bool empty = GENERATE(false, true);
    REQUIRE(AttributeMatrix::Create(dataStructure, "Parent", TupleShapeType({empty ? usize{0} : usize{2}})) != nullptr);
    parent = DataPath({"Parent"});
    info.data_set_path = empty ? "/Empty" : "/Values";
    info.tuple_dimensions = "-1,invalid";
  }
  auto args = filter.getDefaultArguments();
  ReadHDF5DatasetParameter::ValueType value = {.parent = parent, .input_file = input.string(), .datasets = {info}};
  args.insertOrAssign(ReadHDF5DatasetFilter::k_ImportHDF5File_Key, std::make_any<ReadHDF5DatasetParameter::ValueType>(value));
  auto result = filter.preflight(dataStructure, args);
  if(expectedCode != 0)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors()[0].code == expectedCode);
    REQUIRE(result.output_actions.errors()[0].message.find(phrase) != std::string::npos);
    REQUIRE(result.output_actions.errors()[0].message.find("Values") != std::string::npos);
    if(expectedCode == -20013)
    {
      const auto& message = result.output_actions.errors()[0].message;
      CHECK(message.find("HDF5 dimensions: [X=6], element count: 6") != std::string::npos);
      CHECK(message.find("Tuple dimensions: [X=2], tuple count: 2") != std::string::npos);
      CHECK(message.find("Component dimensions: [X=3000000000], component count: 3000000000") != std::string::npos);
    }
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    const bool empty = info.data_set_path == "/Empty";
    REQUIRE(result.output_actions.value().actions.size() == 1);
    const auto* actionPtr = dynamic_cast<const CreateArrayAction*>(result.output_actions.value().actions[0].get());
    REQUIRE(actionPtr != nullptr);
    REQUIRE(actionPtr->dims().requireDimensions() == ShapeType{empty ? usize{0} : usize{2}});
    REQUIRE(actionPtr->componentDims() == ShapeType{3});
  }
}
