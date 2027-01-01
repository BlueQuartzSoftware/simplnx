#include "ComputeGBCDPoleFigureFilter.hpp"
#include "OrientationAnalysis/Filters/Algorithms/ComputeGBCDPoleFigureDirect.hpp"
#include "OrientationAnalysis/Filters/Algorithms/ComputeGBCDPoleFigureScanline.hpp"

#include "simplnx/Utilities/AlgorithmDispatch.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <fmt/ranges.h>

#include <algorithm>
#include <filesystem>

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeGBCDPoleFigureFilter::name() const
{
  return FilterTraits<ComputeGBCDPoleFigureFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeGBCDPoleFigureFilter::className() const
{
  return FilterTraits<ComputeGBCDPoleFigureFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeGBCDPoleFigureFilter::uuid() const
{
  return FilterTraits<ComputeGBCDPoleFigureFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeGBCDPoleFigureFilter::humanName() const
{
  return "Compute GBCD Pole Figure";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeGBCDPoleFigureFilter::defaultTags() const
{
  return {className(), "IO", "Output", "Write", "Export", "Pole Figure", "GBCD", "Generate"};
}

//------------------------------------------------------------------------------
Parameters ComputeGBCDPoleFigureFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Int32ParameterType>(k_PhaseOfInterest_Key, "Phase of Interest", "Index of the Ensemble for which to plot the pole figure", 1));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_MisorientationRotation_Key, "Misorientation Angle-Axis", "Angle-Axis values for drawing GBCD",
                                                             std::vector<float32>{60.0F, 1.0F, 1.0F, 1.0F}, std::vector<std::string>{"Angle (Deg)", "h", "k", "l"}));
  params.insert(std::make_unique<Int32ParameterType>(k_OutputImageDimension_Key, "Output Image Dimension", "The width and height, in pixels, of the square output image. Must be at least 1.", 100,
                                                     Int32ParameterType::BoundsType::AtLeast(1)));
  params.insertSeparator(Parameters::Separator{"Input Triangle Ensemble Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_GBCDArrayPath_Key, "Input GBCD",
                                                          "5 parameter GBCD data. The 6th component is used internally to track the northern vs. southern hemisphere of the Lambert sphere",
                                                          DataPath({"Face Ensemble Data", "GBCD"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float64}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CrystalStructuresArrayPath_Key, "Crystal Structures", "Enumeration representing the crystal structure for each Ensemble",
                                                          DataPath({"Ensemble Data", "CrystalStructures"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Output Pole Figure"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_ImageGeometryName_Key, "Image Geometry", "The path to the created image geometry", DataPath({"GBCD Pole Figure"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellAttributeMatrixName_Key, "Cell Attribute Matrix Name", "The name of the cell attribute matrix for the created image geometry",
                                                          ImageGeom::k_CellAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellIntensityArrayName_Key, "Cell MRD Array Name", "The name of the created cell intensity data array", "MRD"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeGBCDPoleFigureFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeGBCDPoleFigureFilter::clone() const
{
  return std::make_unique<ComputeGBCDPoleFigureFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeGBCDPoleFigureFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                    const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pPhaseOfInterestValue = filterArgs.value<int32>(k_PhaseOfInterest_Key);
  auto pMisorientationRotationValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MisorientationRotation_Key);
  auto pOutputImageDimension = static_cast<usize>(filterArgs.value<int32>(k_OutputImageDimension_Key));
  auto pGBCDArrayPathValue = filterArgs.value<DataPath>(k_GBCDArrayPath_Key);
  auto pCrystalStructuresArrayPathValue = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  auto pImageGeometryPath = filterArgs.value<DataPath>(k_ImageGeometryName_Key);
  auto pCellAttributeMatrixName = filterArgs.value<std::string>(k_CellAttributeMatrixName_Key);
  auto pCellIntensityArrayName = filterArgs.value<std::string>(k_CellIntensityArrayName_Key);

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  if(Result<> axisResult = ComputeGBCDPoleFigureDirect::ValidateMisorientationAxis(pMisorientationRotationValue); axisResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(axisResult), {})};
  }

  const auto& gbcd = dataStructure.getDataRefAs<Float64ArrayType>(pGBCDArrayPathValue);

  const auto componentShape = gbcd.getComponentShape();
  if(componentShape.size() != 6 || componentShape[5] != 2 || std::ranges::any_of(componentShape, [](usize dimension) { return dimension == 0; }))
  {
    return {.output_actions =
                MakeErrorResult<OutputActions>(-34645, fmt::format("The DataArray '{}' selected for **Input GBCD** has component shape [{}]. The GBCD DataArray must have 6 component dimensions: 5 "
                                                                   "positive bin dimensions followed by a final dimension of 2 (hemispheres).",
                                                                   pGBCDArrayPathValue.toString(), fmt::join(componentShape, ", ")))};
  }

  auto numEnsembles = gbcd.getNumberOfTuples();
  if(numEnsembles.has_value() && static_cast<usize>(pPhaseOfInterestValue) >= numEnsembles->value)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-34642, fmt::format("The phase index {} is larger than the number of Ensembles {}", pPhaseOfInterestValue, numEnsembles->value))};
  }

  std::vector<usize> imageDims = {pOutputImageDimension, pOutputImageDimension, 1ULL}; // Image Geometry wants the tuple dims as XYZ
  auto createImageGeometryAction =
      std::make_unique<CreateImageGeometryAction>(pImageGeometryPath, imageDims, CreateImageGeometryAction::OriginType{-1.0f, -1.0f, 0.0f},
                                                  CreateImageGeometryAction::SpacingType{2.0f / static_cast<float32>(pOutputImageDimension), 2.0f / static_cast<float32>(pOutputImageDimension),
                                                                                         2.0f / static_cast<float32>(pOutputImageDimension)},
                                                  pCellAttributeMatrixName, IGeometry::LengthUnit::Unspecified);
  resultOutputActions.value().appendAction(std::move(createImageGeometryAction));

  ShapeType cDims = {1};
  auto tDimsResult = TupleShapeType::Create({1ULL, pOutputImageDimension, pOutputImageDimension}, pImageGeometryPath.toString());
  if(tDimsResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(tDimsResult))};
  }
  const auto& tDims = tDimsResult.value(); // The DataArray Tuple Dims should be slowest to fastest, "C" Order

  DataPath cellIntensityArrayPath = pImageGeometryPath.createChildPath(pCellAttributeMatrixName).createChildPath(pCellIntensityArrayName);
  auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float64, tDims, cDims, cellIntensityArrayPath);
  resultOutputActions.value().appendAction(std::move(createArrayAction));

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeGBCDPoleFigureFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                  const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeGBCDPoleFigureInputValues inputValues;
  inputValues.phase_of_interest = filterArgs.value<int32>(k_PhaseOfInterest_Key);
  inputValues.misorientation_rotation = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MisorientationRotation_Key);
  inputValues.gbcd_array_path = filterArgs.value<DataPath>(k_GBCDArrayPath_Key);
  inputValues.crystal_structures_array_path = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  inputValues.output_image_dimension = filterArgs.value<int32>(k_OutputImageDimension_Key);
  inputValues.image_geometry_path = filterArgs.value<DataPath>(k_ImageGeometryName_Key);
  inputValues.cell_attribute_matrix_name = filterArgs.value<std::string>(k_CellAttributeMatrixName_Key);
  inputValues.cell_intensity_array_name = filterArgs.value<std::string>(k_CellIntensityArrayName_Key);

  auto* gbcdArrayPtr = dataStructure.getDataAs<IDataArray>(inputValues.gbcd_array_path);
  // A disk-backed GBCD selects the phase-slice scanline executor. A resident
  // GBCD selects the full-cache direct executor.
  return DispatchAlgorithm<ComputeGBCDPoleFigureDirect, ComputeGBCDPoleFigureScanline>({gbcdArrayPtr}, dataStructure, messageHandler, shouldCancel, &inputValues);
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_PhaseOfInterestKey = "PhaseOfInterest";
constexpr StringLiteralType k_MisorientationRotationKey = "MisorientationRotation";
constexpr StringLiteralType k_OutputFileKey = "OutputFile";
constexpr StringLiteralType k_OutputDimensionKey = "OutputDimension";
constexpr StringLiteralType k_GBCDArrayPathKey = "GBCDArrayPath";
constexpr StringLiteralType k_CrystalStructuresArrayPathKey = "CrystalStructuresArrayPath";
constexpr StringLiteralType k_DataContainerNameKey = "DataContainerName";
constexpr StringLiteralType k_CellAttributeMatrixNameKey = "CellAttributeMatrixName";
constexpr StringLiteralType k_IntensityArrayNameKey = "IntensityArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeGBCDPoleFigureFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeGBCDPoleFigureFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_PhaseOfInterestKey, k_PhaseOfInterest_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::AxisAngleFilterParameterConverter<float32>>(args, json, simpl::k_MisorientationRotationKey, k_MisorientationRotation_Key));
  Result<> dimResult = simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_OutputDimensionKey, k_OutputImageDimension_Key);
  if(dimResult.valid())
  {
    // Version 6.5 can omit this parameter. Retain it only when conversion succeeds.
    results.push_back(std::move(dimResult));
  }
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_GBCDArrayPathKey, k_GBCDArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CrystalStructuresArrayPathKey, k_CrystalStructuresArrayPath_Key));
  Result<> imageResult = simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_DataContainerNameKey, k_ImageGeometryName_Key);
  if(imageResult.invalid())
  {
    // 6.5 pulled this from crystal structures array
    results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_CrystalStructuresArrayPathKey, k_ImageGeometryName_Key));
  }
  else
  {
    results.push_back(std::move(imageResult));
  }
  Result<> cellAMResult =
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_CellAttributeMatrixNameKey, k_CellAttributeMatrixName_Key);
  if(cellAMResult.valid())
  {
    // Version 6.5 can omit this parameter. Retain it only when conversion succeeds.
    results.push_back(std::move(cellAMResult));
  }
  Result<> intensityResult = simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_IntensityArrayNameKey, k_CellIntensityArrayName_Key);
  if(intensityResult.valid())
  {
    // Version 6.5 can omit this parameter. Retain it only when conversion succeeds.
    results.push_back(std::move(intensityResult));
  }

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
