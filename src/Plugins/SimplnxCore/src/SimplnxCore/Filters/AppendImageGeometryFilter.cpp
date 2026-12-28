#include "AppendImageGeometryFilter.hpp"

#include <algorithm>
#include <limits>
#include <utility>

#include "SimplnxCore/Filters/Algorithms/AppendImageGeometry.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiPathSelectionParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

using namespace nx::core;

namespace
{
// Execution needs the original extent to place the existing cells. Only the preview publishes the new extent here.
class PreviewAppendedImageAction final : public IDataAction
{
public:
  PreviewAppendedImageAction(DataPath path, SizeVec3Type dims)
  : m_Path(std::move(path))
  , m_Dimensions(std::move(dims))
  {
  }

  Result<> apply(DataStructure& data, Mode mode) const override
  {
    if(mode == Mode::Execute)
    {
      return {};
    }
    auto& image = data.getDataRefAs<ImageGeom>(m_Path);
    auto& cells = image.getCellDataRef();
    // Detach the preview's stores before resizing. Earlier snapshots can still share the original stores.
    auto result = data.markTupleShapesExecutionDependent({m_Path.createChildPath(cells.getName())});
    if(result.invalid())
    {
      return result;
    }
    auto resized = cells.resizeTuples({m_Dimensions[2], m_Dimensions[1], m_Dimensions[0]});
    if(resized.valid())
    {
      image.setDimensions(m_Dimensions);
    }
    return MergeResults(std::move(result), std::move(resized));
  }

  UniquePointerType clone() const override
  {
    return std::make_unique<PreviewAppendedImageAction>(m_Path, m_Dimensions);
  }

private:
  DataPath m_Path;
  SizeVec3Type m_Dimensions;
};
} // namespace

namespace nx::core
{
namespace
{
constexpr int32 k_YDimensionMismatch = -8201;
constexpr int32 k_ZDimensionMismatch = -8212;
} // namespace

//------------------------------------------------------------------------------
std::string AppendImageGeometryFilter::name() const
{
  return FilterTraits<AppendImageGeometryFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string AppendImageGeometryFilter::className() const
{
  return FilterTraits<AppendImageGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid AppendImageGeometryFilter::uuid() const
{
  return FilterTraits<AppendImageGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string AppendImageGeometryFilter::humanName() const
{
  return "Append Image Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> AppendImageGeometryFilter::defaultTags() const
{
  return {className(), "Core", "Memory Management"};
}

//------------------------------------------------------------------------------
Parameters AppendImageGeometryFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<MultiPathSelectionParameter>(k_InputGeometries_Key, "Input Image Geometries",
                                                              "The incoming image geometries (cell data) that will be appended to the destination image geometry.", std::vector<DataPath>{}));
  params.insert(std::make_unique<GeometrySelectionParameter>(k_DestinationGeometry_Key, "Destination Image Geometry",
                                                             "The destination image geometry (cell data) that is the final location for the appended data.", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ChoicesParameter>(k_Direction_Key, "Direction", "The direction that will be used to append the geometries.", to_underlying(copy_from_array::Direction::Z),
                                                   std::vector<std::string>{"X", "Y", "Z"}));
  params.insert(std::make_unique<BoolParameter>(k_MirrorGeometry_Key, "Mirror Geometry In Direction", "Mirrors the resulting geometry in the chosen direction.", false));
  params.insert(std::make_unique<BoolParameter>(k_CheckResolution_Key, "Check Spacing", "Checks to make sure the spacing for the input geometry and destination geometry match", false));
  params.insert(std::make_unique<StringParameter>(
      k_DefaultValue_Key, "Default Value",
      "The default value that will be used if a data array does not exist across all geometries to be combined.  NOTE: This is a string value that can be set to anything, HOWEVER, the filter will "
      "return an error if the string value cannot be converted to the proper type for any missing arrays.  For example, if you have a 32-bit signed integer array that is "
      "missing in some geometries and "
      "you set the default value to 'abc', the filter will return an error since 'abc' cannot be converted to an integer.  If you set the default value to '256' and you have an "
      "8-bit unsigned "
      "integer array that is missing in some geometries, the filter will return an error because 256 is outside the range of an 8-bit unsigned integer (0-255).  If the only missing arrays happen to "
      "be string "
      "arrays, then in that case 'abc' would actually work as a default value.",
      "0"));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_SaveAsNewGeometry_Key, "Save as new geometry",
                                                                 "Save the combined data as a new geometry instead of appending the input data to the destination geometry", false));
  params.insert(std::make_unique<DataGroupCreationParameter>(
      k_NewGeometry_Key, "New Image Geometry", "The path to the new geometry with the combined data from the input geometries & destination geometry", DataPath({"Combined Image Geometry"})));

  params.linkParameters(k_SaveAsNewGeometry_Key, k_NewGeometry_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType AppendImageGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType AppendImageGeometryFilter::clone() const
{
  return std::make_unique<AppendImageGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult AppendImageGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                  const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pInputGeometriesPathsValue = filterArgs.value<std::vector<DataPath>>(k_InputGeometries_Key);
  auto pDestinationGeometryPathValue = filterArgs.value<DataPath>(k_DestinationGeometry_Key);
  auto pDirection = static_cast<copy_from_array::Direction>(filterArgs.value<ChoicesParameter::ValueType>(k_Direction_Key));
  auto pCheckResolutionValue = filterArgs.value<bool>(k_CheckResolution_Key);
  auto pSaveAsNewGeometry = filterArgs.value<bool>(k_SaveAsNewGeometry_Key);
  auto pDefaultValue = filterArgs.value<std::string>(k_DefaultValue_Key);

  Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& destGeometry = dataStructure.getDataRefAs<ImageGeom>(pDestinationGeometryPathValue);
  SizeVec3Type destGeomDims = destGeometry.getDimensions();
  auto newDims = destGeomDims.toContainer<std::vector<usize>>();
  for(const DataPath& pInputGeometryPathValue : pInputGeometriesPathsValue)
  {
    const auto& inputGeometry = dataStructure.getDataRefAs<ImageGeom>(pInputGeometryPathValue);
    SizeVec3Type inputGeomDims = inputGeometry.getDimensions();
    if((pDirection == copy_from_array::Direction::Y || pDirection == copy_from_array::Direction::Z) && destGeomDims[0] != inputGeomDims[0])
    {
      return MakePreflightErrorResult(-8200, fmt::format("Input X Dim ({}) not equal to Destination X Dim ({})", inputGeomDims[0], destGeomDims[0]));
    }
    if((pDirection == copy_from_array::Direction::X || pDirection == copy_from_array::Direction::Z) && destGeomDims[1] != inputGeomDims[1])
    {
      return MakePreflightErrorResult(k_YDimensionMismatch, fmt::format("Input Y Dim ({}) not equal to Destination Y Dim ({})", inputGeomDims[1], destGeomDims[1]));
    }
    if((pDirection == copy_from_array::Direction::X || pDirection == copy_from_array::Direction::Y) && destGeomDims[2] != inputGeomDims[2])
    {
      return MakePreflightErrorResult(k_ZDimensionMismatch, fmt::format("Input Z Dim ({}) not equal to Destination Z Dim ({})", inputGeomDims[2], destGeomDims[2]));
    }
    if(pCheckResolutionValue)
    {
      FloatVec3Type inputRes = inputGeometry.getSpacing();
      FloatVec3Type destRes = destGeometry.getSpacing();

      if(inputRes[0] != destRes[0])
      {
        return MakePreflightErrorResult(-8202, fmt::format("Input X Spacing ({}) not equal to Destination X Spacing ({})", inputRes[0], destRes[0]));
      }
      if(inputRes[1] != destRes[1])
      {
        return MakePreflightErrorResult(-8203, fmt::format("Input Y Spacing ({}) not equal to Destination Y Spacing ({})", inputRes[1], destRes[1]));
      }
      if(inputRes[2] != destRes[2])
      {
        return MakePreflightErrorResult(-8204, fmt::format("Input Z Spacing ({}) not equal to Destination Z Spacing ({})", inputRes[2], destRes[2]));
      }
    }

    IGeometry::LengthUnit inputUnits = inputGeometry.getUnits();
    IGeometry::LengthUnit destUnits = destGeometry.getUnits();
    if(inputUnits != destUnits)
    {
      resultOutputActions.warnings().push_back(
          Warning{.code = -8310, .message = fmt::format("Input units ({}) not equal to Destination units ({}).", IGeometry::LengthUnitToString(inputUnits), IGeometry::LengthUnitToString(destUnits))});
    }

    const auto axis = to_underlying(pDirection);
    if(inputGeomDims[axis] > std::numeric_limits<usize>::max() - newDims[axis])
    {
      return MakePreflightErrorResult(dimension_conversion::k_ProductOverflow,
                                      fmt::format("Appending '{}' to '{}' exceeds the supported image dimensions.", pInputGeometryPathValue.toString(), pDestinationGeometryPathValue.toString()));
    }
    newDims[axis] += inputGeomDims[axis];
  }

  FloatVec3Type origin = destGeometry.getOrigin();
  FloatVec3Type spacing = destGeometry.getSpacing();
  DataPath pNewImageGeomPath;
  if(pSaveAsNewGeometry)
  {
    pNewImageGeomPath = filterArgs.value<DataPath>(k_NewGeometry_Key);
    auto createGeomAction = std::make_unique<CreateImageGeometryAction>(pNewImageGeomPath, newDims, std::vector<float>{origin[0], origin[1], origin[2]},
                                                                        std::vector<float>{spacing[0], spacing[1], spacing[2]}, ImageGeom::k_CellAttributeMatrixName, destGeometry.getUnits());
    resultOutputActions.value().appendAction(std::move(createGeomAction));
  }

  auto newCellShape = TupleShapeType::Create(ShapeType(newDims.rbegin(), newDims.rend()), (pSaveAsNewGeometry ? pNewImageGeomPath : pDestinationGeometryPathValue).toString());
  if(newCellShape.invalid())
  {
    return {.output_actions = MergeResults(std::move(resultOutputActions), ConvertInvalidResult<OutputActions>(std::move(newCellShape)))};
  }
  const usize numNewCellDataTuples = RequireTupleCount(newCellShape.value().getNumberOfTuples());
  usize tupleOffset = destGeometry.getNumberOfCells();
  if(tupleOffset > numNewCellDataTuples)
  {
    return MakePreflightErrorResult(-8205, fmt::format("Calculated tuple offset ({}) for appending the input data is larger than the total number of tuples ({}).", tupleOffset, numNewCellDataTuples));
  }

  std::vector<std::string> addedArrayNames;
  for(const DataPath& pInputGeometryPathValue : pInputGeometriesPathsValue)
  {
    const auto& inputGeometry = dataStructure.getDataRefAs<ImageGeom>(pInputGeometryPathValue);
    const AttributeMatrix* inputCellDataPtr = inputGeometry.getCellData();
    const AttributeMatrix* destCellDataPtr = destGeometry.getCellData();
    const DataPath destCellDataPath = pDestinationGeometryPathValue.createChildPath(destCellDataPtr->getName());
    const DataPath inputCellDataPath = pInputGeometryPathValue.createChildPath(inputGeometry.getCellData()->getName());
    DataPath newCellDataPath;
    if(pSaveAsNewGeometry)
    {
      newCellDataPath = pNewImageGeomPath.createChildPath(ImageGeom::k_CellAttributeMatrixName);
    }
    std::vector<std::string> childNames1 = inputCellDataPtr->getDataMap().getNames();
    std::vector<std::string> childNames2 = destCellDataPtr->getDataMap().getNames();
    std::vector<std::string> combinedArrayNames;
    std::ranges::sort(childNames1);
    std::ranges::sort(childNames2);
    std::ranges::set_union(childNames1, childNames2, back_inserter(combinedArrayNames));
    for(const auto& name : combinedArrayNames)
    {
      if(std::ranges::find(addedArrayNames, name) != addedArrayNames.end())
      {
        // This array has already been validated and added
        continue;
      }

      auto inputDataArrayPath = inputCellDataPath.createChildPath(name);
      auto destDataArrayPath = destCellDataPath.createChildPath(name);

      const auto* inputDataArrayPtr = dataStructure.getDataAs<IArray>(inputDataArrayPath);
      const auto* destDataArrayPtr = dataStructure.getDataAs<IArray>(destDataArrayPath);
      if(inputDataArrayPtr == nullptr && dataStructure.containsData(inputDataArrayPath))
      {
        resultOutputActions.warnings().push_back(
            {-8206, fmt::format("Cannot append data array {} in cell data attribute matrix at path '{}' because it is not of type IArray.", name, inputCellDataPath.toString())});
        continue;
      }

      if(destDataArrayPtr == nullptr && dataStructure.containsData(destDataArrayPath))
      {
        resultOutputActions.warnings().push_back(
            {-8207, fmt::format("Cannot append data array {} in cell data attribute matrix at path '{}' because it is not of type IArray.", name, destCellDataPath.toString())});
        continue;
      }

      if(inputDataArrayPtr != nullptr && destDataArrayPtr != nullptr)
      {
        const IArray::ArrayType arrayType = destDataArrayPtr->getArrayType();
        if(arrayType != inputDataArrayPtr->getArrayType())
        {
          const std::string inputArrayStr = *IArray::StringListFromArrayType({inputDataArrayPtr->getArrayType()}).begin();
          const std::string destArrayStr = *IArray::StringListFromArrayType({arrayType}).begin();
          resultOutputActions.warnings().push_back({-8208, fmt::format("Cannot append data from input data object of array type {} to destination data object of array type {} because "
                                                                       "the array types do not match.",
                                                                       inputArrayStr, destArrayStr)});
          continue;
        }
        const usize srcNumComps = inputDataArrayPtr->getNumberOfComponents();
        const usize numComps = destDataArrayPtr->getNumberOfComponents();
        if(srcNumComps != numComps)
        {
          resultOutputActions.warnings().push_back(
              {-8209, fmt::format("Cannot append data from input data array with {} components to destination data array with {} components.", srcNumComps, numComps)});
          continue;
        }

        if(arrayType == IArray::ArrayType::DataArray)
        {
          DataType dataType1 = dynamic_cast<const IDataArray*>(inputDataArrayPtr)->getDataType();
          DataType dataType2 = dynamic_cast<const IDataArray*>(destDataArrayPtr)->getDataType();
          if(dataType1 != dataType2)
          {
            resultOutputActions.warnings().push_back(
                {-8211, fmt::format("Cannot append data from input data array with type {} to destination data array with type {} because the data array types do not match.",
                                    DataTypeToString(dataType1).str(), DataTypeToString(dataType2).str())});
            continue;
          }
        }

        if(arrayType == IArray::ArrayType::NeighborListArray)
        {
          DataType dataType1 = dynamic_cast<const INeighborList*>(inputDataArrayPtr)->getDataType();
          DataType dataType2 = dynamic_cast<const INeighborList*>(destDataArrayPtr)->getDataType();
          if(dataType1 != dataType2)
          {
            resultOutputActions.warnings().push_back(
                {-8211, fmt::format("Cannot append data from input data array with type {} to destination data array with type {} because the data array types do not match.",
                                    DataTypeToString(dataType1).str(), DataTypeToString(dataType2).str())});
            continue;
          }
        }
      }

      if(pSaveAsNewGeometry || destDataArrayPtr == nullptr)
      {
        // pSaveAsNewGeometry = true, destDataArray == valid -> create new geometry array
        // pSaveAsNewGeometry = true, destDataArray == nullptr -> create new geometry array
        // pSaveAsNewGeometry = false, destDataArray == nullptr -> create destination geometry array

        auto destArrayPath = destCellDataPath.createChildPath(name);
        auto newArrayPath = newCellDataPath.createChildPath(name);
        auto arrayType = inputDataArrayPtr != nullptr ? inputDataArrayPtr->getArrayType() : destDataArrayPtr->getArrayType();
        const auto& cellDataDims = pSaveAsNewGeometry ? newCellShape.value() : destCellDataPtr->getShape();
        if(arrayType == IArray::ArrayType::DataArray)
        {
          const auto* inputIDataArrayPtr = dataStructure.getDataAs<IDataArray>(inputDataArrayPath);
          const auto* destIDataArrayPtr = dataStructure.getDataAs<IDataArray>(destDataArrayPath);
          auto dataType = inputIDataArrayPtr != nullptr ? inputIDataArrayPtr->getDataType() : destIDataArrayPtr->getDataType();
          auto compShape = inputDataArrayPtr != nullptr ? inputDataArrayPtr->getComponentShape() : destDataArrayPtr->getComponentShape();
          auto cellArrayPath = pSaveAsNewGeometry ? newArrayPath : destArrayPath;
          auto createArrayAction = std::make_unique<CreateArrayAction>(dataType, cellDataDims, compShape, cellArrayPath, "", pDefaultValue);
          resultOutputActions.value().appendAction(std::move(createArrayAction));
        }
        if(arrayType == IArray::ArrayType::NeighborListArray)
        {
          const auto* inputINeighborlistPtr = dataStructure.getDataAs<INeighborList>(inputDataArrayPath);
          const auto* destINeighborlistPtr = dataStructure.getDataAs<INeighborList>(destDataArrayPath);
          auto dataType = inputINeighborlistPtr != nullptr ? inputINeighborlistPtr->getDataType() : destINeighborlistPtr->getDataType();
          auto cellArrayPath = pSaveAsNewGeometry ? newArrayPath : destArrayPath;
          auto createArrayAction = std::make_unique<CreateNeighborListAction>(dataType, cellDataDims, cellArrayPath);
          resultOutputActions.value().appendAction(std::move(createArrayAction));
        }
        if(arrayType == IArray::ArrayType::StringArray)
        {
          auto cellArrayPath = pSaveAsNewGeometry ? newArrayPath : destArrayPath;
          auto createArrayAction = std::make_unique<CreateStringArrayAction>(cellDataDims, cellArrayPath, pDefaultValue);
          resultOutputActions.value().appendAction(std::move(createArrayAction));
        }
      }

      addedArrayNames.push_back(name);
    }
  }

  if(!pSaveAsNewGeometry)
  {
    resultOutputActions.value().appendDeferredAction(std::make_unique<PreviewAppendedImageAction>(pDestinationGeometryPathValue, SizeVec3Type{newDims[0], newDims[1], newDims[2]}));
    resultOutputActions.warnings().push_back(
        {-8412, "You are appending cell data together which may change the number of features. As a result, any feature level attribute matrix data will likely be invalidated!"});
    preflightUpdatedValues.push_back({"Appended Image Geometry Info", geometry_helpers::description::GenerateGeometryInfo(newDims, spacing, origin, destGeometry.getUnits())});
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> AppendImageGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  AppendImageGeometryInputValues inputValues;

  inputValues.input_geometries_paths = filterArgs.value<std::vector<DataPath>>(k_InputGeometries_Key);
  inputValues.destination_geometry_path = filterArgs.value<DataPath>(k_DestinationGeometry_Key);
  inputValues.direction = static_cast<copy_from_array::Direction>(filterArgs.value<ChoicesParameter::ValueType>(k_Direction_Key));
  inputValues.check_resolution = filterArgs.value<bool>(k_CheckResolution_Key);
  inputValues.default_value = filterArgs.value<std::string>(k_DefaultValue_Key);
  inputValues.mirror_geometry = filterArgs.value<bool>(k_MirrorGeometry_Key);
  inputValues.save_as_new_geometry = filterArgs.value<bool>(k_SaveAsNewGeometry_Key);
  inputValues.new_geometry_path = filterArgs.value<DataPath>(k_NewGeometry_Key);

  return AppendImageGeometry(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_InputAttributeMatrixKey = "InputAttributeMatrix";
constexpr StringLiteralType k_DestinationAttributeMatrixKey = "DestinationAttributeMatrix";
constexpr StringLiteralType k_CheckResolutionKey = "CheckResolution";
} // namespace simpl
} // namespace

Result<Arguments> AppendImageGeometryFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = AppendImageGeometryFilter().getDefaultArguments();

  std::vector<Result<>> results;

  auto inputResult = simpl_conversion::ConvertParameter<simpl_conversion::SingleToMultiDataPathSelectionFilterParameterConverter>(args, json, simpl::k_InputAttributeMatrixKey, k_InputGeometries_Key);
  if(inputResult.valid())
  {
    // The legacy path selects cell data. Append uses its owning image geometry.
    const auto& cellDataPath = args.valueRef<std::vector<DataPath>>(k_InputGeometries_Key).front();
    if(cellDataPath.getLength() > 1)
    {
      args.insertOrAssign(k_InputGeometries_Key, std::vector<DataPath>{DataPath({cellDataPath[0]})});
    }
  }
  results.push_back(std::move(inputResult));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_DestinationAttributeMatrixKey, k_DestinationGeometry_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_CheckResolutionKey, k_CheckResolution_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
