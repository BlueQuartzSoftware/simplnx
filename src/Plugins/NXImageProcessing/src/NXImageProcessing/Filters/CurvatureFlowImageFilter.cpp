#include "CurvatureFlowImageFilter.hpp"

#include "NXImageProcessing/utils/ImageFilterTemplateExecutors.hpp"
#include "NXImageProcessing/utils/TerminalConversionDiagnostics.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"

#include <fmt/format.h>

#include <cmath>
#include <utility>

using namespace nx::core;

namespace nx::core
{
std::string CurvatureFlowImageFilter::name() const
{
  return FilterTraits<CurvatureFlowImageFilter>::name;
}
std::string CurvatureFlowImageFilter::className() const
{
  return FilterTraits<CurvatureFlowImageFilter>::className;
}
Uuid CurvatureFlowImageFilter::uuid() const
{
  return FilterTraits<CurvatureFlowImageFilter>::uuid;
}
std::string CurvatureFlowImageFilter::humanName() const
{
  return "Curvature Flow Image Filter";
}
std::vector<std::string> CurvatureFlowImageFilter::defaultTags() const
{
  return {className(), "NXImageProcessing", "Smoothing", "CurvatureFlow", "PDE"};
}

Parameters CurvatureFlowImageFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Float64ParameterType>(k_TimeStep_Key, "Time Step", "The finite, nonnegative interval between updates. Zero copies the input exactly.", 0.05));
  params.insert(std::make_unique<UInt32ParameterType>(k_NumberOfIterations_Key, "Number Of Iterations", "The number of update iterations. Zero copies the input exactly.", 5u));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputImageGeomPath_Key, "Image Geometry", "Select the Image Geometry Group from the DataStructure.", DataPath({"Image Geometry"}),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_InputImageDataPath_Key, "Input Cell Data", "The image data that will be processed by this filter.", DataPath{}, GetDataArrayOnlyTypes(),
                                                          nx::core::image_processing::GetScalarNumericTypes(), ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Cell Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_OutputImageArrayName_Key, "Output Cell Data",
                                                          "The result of the processing will be stored in this Data Array inside the same group as the input data.", "Output Image Data"));
  return params;
}

IFilter::VersionType CurvatureFlowImageFilter::parametersVersion() const
{
  return 1;
}
IFilter::UniquePointerType CurvatureFlowImageFilter::clone() const
{
  return std::make_unique<CurvatureFlowImageFilter>();
}

IFilter::PreflightResult CurvatureFlowImageFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                 const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  Result<OutputActions> resultOutputActions = image_processing::PreflightFullOverwriteImageFilter(dataStructure, selectedInputArray, imageGeomPath, outputArrayPath);
  const auto timeStep = filterArgs.value<float64>(k_TimeStep_Key);
  if(resultOutputActions.valid() && (!std::isfinite(timeStep) || timeStep < 0.0))
  {
    constexpr int32 k_InvalidTimeStep = -28800;
    resultOutputActions = MergeResults(
        std::move(resultOutputActions),
        MakeErrorResult<OutputActions>(
            k_InvalidTimeStep, fmt::format("Curvature Flow Time Step must be finite and nonnegative. Received {}. Enter zero for an exact copy or a positive finite value for smoothing.", timeStep)));
  }
  return {.output_actions = std::move(resultOutputActions)};
}

Result<> CurvatureFlowImageFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                               const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  auto timeStep = filterArgs.value<float64>(k_TimeStep_Key);
  auto numberOfIterations = filterArgs.value<uint32>(k_NumberOfIterations_Key);

  auto result =
      image_processing::ExecuteFiniteDifferenceImageFilter<image_processing::detail::CurvatureFlowFn, image_processing::AllNumeric, true, image_processing::detail::ReportCurvatureFlowConversion>(
          dataStructure, imageGeomPath, selectedInputArray, outputArrayPath, image_processing::detail::CurvatureFlowFn{}, timeStep, numberOfIterations, shouldCancel, messageHandler);
  const auto appendOutputContext = [&](auto& diagnostic) {
    const auto type = dataStructure.getDataRefAs<IDataArray>(outputArrayPath).getDataType();
    diagnostic.message += fmt::format(" Output array '{}' has type '{}'.", outputArrayPath.toString(), DataTypeToString(type).view());
  };
  if(result.invalid())
  {
    for(auto& error : result.errors())
    {
      if(error.code == image_processing::detail::k_CurvatureFlowNonFiniteIntegerOutput)
      {
        appendOutputContext(error);
      }
    }
  }
  for(auto& warning : result.warnings())
  {
    if(warning.code == image_processing::detail::k_CurvatureFlowClippedIntegerOutput)
    {
      appendOutputContext(warning);
    }
  }
  return image_processing::detail::FinishCheckedImageExecution(std::move(result), shouldCancel);
}
} // namespace nx::core
