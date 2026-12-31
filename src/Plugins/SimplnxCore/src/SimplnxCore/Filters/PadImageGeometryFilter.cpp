#include "PadImageGeometryFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/PadImageGeometry.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CopyDataObjectAction.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Actions/RenameDataAction.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"
#include "simplnx/Utilities/GeometryUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/SamplingUtils.hpp"

#include <functional>

using namespace nx::core;

namespace
{
constexpr std::array<std::array<int32, 2>, 3> k_NegativePadding = {{{-86019, -86020}, {-86021, -86022}, {-86023, -86024}}};
constexpr int32 k_PaddedDimensionsWarning = -86031;

Result<SizeVec3Type> ValidatePaddingParameters(const ImageGeom& srcGeom, const PadImageGeometryInputValues& inputValues)
{
  const std::array<bool, 3> active = {inputValues.pad_in_x, inputValues.pad_in_y, inputValues.pad_in_z};
  const std::array<std::reference_wrapper<const VectorInt32ParameterType::ValueType>, 3> vectors = {std::cref(inputValues.x_min_max), std::cref(inputValues.y_min_max),
                                                                                                    std::cref(inputValues.z_min_max)};
  std::array<std::array<int32, 2>, 3> padding{};
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(!active[axis])
    {
      continue;
    }
    const auto& values = vectors[axis].get();
    for(usize side = 0; side < 2; ++side)
    {
      if(values[side] < 0)
      {
        return MakeErrorResult<SizeVec3Type>(k_NegativePadding[axis][side],
                                             fmt::format("Parameter '{} Min & Max Padding' {} value {} must be nonnegative.", "XYZ"[axis], side == 0 ? "Min" : "Max", values[side]));
      }
      padding[axis][side] = values[side];
    }
  }
  return geometry_utilities::ComputePaddedDimensions(srcGeom.getDimensions(), padding, active);
}

} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
PadImageGeometryFilter::PadImageGeometryFilter() = default;

//------------------------------------------------------------------------------
PadImageGeometryFilter::~PadImageGeometryFilter() noexcept = default;

//------------------------------------------------------------------------------
std::string PadImageGeometryFilter::name() const
{
  return FilterTraits<PadImageGeometryFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string PadImageGeometryFilter::className() const
{
  return FilterTraits<PadImageGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid PadImageGeometryFilter::uuid() const
{
  return FilterTraits<PadImageGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string PadImageGeometryFilter::humanName() const
{
  return "Pad Image Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> PadImageGeometryFilter::defaultTags() const
{
  return {className(), "Core", "Generation", "Expand", "Image Geometry", "Create", "Append"};
}

//------------------------------------------------------------------------------
Parameters PadImageGeometryFilter::parameters() const
{
  Parameters params;
  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_PadXDim_Key, "Pad X Dimension", "Enable padding in the X dimension.", true));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_PadYDim_Key, "Pad Y Dimension", "Enable padding in the Y dimension.", true));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_PadZDim_Key, "Pad Z Dimension", "Enable padding in the Z dimension.", true));

  params.insert(std::make_unique<VectorInt32ParameterType>(k_XMinMax_Key, "X Min & Max Padding (in voxels)", "The Min and Max padding for X Axis", std::vector<int32>{0, 0},
                                                           std::vector<std::string>{"X Min", "X Max"}));
  params.insert(std::make_unique<VectorInt32ParameterType>(k_YMinMax_Key, "Y Min & Max Padding (in voxels)", "The Min and Max padding for Y Axis", std::vector<int32>{0, 0},
                                                           std::vector<std::string>{"Y Min", "Y Max"}));
  params.insert(std::make_unique<VectorInt32ParameterType>(k_ZMinMax_Key, "Z Min & Max Padding (in voxels)", "The Min and Max padding for Z Axis", std::vector<int32>{0, 0},
                                                           std::vector<std::string>{"Z Min", "Z Max"}));
  params.insert(std::make_unique<Int32ParameterType>(k_DefaultFillValue_Key, "Default Padding Value", "The value to apply to the added elements in each of the cell data arrays", 0));
  params.insert(std::make_unique<BoolParameter>(k_UpdateOrigin_Key, "Update Origin", "Should the origin of the Image Geometry be updated", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_PerformInPlace_Key, "Perform In Place", "Removes the original Image Geometry after filter is completed", true));

  params.insertSeparator(Parameters::Separator{"Input Image Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedImageGeometryPath_Key, "Image Geometry", "Select the Image Geometry Group from the DataStructure.", DataPath({"Image Geometry"}),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_AttributeMatrixPath_Key, "Cell Data", "The Attribute Matrix that holds the cell data for the geometry", DataPath{}));

  params.insertSeparator(Parameters::Separator{"Output Image Geometry"});
  params.insert(
      std::make_unique<DataGroupCreationParameter>(k_CreatedImageGeometryPath_Key, "Created Image Geometry", "The DataPath to store the created Image Geometry", DataPath({"Padded Image Geometry"})));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_PadXDim_Key, k_XMinMax_Key, true);
  params.linkParameters(k_PadYDim_Key, k_YMinMax_Key, true);
  params.linkParameters(k_PadZDim_Key, k_ZMinMax_Key, true);

  params.linkParameters(k_PerformInPlace_Key, k_CreatedImageGeometryPath_Key, false);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType PadImageGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType PadImageGeometryFilter::clone() const
{
  return std::make_unique<PadImageGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult PadImageGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                               const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto srcImagePath = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);
  auto destImagePath = filterArgs.value<DataPath>(k_CreatedImageGeometryPath_Key);

  auto pXMinMaxValue = filterArgs.value<VectorInt32ParameterType::ValueType>(k_XMinMax_Key);
  auto pYMinMaxValue = filterArgs.value<VectorInt32ParameterType::ValueType>(k_YMinMax_Key);
  auto pZMinMaxValue = filterArgs.value<VectorInt32ParameterType::ValueType>(k_ZMinMax_Key);
  auto pUpdateOriginValue = filterArgs.value<bool>(k_UpdateOrigin_Key);
  auto pAttributeMatrixPathValue = filterArgs.value<DataPath>(k_AttributeMatrixPath_Key);
  auto pPerformInPlace = filterArgs.value<bool>(k_PerformInPlace_Key);
  auto pPadXDim = filterArgs.value<BoolParameter::ValueType>(k_PadXDim_Key);
  auto pPadYDim = filterArgs.value<BoolParameter::ValueType>(k_PadYDim_Key);
  auto pPadZDim = filterArgs.value<BoolParameter::ValueType>(k_PadZDim_Key);
  auto pDefaultFillValue = filterArgs.value<int32>(k_DefaultFillValue_Key);

  if(!pPadXDim && !pPadYDim && !pPadZDim)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-67403, "At least one dimension must be selected to pad!")};
  }

  Result<OutputActions> resultOutputActions;

  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& srcImageGeom = dataStructure.getDataRefAs<ImageGeom>(srcImagePath);
  auto srcDims = srcImageGeom.getDimensions();
  auto srcOrigin = srcImageGeom.getOrigin();
  auto srcSpacing = srcImageGeom.getSpacing();

  PadImageGeometryInputValues validationInput{};
  validationInput.x_min_max = pXMinMaxValue;
  validationInput.y_min_max = pYMinMaxValue;
  validationInput.z_min_max = pZMinMaxValue;
  validationInput.pad_in_x = pPadXDim;
  validationInput.pad_in_y = pPadYDim;
  validationInput.pad_in_z = pPadZDim;
  auto dimensions = ValidatePaddingParameters(srcImageGeom, validationInput);
  SizeVec3Type destGeomDims = srcDims;
  FloatVec3Type targetOrigin = srcOrigin;
  bool useSourceOrigin = false;
  if(dimensions.invalid())
  {
    // Parameter diagnostics precede the shared dimension-overflow diagnostics.
    const auto& error = dimensions.errors().front();
    if(error.code != geometry_utilities::k_PaddedExtentOverflowError && error.code != geometry_utilities::k_PaddedTupleOverflowError)
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(dimensions))};
    }
    resultOutputActions.warnings().push_back({k_PaddedDimensionsWarning, error.message + " Execution checks final dimensions; preflight uses source dimensions and origin."});
    useSourceOrigin = true;
  }
  else
  {
    destGeomDims = dimensions.value();
  }
  if(pUpdateOriginValue)
  {
    const std::array<bool, 3> active = {pPadXDim, pPadYDim, pPadZDim};
    const std::array<std::reference_wrapper<const VectorInt32ParameterType::ValueType>, 3> vectors = {std::cref(pXMinMaxValue), std::cref(pYMinMaxValue), std::cref(pZMinMaxValue)};
    for(usize axis = 0; axis < 3; ++axis)
    {
      if(!active[axis])
      {
        continue;
      }
      const auto minimum = (vectors[axis].get())[0];
      // The image geometry action rejects a nonfinite origin.
      targetOrigin[axis] -= static_cast<float32>(minimum) * srcSpacing[axis];
    }
  }
  if(useSourceOrigin)
  {
    targetOrigin = srcOrigin;
  }

  // The ImageGeometryDimensions go from Fastest to Slowest, XYZ.
  std::vector<usize> destArrayDims = {destGeomDims[2], destGeomDims[1], destGeomDims[0]}; // The DataArray shape goes slowest to fastest (ZYX)
  std::vector<DataPath> ignorePaths;                                                      // already copied over so skip these when collecting child paths to finish copying over later

  if(pPerformInPlace)
  {
    // Generate a new name for the current Image Geometry
    auto tempPathVector = srcImagePath.getPathVector();
    std::string tempName = "." + tempPathVector.back();
    tempPathVector.back() = tempName;
    DataPath tempPath(tempPathVector);
    // Rename the current image geometry
    resultOutputActions.value().appendDeferredAction(std::make_unique<RenameDataAction>(srcImagePath, tempName));
    // After the execute function has been done, delete the moved image geometry
    resultOutputActions.value().appendDeferredAction(std::make_unique<DeleteDataAction>(tempPath));

    tempPathVector = srcImagePath.getPathVector();
    tempName = pad_image_geometry::k_TempGeometryName;
    tempPathVector.back() = tempName;
    destImagePath = DataPath({tempPathVector});
  }

  // This section gets the cell attribute matrix for the input Image Geometry and
  // then creates new arrays from each array that is in that attribute matrix. We
  // also push this attribute matrix into the `ignorePaths` variable since we do
  // not need to manually copy these arrays to the destination image geometry
  {
    // Get the name of the Cell Attribute Matrix, so we can use that in the CreateImageGeometryAction
    const AttributeMatrix* selectedCellDataPtr = srcImageGeom.getCellData();
    if(selectedCellDataPtr == nullptr)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(-67404, fmt::format("'{}' must have cell data attribute matrix", srcImagePath.toString()))};
    }
    std::string cellDataName = selectedCellDataPtr->getName();
    ignorePaths.push_back(srcImagePath.createChildPath(cellDataName));

    resultOutputActions.value().appendAction(std::make_unique<CreateImageGeometryAction>(destImagePath, destGeomDims.toContainer<CreateImageGeometryAction::DimensionType>(),
                                                                                         targetOrigin.toContainer<CreateImageGeometryAction::OriginType>(),
                                                                                         srcSpacing.toContainer<CreateImageGeometryAction::SpacingType>(), cellDataName, srcImageGeom.getUnits()));

    // Now loop over each array in the source image geometry's cell attribute matrix and create the corresponding arrays
    // in the destination image geometry's attribute matrix
    DataPath newCellAttributeMatrixPath = destImagePath.createChildPath(cellDataName);
    for(const auto& [identifier, object] : *selectedCellDataPtr)
    {
      const auto& srcArray = dynamic_cast<const IDataArray&>(*object);
      DataType dataType = srcArray.getDataType();
      ShapeType componentShape = srcArray.getIDataStoreRef().getComponentShape();
      DataPath dataArrayPath = newCellAttributeMatrixPath.createChildPath(srcArray.getName());
      resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(dataType, destArrayDims, std::move(componentShape), dataArrayPath));
    }

    // Store the preflight updated value(s) into the preflightUpdatedValues vector using the appropriate methods.
    std::string cropOptionsStr = "This filter will pad the image in the following dimension(s):  ";
    cropOptionsStr.append(pPadXDim ? "X" : "");
    cropOptionsStr.append(pPadYDim ? "Y" : "");
    cropOptionsStr.append(pPadZDim ? "Z" : "");
    preflightUpdatedValues.push_back({"Pad Dimensions", cropOptionsStr});

    preflightUpdatedValues.push_back({"Input Geometry Info", nx::core::geometry_helpers::description::GenerateGeometryInfo(srcImageGeom.getDimensions(), srcImageGeom.getSpacing(),
                                                                                                                           srcImageGeom.getOrigin(), srcImageGeom.getUnits())});
    preflightUpdatedValues.push_back({"Padded Image Geometry Info", nx::core::geometry_helpers::description::GenerateGeometryInfo(
                                                                        destGeomDims, srcSpacing.toContainer<CreateImageGeometryAction::SpacingType>(), targetOrigin, srcImageGeom.getUnits())});
  }

  // This section covers copying the other Attribute Matrix objects from the source geometry
  // to the destination geometry
  auto childPaths = GetAllChildDataPaths(dataStructure, srcImagePath, DataObject::Type::DataObject, ignorePaths);
  bool hasCopiedAttributeMatrix = false;
  if(childPaths.has_value())
  {
    for(const auto& childPath : childPaths.value())
    {
      if(dataStructure.getDataAs<AttributeMatrix>(childPath) != nullptr)
      {
        hasCopiedAttributeMatrix = true;
      }
      Result<DataPath> copiedChildPathResult = RebaseChildDataPath(childPath, srcImagePath, destImagePath);
      if(copiedChildPathResult.invalid())
      {
        return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(copiedChildPathResult))};
      }
      const DataPath& copiedChildPath = copiedChildPathResult.value();
      if(dataStructure.getDataAs<BaseGroup>(childPath) != nullptr)
      {
        std::vector<DataPath> allCreatedPaths = {copiedChildPath};
        auto pathsToBeCopied = GetAllChildDataPathsRecursive(dataStructure, childPath);
        if(pathsToBeCopied.has_value())
        {
          for(const auto& sourcePath : pathsToBeCopied.value())
          {
            hasCopiedAttributeMatrix = hasCopiedAttributeMatrix || dataStructure.getDataAs<AttributeMatrix>(sourcePath) != nullptr;
            Result<DataPath> createdPathResult = RebaseChildDataPath(sourcePath, srcImagePath, destImagePath);
            if(createdPathResult.invalid())
            {
              return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(createdPathResult))};
            }
            allCreatedPaths.push_back(std::move(createdPathResult.value()));
          }
        }
        resultOutputActions.value().appendAction(std::make_unique<CopyDataObjectAction>(childPath, copiedChildPath, allCreatedPaths));
      }
      else
      {
        resultOutputActions.value().appendAction(std::make_unique<CopyDataObjectAction>(childPath, copiedChildPath, std::vector<DataPath>{copiedChildPath}));
      }
    }
  }

  if(pPerformInPlace)
  {
    resultOutputActions.value().appendDeferredAction(std::make_unique<RenameDataAction>(destImagePath, srcImagePath.getTargetName()));
  }

  if(pDefaultFillValue != 0 &&
     ((pPadXDim && (pXMinMaxValue[0] > 0 || pXMinMaxValue[1] > 0)) || (pPadYDim && (pYMinMaxValue[0] > 0 || pYMinMaxValue[1] > 0)) || (pPadZDim && (pZMinMaxValue[0] > 0 || pZMinMaxValue[1] > 0))))
  {
    resultOutputActions.warnings().emplace_back(Warning{
        .code = -67401,
        .message =
            fmt::format("Default Padding Value is {}. This value is written into every Cell Data Array, including any Feature Ids array. The added cells then belong to Feature {}, so any Feature "
                        "data computed before this filter is no longer correct for that Feature. A negative value, or a value larger than the last Feature Id, creates Feature Ids that are not valid. "
                        "Use 0 to add background cells.",
                        pDefaultFillValue, pDefaultFillValue)});
  }

  if(!pUpdateOriginValue && hasCopiedAttributeMatrix && ((pPadXDim && pXMinMaxValue[0] > 0) || (pPadYDim && pYMinMaxValue[0] > 0) || (pPadZDim && pZMinMaxValue[0] > 0)))
  {
    resultOutputActions.warnings().emplace_back(Warning{
        .code = -67402,
        .message = "Update Origin is OFF and padding is added on the minimum side. The existing cells move to new physical coordinates. Values stored in physical coordinates in the copied Attribute "
                   "Matrices, such as Feature Centroids, no longer match the cells. Turn on Update Origin to keep the cells in place, or recompute those values."});
  }

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> PadImageGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                             const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  PadImageGeometryInputValues inputValues;

  inputValues.selected_image_geometry_path = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);
  inputValues.created_output_path = filterArgs.value<DataPath>(k_CreatedImageGeometryPath_Key);

  inputValues.x_min_max = filterArgs.value<VectorInt32ParameterType::ValueType>(k_XMinMax_Key);
  inputValues.y_min_max = filterArgs.value<VectorInt32ParameterType::ValueType>(k_YMinMax_Key);
  inputValues.z_min_max = filterArgs.value<VectorInt32ParameterType::ValueType>(k_ZMinMax_Key);
  inputValues.default_fill_value = filterArgs.value<int32>(k_DefaultFillValue_Key);
  inputValues.update_origin = filterArgs.value<bool>(k_UpdateOrigin_Key);
  inputValues.attribute_matrix_path = filterArgs.value<DataPath>(k_AttributeMatrixPath_Key);
  inputValues.remove_original_geometry = filterArgs.value<bool>(k_PerformInPlace_Key);
  inputValues.pad_in_x = filterArgs.value<BoolParameter::ValueType>(k_PadXDim_Key);
  inputValues.pad_in_y = filterArgs.value<BoolParameter::ValueType>(k_PadYDim_Key);
  inputValues.pad_in_z = filterArgs.value<BoolParameter::ValueType>(k_PadZDim_Key);

  return PadImageGeometry(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_AttributeMatrixPathKey = "AttributeMatrixPath";
constexpr StringLiteralType k_DefaultFillValueKey = "DefaultFillValue";
constexpr StringLiteralType k_UpdateOriginKey = "UpdateOrigin";
constexpr StringLiteralType k_XMinMaxKey = "XMinMax";
constexpr StringLiteralType k_YMinMaxKey = "YMinMax";
constexpr StringLiteralType k_ZMinMaxKey = "ZMinMax";
} // namespace simpl
} // namespace

//------------------------------------------------------------------------------
Result<Arguments> PadImageGeometryFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = PadImageGeometryFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionToGeometrySelectionFilterParameterConverter>(args, json, simpl::k_AttributeMatrixPathKey,
                                                                                                                                        k_SelectedImageGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_AttributeMatrixPathKey, k_AttributeMatrixPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_DefaultFillValueKey, k_DefaultFillValue_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_UpdateOriginKey, k_UpdateOrigin_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntVec2FilterParameterConverterType>(args, json, simpl::k_XMinMaxKey, k_XMinMax_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntVec2FilterParameterConverterType>(args, json, simpl::k_YMinMaxKey, k_YMinMax_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntVec2FilterParameterConverterType>(args, json, simpl::k_ZMinMaxKey, k_ZMinMax_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}

} // namespace nx::core
