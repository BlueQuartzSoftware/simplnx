#include "ReadHDF5Dataset.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5DataStore.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"
#include "simplnx/Utilities/PathUtilities.hpp"

#include <filesystem>
#include <map>

using namespace nx::core;
namespace fs = std::filesystem;

ReadHDF5Dataset::ReadHDF5Dataset(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ReadHDF5DatasetInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ReadHDF5Dataset::operator()()
{
  auto pSelectedAttributeMatrixValue = m_InputValues->import_hdf5_object.parent;
  auto inputFile = m_InputValues->import_hdf5_object.input_file;
  const fs::path inputFilePath = file_utilities::PathFromUtf8(inputFile);
  auto datasetImportInfoList = m_InputValues->import_hdf5_object.datasets;

  auto h5FileReader = nx::core::hdf5::H5FileIO::ReadFile(inputFilePath);
  if(!h5FileReader.isValid())
  {
    return MakeErrorResult(-21000, fmt::format("Error Reading HDF5 file: '{}'", inputFile));
  }

  std::map<std::string, hid_t> openedParentPathsMap;
  for(const auto& datasetImportInfo : datasetImportInfoList)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    std::string datasetPath = datasetImportInfo.data_set_path;
    auto datasetReader = h5FileReader.openDataset(datasetPath);

    std::string objectName = datasetReader.getName();

    const std::optional<DataPath> dataArrayPathOpt =
        pSelectedAttributeMatrixValue.has_value() ? std::optional<DataPath>(pSelectedAttributeMatrixValue->createChildPath(objectName)) : DataPath::FromString(objectName);
    if(!dataArrayPathOpt.has_value())
    {
      return MakeErrorResult(-20015, fmt::format("The dataset name '{}' cannot be converted to a DataPath.", objectName));
    }
    const DataPath& dataArrayPath = *dataArrayPathOpt;
    Result<> fillArrayResults;
    auto h5TypeResult = datasetReader.getDataType();
    const auto type = h5TypeResult.value();
    switch(type)
    {
    case DataType::float32: {
      fillArrayResults = hdf5::support::FillDataArray<float32>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    case DataType::float64: {
      fillArrayResults = hdf5::support::FillDataArray<float64>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    case DataType::int8: {
      fillArrayResults = hdf5::support::FillDataArray<int8>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    case DataType::int16: {
      fillArrayResults = hdf5::support::FillDataArray<int16>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    case DataType::int32: {
      fillArrayResults = hdf5::support::FillDataArray<int32>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    case DataType::int64: {
      fillArrayResults = hdf5::support::FillDataArray<int64>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    case DataType::uint8: {
      fillArrayResults = hdf5::support::FillDataArray<uint8>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    case DataType::uint16: {
      fillArrayResults = hdf5::support::FillDataArray<uint16>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    case DataType::uint32: {
      fillArrayResults = hdf5::support::FillDataArray<uint32>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    case DataType::uint64: {
      fillArrayResults = hdf5::support::FillDataArray<uint64>(m_DataStructure, dataArrayPath, datasetReader);
      break;
    }
    default: {
      return MakeErrorResult(-21001,
                             fmt::format("The selected dataset '{}' with type '{}' is not a supported type for importing. Please select a different data set", datasetPath, DataTypeToString(type)));
    }
    }
    if(fillArrayResults.invalid())
    {
      return fillArrayResults;
    }
  }

  return {};
}
