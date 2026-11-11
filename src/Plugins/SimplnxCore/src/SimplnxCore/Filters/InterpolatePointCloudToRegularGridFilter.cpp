#include "InterpolatePointCloudToRegularGridFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/InterpolatePointCloudToRegularGrid.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/GeometryUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <cmath>

using namespace nx::core;

namespace
{
constexpr int32 k_KernelExtentDomain = -86163;
constexpr int32 k_KernelRadiusWarning = -86168;
constexpr int32 k_KernelProductWarning = -86169;
constexpr int32 k_KernelStorageWarning = -86170;
constexpr int32 k_SigmaSquareOverflow = -86135;
constexpr int32 k_SigmaSquareUnderflow = -86134;
constexpr int32 k_SigmaFinite = -86108;

/**
 * @brief Checks the active spatial parameter domains before output actions.
 * @param technique Selects uniform or Gaussian interpolation.
 * @param kernelSize Gives physical kernel extents in XYZ order.
 * @param sigmas Gives Gaussian standard deviations in cell offsets.
 * @pre kernelSize has three components; sigmas has three components when Gaussian interpolation is active.
 * @return The first active parameter error, otherwise success.
 */
Result<> ValidateInterpolationParameters(uint64 technique, nonstd::span<const float32> kernelSize, nonstd::span<const float32> sigmas)
{
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(!std::isfinite(kernelSize[axis]))
    {
      return MakeErrorResult(k_KernelExtentDomain, fmt::format("Kernel Size {} value {} must be finite and nonnegative.", "XYZ"[axis], kernelSize[axis]));
    }
    if(kernelSize[axis] < 0)
    {
      return MakeErrorResult(-11000, fmt::format("Kernel Size {} value {} must be nonnegative.", "XYZ"[axis], kernelSize[axis]));
    }
  }
  if(technique != InterpolatePointCloudToRegularGrid::k_Gaussian)
  {
    return {};
  }
  auto result = geometry_utilities::ValidateFiniteVector(sigmas, "Gaussian Sigmas", k_SigmaFinite);
  if(result.invalid())
  {
    return result;
  }
  result = geometry_utilities::ValidatePositiveFiniteVector(sigmas, "Gaussian Sigmas", -11000);
  if(result.invalid())
  {
    return result;
  }
  for(usize axis = 0; axis < 3; ++axis)
  {
    const float32 square = sigmas[axis] * sigmas[axis];
    if(square == 0)
    {
      return MakeErrorResult(k_SigmaSquareUnderflow, fmt::format("Gaussian Sigmas {} value {} has square {}. Its float32 square must be greater than 0.", "XYZ"[axis], sigmas[axis], square));
    }
    if(!std::isfinite(square))
    {
      return MakeErrorResult(k_SigmaSquareOverflow, fmt::format("Gaussian Sigmas {} value {} has nonfinite square {}. Its float32 square must be finite.", "XYZ"[axis], sigmas[axis], square));
    }
  }
  return {};
}
} // namespace

namespace nx::core
{

//------------------------------------------------------------------------------
std::string InterpolatePointCloudToRegularGridFilter::name() const
{
  return FilterTraits<InterpolatePointCloudToRegularGridFilter>::name;
}

//------------------------------------------------------------------------------
std::string InterpolatePointCloudToRegularGridFilter::className() const
{
  return FilterTraits<InterpolatePointCloudToRegularGridFilter>::className;
}

//------------------------------------------------------------------------------
Uuid InterpolatePointCloudToRegularGridFilter::uuid() const
{
  return FilterTraits<InterpolatePointCloudToRegularGridFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string InterpolatePointCloudToRegularGridFilter::humanName() const
{
  return "Interpolate Point Cloud to Regular Grid";
}

//------------------------------------------------------------------------------
std::vector<std::string> InterpolatePointCloudToRegularGridFilter::defaultTags() const
{
  return {className(), "Geometry", "Gaussian", "Kernel", "Interpolation", "Point Cloud", "Vertex Geometry"};
}

//------------------------------------------------------------------------------
Parameters InterpolatePointCloudToRegularGridFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "Specifies whether or not to use a mask array", false));
  params.insertLinkableParameter(
      std::make_unique<ChoicesParameter>(k_InterpolationTechnique_Key, "Interpolation Technique", "Selected Interpolation Technique", 0, std::vector<std::string>{"Uniform", "Gaussian"}));
  params.insert(
      std::make_unique<VectorFloat32ParameterType>(k_KernelSize_Key, "Kernel Size", "Specifies the kernel size", std::vector<float32>{1.0f, 1.0f, 1.0f}, std::vector<std::string>{"x", "y", "z"}));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_GaussianSigmas_Key, "Gaussian Sigmas", "Specifies the Gaussian sigmas", std::vector<float32>{1.0f, 1.0f, 1.0f},
                                                             std::vector<std::string>{"x", "y", "z"}));

  params.insertSeparator(Parameters::Separator{"Destination Image Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedImageGeometryPath_Key, "Interpolated Image Geometry", "DataPath to interpolated geometry", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));

  params.insertSeparator(Parameters::Separator{"Input Vertex Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedVertexGeometryPath_Key, "Vertex Geometry to Interpolate", "DataPath to geometry to interpolate", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Vertex}));

  params.insert(std::make_unique<ArraySelectionParameter>(k_InputMaskPath_Key, "Mask", "DataPath to the boolean or uint8 mask array. Values that are true will mark that vertex as usable.", DataPath{},
                                                          ArraySelectionParameter::AllowedTypeSetType{DataType::boolean, DataType::uint8}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insert(std::make_unique<MultiArraySelectionParameter>(k_InterpolateArrays_Key, "Attribute Arrays to Interpolate", "DataPaths to interpolate", std::vector<DataPath>(),
                                                               MultiArraySelectionParameter::AllowedTypeSetType{IArray::ArrayType::DataArray}, GetAllNumericTypes(),
                                                               MultiArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_CopyArrays_Key, "Attribute Arrays to Copy", "DataPaths to copy", std::vector<DataPath>(),
                                                               MultiArraySelectionParameter::AllowedTypeSetType{IArray::ArrayType::DataArray}, GetAllNumericTypes(),
                                                               MultiArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Data Object(s)"});
  // params.insert(std::make_unique<DataObjectNameParameter>(k_InterpolatedGroupName_Key, "Interpolated Group", "DataPath to created DataGroup for interpolated data", "InterpolatedData"));

  params.insertSeparator(Parameters::Separator{"Statistics Options"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindLength_Key, "Find Length", "Compute the number of contributions per voxel", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindMin_Key, "Find Minimum", "Compute the minimum weighted value per voxel", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindMax_Key, "Find Maximum", "Compute the maximum weighted value per voxel", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindMean_Key, "Find Mean", "Compute the mean weighted value per voxel", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindStdDeviation_Key, "Find Standard Deviation", "Compute the standard deviation of weighted values per voxel", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindSummation_Key, "Find Summation", "Compute the sum of weighted values per voxel", false));

  params.insert(std::make_unique<DataObjectNameParameter>(k_LengthSuffix_Key, "Length Suffix", "Suffix appended to array name for length output", "_Length"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_MinSuffix_Key, "Minimum Suffix", "Suffix appended to array name for minimum output", "_Minimum"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_MaxSuffix_Key, "Maximum Suffix", "Suffix appended to array name for maximum output", "_Maximum"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_MeanSuffix_Key, "Mean Suffix", "Suffix appended to array name for mean output", "_Mean"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_StdDeviationSuffix_Key, "Standard Deviation Suffix", "Suffix appended to array name for standard deviation output", "_StdDeviation"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_SummationSuffix_Key, "Summation Suffix", "Suffix appended to array name for summation output", "_Summation"));

  // Link parameters
  params.linkParameters(k_UseMask_Key, k_InputMaskPath_Key, std::make_any<bool>(true));
  params.linkParameters(k_InterpolationTechnique_Key, k_GaussianSigmas_Key, std::make_any<uint64>(InterpolatePointCloudToRegularGrid::k_Gaussian));
  params.linkParameters(k_FindLength_Key, k_LengthSuffix_Key, std::make_any<bool>(true));
  params.linkParameters(k_FindMin_Key, k_MinSuffix_Key, std::make_any<bool>(true));
  params.linkParameters(k_FindMax_Key, k_MaxSuffix_Key, std::make_any<bool>(true));
  params.linkParameters(k_FindMean_Key, k_MeanSuffix_Key, std::make_any<bool>(true));
  params.linkParameters(k_FindStdDeviation_Key, k_StdDeviationSuffix_Key, std::make_any<bool>(true));
  params.linkParameters(k_FindSummation_Key, k_SummationSuffix_Key, std::make_any<bool>(true));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType InterpolatePointCloudToRegularGridFilter::parametersVersion() const
{
  return 4;
  // Version 4 Changes
  // Removed 'voxel_indices_path' key - Voxel indices are now computed on-the-fly from vertex coordinates
  // Version 3 Changes
  // Removed the 'interpolated_group_name' key - The data is all stored in the Cell Data of the target ImageGeom
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType InterpolatePointCloudToRegularGridFilter::clone() const
{
  return std::make_unique<InterpolatePointCloudToRegularGridFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult InterpolatePointCloudToRegularGridFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                                 const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto interpolationTechnique = filterArgs.value<uint64>(k_InterpolationTechnique_Key);
  auto kernelSize = filterArgs.value<std::vector<float32>>(k_KernelSize_Key);
  auto sigmas = filterArgs.value<std::vector<float32>>(k_GaussianSigmas_Key);

  // Input Image Geometry
  auto imageGeomPath = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);

  // Input Vertex Geometry and Data
  auto useMask = filterArgs.value<bool>(k_UseMask_Key);
  auto vertexGeomPath = filterArgs.value<DataPath>(k_SelectedVertexGeometryPath_Key);
  auto interpolatedDataPaths = filterArgs.value<std::vector<DataPath>>(k_InterpolateArrays_Key);
  auto copyDataPaths = filterArgs.value<std::vector<DataPath>>(k_CopyArrays_Key);

  // Statistics Options
  auto findLength = filterArgs.value<bool>(k_FindLength_Key);
  auto findMin = filterArgs.value<bool>(k_FindMin_Key);
  auto findMax = filterArgs.value<bool>(k_FindMax_Key);
  auto findMean = filterArgs.value<bool>(k_FindMean_Key);
  auto findStdDeviation = filterArgs.value<bool>(k_FindStdDeviation_Key);
  auto findSummation = filterArgs.value<bool>(k_FindSummation_Key);

  auto lengthSuffix = filterArgs.value<std::string>(k_LengthSuffix_Key);
  auto minSuffix = filterArgs.value<std::string>(k_MinSuffix_Key);
  auto maxSuffix = filterArgs.value<std::string>(k_MaxSuffix_Key);
  auto meanSuffix = filterArgs.value<std::string>(k_MeanSuffix_Key);
  auto stdDeviationSuffix = filterArgs.value<std::string>(k_StdDeviationSuffix_Key);
  auto summationSuffix = filterArgs.value<std::string>(k_SummationSuffix_Key);

  OutputActions actions;

  if(auto validation = ValidateInterpolationParameters(interpolationTechnique, kernelSize, sigmas); validation.invalid())
  {
    return {ConvertResultTo<OutputActions>(std::move(validation), {})};
  }

  const auto& imageGeomRef = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  InterpolatePointCloudToRegularGridInputValues layoutInput{};
  layoutInput.kernel_size = kernelSize;
  layoutInput.image_geom_path = imageGeomPath;
  auto kernelLayout = InterpolatePointCloudToRegularGrid::ComputeKernelLayout(imageGeomRef, layoutInput);
  const DataPath interpolatedGroupPath = imageGeomRef.getCellDataPath();
  const SizeVec3Type imageDims = imageGeomRef.getDimensions();
  ShapeType tupleDims = {imageDims[2], imageDims[1], imageDims[0]};

  const auto* vertexGeomPtr = dataStructure.getDataAs<VertexGeom>(vertexGeomPath);
  std::vector<DataPath> dataArrays = {vertexGeomPath.createChildPath(vertexGeomPtr->getVertices()->getName())};

  // Create flat DataArrays for interpolated arrays (output type = float64)
  for(const auto& interpolatePath : interpolatedDataPaths)
  {
    dataArrays.push_back(interpolatePath);

    const auto* srcDataArrayPtr = dataStructure.getDataAs<IDataArray>(interpolatePath);
    if(srcDataArrayPtr->getDataType() == DataType::boolean)
    {
      return MakePreflightErrorResult(-205, fmt::format("Boolean array '{}' cannot be selected for interpolation. Select a numeric array.", interpolatePath.toString()));
    }
    if(srcDataArrayPtr->getNumberOfComponents() != 1)
    {
      return MakePreflightErrorResult(-11002, fmt::format("Attribute Arrays selected for interpolation must be scalar arrays"));
    }
    const std::string& destArrayName = srcDataArrayPtr->getName();

    // Create the interpolated (weighted average) output array as float64
    {
      auto arrayPath = interpolatedGroupPath.createChildPath(destArrayName);
      auto createAction = std::make_unique<CreateArrayAction>(DataType::float64, tupleDims, ShapeType{1}, arrayPath);
      actions.appendAction(std::move(createAction));
    }

    // Create statistics output arrays
    if(findLength)
    {
      auto arrayPath = interpolatedGroupPath.createChildPath(destArrayName + lengthSuffix);
      auto createAction = std::make_unique<CreateArrayAction>(DataType::uint64, tupleDims, ShapeType{1}, arrayPath);
      actions.appendAction(std::move(createAction));
    }
    if(findMin)
    {
      auto arrayPath = interpolatedGroupPath.createChildPath(destArrayName + minSuffix);
      auto createAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, ShapeType{1}, arrayPath);
      actions.appendAction(std::move(createAction));
    }
    if(findMax)
    {
      auto arrayPath = interpolatedGroupPath.createChildPath(destArrayName + maxSuffix);
      auto createAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, ShapeType{1}, arrayPath);
      actions.appendAction(std::move(createAction));
    }
    if(findMean)
    {
      auto arrayPath = interpolatedGroupPath.createChildPath(destArrayName + meanSuffix);
      auto createAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, ShapeType{1}, arrayPath);
      actions.appendAction(std::move(createAction));
    }
    if(findStdDeviation)
    {
      auto arrayPath = interpolatedGroupPath.createChildPath(destArrayName + stdDeviationSuffix);
      auto createAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, ShapeType{1}, arrayPath);
      actions.appendAction(std::move(createAction));
    }
    if(findSummation)
    {
      auto arrayPath = interpolatedGroupPath.createChildPath(destArrayName + summationSuffix);
      auto createAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, ShapeType{1}, arrayPath);
      actions.appendAction(std::move(createAction));
    }
  }

  // Create flat DataArrays for copy arrays (matching source type)
  for(const auto& copyPath : copyDataPaths)
  {
    dataArrays.push_back(copyPath);

    const auto* srcDataArrayPtr = dataStructure.getDataAs<IDataArray>(copyPath);
    if(srcDataArrayPtr->getDataType() == DataType::boolean)
    {
      return MakePreflightErrorResult(-205, fmt::format("Boolean array '{}' cannot be selected for copying. Select a numeric array.", copyPath.toString()));
    }
    if(srcDataArrayPtr->getNumberOfComponents() != 1)
    {
      return MakePreflightErrorResult(-11002, fmt::format("Attribute Arrays selected for copying must be scalar arrays"));
    }
    auto dataType = srcDataArrayPtr->getDataType();
    auto destArrayDataPath = interpolatedGroupPath.createChildPath(srcDataArrayPtr->getName());
    auto createAction = std::make_unique<CreateArrayAction>(dataType, tupleDims, srcDataArrayPtr->getComponentShape(), destArrayDataPath);
    actions.appendAction(std::move(createAction));
  }

  // Validate input arrays have matching tuples
  if(useMask)
  {
    dataArrays.push_back(filterArgs.value<DataPath>(k_InputMaskPath_Key));
  }

  auto tupleValidityCheck = dataStructure.validateNumberOfTuples(dataArrays);
  if(!tupleValidityCheck)
  {
    return {.output_actions =
                MakeErrorResult<OutputActions>(-11003, fmt::format("The following DataArrays all must have equal number of tuples but this was not satisfied.\n{}", tupleValidityCheck.error()))};
  }

  Result<OutputActions> output;
  output.value() = std::move(actions);
  if(kernelLayout.invalid())
  {
    const auto& error = kernelLayout.errors().front();
    int32 warning = k_KernelStorageWarning;
    switch(error.code)
    {
    case InterpolatePointCloudToRegularGrid::k_KernelRadiusRepresentation:
      warning = k_KernelRadiusWarning;
      break;
    case InterpolatePointCloudToRegularGrid::k_KernelProductRepresentation:
      warning = k_KernelProductWarning;
      break;
    case InterpolatePointCloudToRegularGrid::k_KernelStorageRepresentation:
    default:
      break;
    }
    output.warnings().push_back({warning, fmt::format("{} Preflight defers kernel setup until final Image Geometry metadata is available.", error.message)});
  }
  return {.output_actions = std::move(output)};
}

//------------------------------------------------------------------------------
Result<> InterpolatePointCloudToRegularGridFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                               const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  InterpolatePointCloudToRegularGridInputValues inputValues;

  inputValues.interpolation_technique = filterArgs.value<uint64>(k_InterpolationTechnique_Key);
  inputValues.vertex_geom_path = filterArgs.value<DataPath>(k_SelectedVertexGeometryPath_Key);
  inputValues.image_geom_path = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);
  inputValues.interpolated_data_paths = filterArgs.value<std::vector<DataPath>>(k_InterpolateArrays_Key);
  inputValues.copy_data_paths = filterArgs.value<std::vector<DataPath>>(k_CopyArrays_Key);
  inputValues.kernel_size = filterArgs.value<std::vector<float32>>(k_KernelSize_Key);
  inputValues.sigmas = filterArgs.value<std::vector<float32>>(k_GaussianSigmas_Key);
  inputValues.use_mask = filterArgs.value<bool>(k_UseMask_Key);
  inputValues.mask_data_path = filterArgs.value<DataPath>(k_InputMaskPath_Key);

  inputValues.find_length = filterArgs.value<bool>(k_FindLength_Key);
  inputValues.find_min = filterArgs.value<bool>(k_FindMin_Key);
  inputValues.find_max = filterArgs.value<bool>(k_FindMax_Key);
  inputValues.find_mean = filterArgs.value<bool>(k_FindMean_Key);
  inputValues.find_std_deviation = filterArgs.value<bool>(k_FindStdDeviation_Key);
  inputValues.find_summation = filterArgs.value<bool>(k_FindSummation_Key);

  inputValues.length_suffix = filterArgs.value<std::string>(k_LengthSuffix_Key);
  inputValues.min_suffix = filterArgs.value<std::string>(k_MinSuffix_Key);
  inputValues.max_suffix = filterArgs.value<std::string>(k_MaxSuffix_Key);
  inputValues.mean_suffix = filterArgs.value<std::string>(k_MeanSuffix_Key);
  inputValues.std_deviation_suffix = filterArgs.value<std::string>(k_StdDeviationSuffix_Key);
  inputValues.summation_suffix = filterArgs.value<std::string>(k_SummationSuffix_Key);

  return InterpolatePointCloudToRegularGrid(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_UseMaskKey = "UseMask";
constexpr StringLiteralType k_InterpolationTechniqueKey = "InterpolationTechnique";
constexpr StringLiteralType k_KernelSizeKey = "KernelSize";
constexpr StringLiteralType k_SigmasKey = "Sigmas";
constexpr StringLiteralType k_DataContainerNameKey = "DataContainerName";
constexpr StringLiteralType k_InterpolatedDataContainerNameKey = "InterpolatedDataContainerName";
constexpr StringLiteralType k_MaskArrayPathKey = "MaskArrayPath";
constexpr StringLiteralType k_ArraysToInterpolateKey = "ArraysToInterpolate";
constexpr StringLiteralType k_ArraysToCopyKey = "ArraysToCopy";
constexpr StringLiteralType k_InterpolatedAttributeMatrixNameKey = "InterpolatedAttributeMatrixName";
} // namespace simpl
} // namespace

Result<Arguments> InterpolatePointCloudToRegularGridFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = InterpolatePointCloudToRegularGridFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_UseMaskKey, k_UseMask_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedChoicesFilterParameterConverter>(args, json, simpl::k_InterpolationTechniqueKey, k_InterpolationTechnique_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_KernelSizeKey, k_KernelSize_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_SigmasKey, k_GaussianSigmas_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_DataContainerNameKey, k_SelectedImageGeometryPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_InterpolatedDataContainerNameKey, k_SelectedVertexGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_MaskArrayPathKey, k_InputMaskPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::MultiDataArraySelectionFilterParameterConverter>(args, json, simpl::k_ArraysToInterpolateKey, k_InterpolateArrays_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::MultiDataArraySelectionFilterParameterConverter>(args, json, simpl::k_ArraysToCopyKey, k_CopyArrays_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}

} // namespace nx::core
