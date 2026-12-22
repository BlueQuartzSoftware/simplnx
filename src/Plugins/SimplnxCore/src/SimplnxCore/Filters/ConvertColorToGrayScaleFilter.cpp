#include "ConvertColorToGrayScaleFilter.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/ColorToGrayScale.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ConvertColorToGrayScaleFilter::name() const
{
  return FilterTraits<ConvertColorToGrayScaleFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ConvertColorToGrayScaleFilter::className() const
{
  return FilterTraits<ConvertColorToGrayScaleFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ConvertColorToGrayScaleFilter::uuid() const
{
  return FilterTraits<ConvertColorToGrayScaleFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ConvertColorToGrayScaleFilter::humanName() const
{
  return "Color to GrayScale";
}

//------------------------------------------------------------------------------
std::vector<std::string> ConvertColorToGrayScaleFilter::defaultTags() const
{
  return {className(), "Core", "Image"};
}

//------------------------------------------------------------------------------
Parameters ConvertColorToGrayScaleFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});

  // Create the parameter descriptors that are needed for this filter
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_ConversionAlgorithm_Key, "Conversion Algorithm", "Which method to use when flattening the RGB array", 0,
                                                                    ChoicesParameter::ChoicesType{"Luminosity", "Average", "Lightness", "SingleChannel"}));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_ColorWeights_Key, "Color Weighting", "The weightings for each R|G|B component when using the luminosity conversion algorithm",
                                                             std::vector<float32>{0.2125F, 0.7154F, 0.0721F}, std::vector<std::string>{"Red", "Green", "Blue"},
                                                             VectorFloat32ParameterType::BoundsType::NonNegative()));
  params.insert(std::make_unique<Int32ParameterType>(k_ColorChannel_Key, "Color Channel", "The specific R|G|B channel to use as the GrayScale values", 0));
  params.linkParameters(k_ConversionAlgorithm_Key, k_ColorWeights_Key, std::make_any<ChoicesParameter::ValueType>(0));
  params.linkParameters(k_ConversionAlgorithm_Key, k_ColorChannel_Key, std::make_any<ChoicesParameter::ValueType>(3));

  params.insert(std::make_unique<MultiArraySelectionParameter>(k_InputDataArrayPath_Key, "Input Data Arrays", "Select all DataArrays that need to be converted to GrayScale",
                                                               MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray},
                                                               MultiArraySelectionParameter::AllowedDataTypesType{DataType::uint8}, MultiArraySelectionParameter::AllowedComponentShapesType{{3}}));
  params.insertSeparator(Parameters::Separator{"Output Parameters"});
  params.insert(std::make_unique<StringParameter>(k_OutputArrayPrefix_Key, "Output Data Array Prefix",
                                                  "This prefix will be added to each array name that is selected for conversion to form the new array name", "Grayscale_"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ConvertColorToGrayScaleFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ConvertColorToGrayScaleFilter::clone() const
{
  return std::make_unique<ConvertColorToGrayScaleFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ConvertColorToGrayScaleFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                      const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  ConvertColorToGrayScaleInputValues inputValues;
  inputValues.conversion_algorithm = filterArgs.value<ChoicesParameter::ValueType>(k_ConversionAlgorithm_Key);
  inputValues.color_weights = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_ColorWeights_Key);
  inputValues.color_channel = filterArgs.value<int32>(k_ColorChannel_Key);
  inputValues.input_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_InputDataArrayPath_Key);
  inputValues.output_array_prefix = filterArgs.value<StringParameter::ValueType>(k_OutputArrayPrefix_Key);
  if(inputValues.conversion_algorithm == static_cast<ChoicesParameter::ValueType>(ConvertColorToGrayScale::ConversionType::Luminosity))
  {
    auto weightsResult = PreflightLuminosityWeights(inputValues.color_weights);
    if(weightsResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(weightsResult))};
    }
    auto result = PreflightColorToGrayScale(dataStructure, inputValues);
    result.output_values = std::move(weightsResult.value());
    return result;
  }
  return PreflightColorToGrayScale(dataStructure, inputValues);
}

//------------------------------------------------------------------------------
Result<> ConvertColorToGrayScaleFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                    const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ConvertColorToGrayScaleInputValues inputValues;

  inputValues.conversion_algorithm = filterArgs.value<ChoicesParameter::ValueType>(k_ConversionAlgorithm_Key);
  inputValues.color_weights = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_ColorWeights_Key);
  inputValues.color_channel = filterArgs.value<int32>(k_ColorChannel_Key);
  inputValues.input_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_InputDataArrayPath_Key);
  inputValues.output_array_prefix = filterArgs.value<StringParameter::ValueType>(k_OutputArrayPrefix_Key);

  for(const auto& inputDataArrayPath : inputValues.input_data_array_paths)
  {
    DataPath outputDataArrayPath;
    std::vector<std::string> inputPathVector = inputDataArrayPath.getPathVector();
    std::string inputArrayName = inputDataArrayPath.getTargetName();
    std::string outputArrayName = fmt::format("{}{}", inputValues.output_array_prefix, inputArrayName);
    inputPathVector.back() = outputArrayName;
    outputDataArrayPath = DataPath(inputPathVector);
    inputValues.output_data_array_paths.push_back(outputDataArrayPath);
  }

  return ConvertColorToGrayScaleArrays(dataStructure, inputValues, messageHandler, shouldCancel);
}
} // namespace nx::core

namespace
{
namespace simpl
{
constexpr StringLiteralType k_ConversionAlgorithmKey = "ConversionAlgorithm";
constexpr StringLiteralType k_ColorWeightsKey = "ColorWeights";
constexpr StringLiteralType k_ColorChannelKey = "ColorChannel";
constexpr StringLiteralType k_InputDataArrayVectorKey = "InputDataArrayVector";
constexpr StringLiteralType k_OutputArrayPrefixKey = "OutputArrayPrefix";
} // namespace simpl
} // namespace

Result<Arguments> ConvertColorToGrayScaleFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ConvertColorToGrayScaleFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedChoicesFilterParameterConverter>(args, json, simpl::k_ConversionAlgorithmKey, k_ConversionAlgorithm_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_ColorWeightsKey, k_ColorWeights_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_ColorChannelKey, k_ColorChannel_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::MultiDataArraySelectionFilterParameterConverter>(args, json, simpl::k_InputDataArrayVectorKey, k_InputDataArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_OutputArrayPrefixKey, k_OutputArrayPrefix_Key));

  // Create new attribute matrix and output attribute matrix name parameters are not applicable to NX

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
