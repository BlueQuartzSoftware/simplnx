#include "ReadHDF5DatasetFilter.hpp"
#include "SimplnxCore/Filters/Algorithms/ReadHDF5Dataset.hpp"

#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/ReadHDF5DatasetParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5DataStore.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <limits>
#include <numeric>

using namespace nx::core;
namespace fs = std::filesystem;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ReadHDF5DatasetFilter::name() const
{
  return FilterTraits<ReadHDF5DatasetFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ReadHDF5DatasetFilter::className() const
{
  return FilterTraits<ReadHDF5DatasetFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ReadHDF5DatasetFilter::uuid() const
{
  return FilterTraits<ReadHDF5DatasetFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ReadHDF5DatasetFilter::humanName() const
{
  return "Read HDF5 Dataset";
}

//------------------------------------------------------------------------------
std::vector<std::string> ReadHDF5DatasetFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import"};
}

//------------------------------------------------------------------------------
Parameters ReadHDF5DatasetFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<ReadHDF5DatasetParameter>(k_ImportHDF5File_Key, "Select HDF5 File", "The HDF5 file data to import", ReadHDF5DatasetParameter::ValueType{}));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ReadHDF5DatasetFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ReadHDF5DatasetFilter::clone() const
{
  return std::make_unique<ReadHDF5DatasetFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ReadHDF5DatasetFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                              const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pImportHDF5FileValue = filterArgs.value<ReadHDF5DatasetParameter::ValueType>(k_ImportHDF5File_Key);
  auto pSelectedAttributeMatrixValue = pImportHDF5FileValue.parent;
  auto inputFile = pImportHDF5FileValue.input_file;
  auto datasetImportInfoList = pImportHDF5FileValue.datasets;

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  if(inputFile.empty())
  {
    return MakePreflightErrorResult(-20001, "The HDF5 file path is empty.  Please select an HDF5 file.");
  }

  fs::path inputFilePath(inputFile);

  if(!fs::exists(inputFilePath))
  {
    return MakePreflightErrorResult(-20003, fmt::format("The selected file '{}' does not exist.", inputFilePath.filename().string()));
  }

  if(datasetImportInfoList.empty())
  {
    return MakePreflightErrorResult(-20004, "No dataset has been checked.  Please check a dataset.");
  }

  if(pSelectedAttributeMatrixValue.has_value())
  {
    if(dataStructure.getDataAs<DataGroup>(pSelectedAttributeMatrixValue.value()) == nullptr && dataStructure.getDataAs<AttributeMatrix>(pSelectedAttributeMatrixValue.value()) == nullptr)
    {
      return MakePreflightErrorResult(
          -20005, fmt::format("The selected data path '{}' does not exist. Make sure you are selecting a DataGroup or AttributeMatrix.", pSelectedAttributeMatrixValue.value().toString()));
    }
  }

  const AttributeMatrix* parentAmPtr = pSelectedAttributeMatrixValue.has_value() ? dataStructure.getDataAs<AttributeMatrix>(pSelectedAttributeMatrixValue.value()) : nullptr;

  int err = 0;
  auto h5FileReader = nx::core::hdf5::H5FileIO::ReadFile(inputFilePath);

  for(const auto& datasetImportInfo : datasetImportInfoList)
  {
    std::string datasetPath = datasetImportInfo.data_set_path;
    if(datasetPath.empty())
    {
      return MakePreflightErrorResult(-20007, "Cannot import an empty dataset path");
    }

    // Read dataset into DREAM.3D structure
    auto datasetReader = h5FileReader.openDataset(datasetPath);

    std::vector<usize> dims = datasetReader.getDimensions();
    std::string objectName = datasetReader.getName();

    if(dims.empty())
    {
      return MakePreflightErrorResult(-20008, fmt::format("Error reading dimensions from dataset with path '{}'", datasetPath));
    }

    std::string cDimsStr = datasetImportInfo.component_dimensions;
    if(cDimsStr.empty())
    {
      return MakePreflightErrorResult(
          -20009,
          fmt::format("The component dimensions are empty for dataset with path '{}'.  Please enter the component dimensions, using comma-separated values (ex: 4x2 would be '4, 2').", datasetPath));
    }

    auto componentDimensions = ConvertDimensions(cDimsStr, fmt::format("Component for dataset '{}'", datasetPath), ZeroDimensionPolicy::Reject, -20010);
    if(componentDimensions.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(componentDimensions))};
    }
    ShapeType cDims = std::move(componentDimensions.value());

    auto tDims = TupleShapeType::ExecutionDependent();
    if(parentAmPtr == nullptr)
    {
      std::string tDimsStr = datasetImportInfo.tuple_dimensions;
      if(tDimsStr.empty())
      {
        return MakePreflightErrorResult(
            -20011, fmt::format("The tuple dimensions are empty for dataset with path '{}'.  Please enter the tuple dimensions, using comma-separated values (ex: 4x2 would be '4, 2').", datasetPath));
      }

      auto tupleDimensions = ConvertDimensions(tDimsStr, fmt::format("Tuple for dataset '{}'", datasetPath), ZeroDimensionPolicy::Allow, -20012);
      if(tupleDimensions.invalid())
      {
        return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(tupleDimensions))};
      }
      auto shapeResult = TupleShapeType::Create(tupleDimensions.value(), fmt::format("Tuple for dataset '{}'", datasetPath));
      if(shapeResult.invalid())
      {
        return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(shapeResult))};
      }
      tDims = std::move(shapeResult.value());
    }
    else
    {
      tDims = parentAmPtr->getShape();
    }

    const auto tupleCount = tDims.getNumberOfTuples();
    auto componentCount = ComputeDimensionProduct(cDims, fmt::format("Component for dataset '{}'", datasetPath));
    if(componentCount.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(componentCount))};
    }
    const usize totalComponents = componentCount.value();
    auto datasetCount = ComputeDimensionProduct(dims, fmt::format("HDF5 dataset '{}'", datasetPath));
    if(datasetCount.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(datasetCount))};
    }
    const usize hdf5TotalElements = datasetCount.value();
    std::stringstream stream;
    if(tupleCount.has_value())
    {
      const usize numOfTuples = tupleCount->value;
      if(numOfTuples != 0 && totalComponents > std::numeric_limits<usize>::max() / numOfTuples)
      {
        return MakePreflightErrorResult(dimension_conversion::k_ElementCountOverflow,
                                        fmt::format("Tuple count {} times component count {} for dataset '{}' exceeds {} elements. Use smaller dimensions.", numOfTuples, totalComponents, datasetPath,
                                                    std::numeric_limits<usize>::max()));
      }
      const usize userEnteredTotalElements = numOfTuples * totalComponents;
      stream << fmt::format("HDF5 File Path: '{}'\nHDF5 Dataset Path: '{}'\n", inputFile, datasetPath);
      stream << fmt::format("HDF5 dimensions: [{}], element count: {}\n", string_utilities::FormatDimensions(dims), hdf5TotalElements);
      stream << fmt::format("Tuple dimensions: [{}], tuple count: {}\n", string_utilities::FormatDimensions(tDims.requireDimensions()), numOfTuples);
      stream << fmt::format("Component dimensions: [{}], component count: {}\n", string_utilities::FormatDimensions(cDims), totalComponents);

      if(hdf5TotalElements != userEnteredTotalElements)
      {
        stream << fmt::format("The dataset with path '{}' cannot be read in because '{}' "
                              "tuples and '{}' components per tuple equals '{}' total elements, and"
                              " that does not match the total HDF5 dataset element count of '{}'.\n"
                              "'{}' =/= '{}'",
                              datasetPath, string_utilities::Number(numOfTuples), string_utilities::Number(totalComponents), string_utilities::Number(numOfTuples * totalComponents),
                              string_utilities::Number(hdf5TotalElements), string_utilities::Number(numOfTuples * totalComponents), string_utilities::Number(hdf5TotalElements));
        return MakePreflightErrorResult(-20013, stream.str());
      }
    }
    else if(totalComponents == 0 ? hdf5TotalElements != 0 : hdf5TotalElements % totalComponents != 0)
    {
      return MakePreflightErrorResult(-20013, fmt::format("Dataset '{}' has {} elements, which cannot be divided into tuples of {} components.", datasetPath, hdf5TotalElements, totalComponents));
    }
    // Avoid including "/" as an object name within AttributeMatrix.
    // if(pSelectedAttributeMatrixValue.has_value() && objectName.find('/') != std::string::npos)
    //{
    //  objectName = objectName.substr(objectName.find_last_of('/') + 1);
    //}
    const std::optional<DataPath> dataArrayPathOpt =
        pSelectedAttributeMatrixValue.has_value() ? std::optional<DataPath>(pSelectedAttributeMatrixValue->createChildPath(objectName)) : DataPath::FromString(objectName);
    if(!dataArrayPathOpt.has_value())
    {
      return MakePreflightErrorResult(-20015, fmt::format("The dataset name '{}' cannot be converted to a DataPath.", objectName));
    }
    const DataPath& dataArrayPath = *dataArrayPathOpt;

    if(dataStructure.getId(dataArrayPath).has_value())
    {
      stream.clear();
      stream << "The selected dataset '" << dataArrayPath.toString() << "' already exists.";
      return MakePreflightErrorResult(-20014, stream.str());
    }

    Result<DataType> typeResult = datasetReader.getDataType();
    if(typeResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(typeResult))};
    }
    DataType dataType = typeResult.value();
    auto action = std::make_unique<CreateArrayAction>(dataType, tDims, cDims, dataArrayPath);
    resultOutputActions.value().appendAction(std::move(action));

  } // End For Loop over dataset import info list

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ReadHDF5DatasetFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                            const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ReadHDF5DatasetInputValues inputValues;
  inputValues.import_hdf5_object = filterArgs.value<ReadHDF5DatasetParameter::ValueType>(k_ImportHDF5File_Key);

  return ReadHDF5Dataset(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_HDF5FilePathKey = "HDF5FilePath";
constexpr StringLiteralType k_ImportInfoArrayKey = "Dataset Import Info Array";
constexpr StringLiteralType k_SelectedAttributeMatrixKey = "SelectedAttributeMatrix";
} // namespace simpl
} // namespace

Result<Arguments> ReadHDF5DatasetFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ReadHDF5DatasetFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::Convert3Parameters<simpl_conversion::ImportHDF5DatasetFilterParameterConverter>(args, json, simpl::k_ImportInfoArrayKey, simpl::k_HDF5FilePathKey,
                                                                                                                      simpl::k_SelectedAttributeMatrixKey, k_ImportHDF5File_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
