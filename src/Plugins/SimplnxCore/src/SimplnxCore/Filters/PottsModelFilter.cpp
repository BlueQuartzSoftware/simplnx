#include "PottsModelFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/PottsModel.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <algorithm>
#include <chrono>
#include <random>

using namespace nx::core;

namespace
{
constexpr int32 k_InvalidIterationsError = -72000;
constexpr int32 k_InvalidTemperatureError = -72001;
constexpr int32 k_InvalidFeatureIdsLocationError = -72002;
constexpr int32 k_InvalidMaskLocationError = -72003;
constexpr int32 k_MaskTupleCountMismatchError = -72004;
constexpr int32 k_InvalidDimensionalityError = -72006;
constexpr int32 k_InvalidIgnoredArrayLocationError = -72007;
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string PottsModelFilter::name() const
{
  return FilterTraits<PottsModelFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string PottsModelFilter::className() const
{
  return FilterTraits<PottsModelFilter>::className;
}

//------------------------------------------------------------------------------
Uuid PottsModelFilter::uuid() const
{
  return FilterTraits<PottsModelFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string PottsModelFilter::humanName() const
{
  return "Potts Model";
}

//------------------------------------------------------------------------------
std::vector<std::string> PottsModelFilter::defaultTags() const
{
  return {className(), "Coarsening", "Monte Carlo", "Grain Growth", "Synthetic"};
}

//------------------------------------------------------------------------------
Parameters PottsModelFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Int32ParameterType>(k_Iterations_Key, "Iterations", "Number of Monte Carlo iterations. The value must be greater than zero.", 100));
  params.insert(std::make_unique<Float64ParameterType>(k_Temperature_Key, "Temperature", "Simulation temperature in kelvin. The value must be greater than zero.", 273.0));
  params.insert(std::make_unique<BoolParameter>(k_PeriodicBoundaries_Key, "Periodic Boundaries", "Whether the image boundaries wrap to the opposite side.", false));

  params.insertSeparator(Parameters::Separator{"Random Number Seed Parameters"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(
      k_UseSeed_Key, "Use Seed for Random Generation",
      "When true, the supplied seed initializes the random generator. A fixed seed makes the run reproducible on the same platform but does not bit-match legacy DREAM3D output.", false));
  params.insert(std::make_unique<NumberParameter<uint64>>(k_SeedValue_Key, "Seed Value", "Seed that initializes the random generator.", std::mt19937::default_seed));
  params.insert(
      std::make_unique<DataObjectNameParameter>(k_SeedArrayName_Key, "Stored Seed Value Array Name", "Name of the array that stores the seed used by this execution.", "PottsModel SeedValue"));

  params.insertSeparator(Parameters::Separator{"Optional Data Mask"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask", "Whether to restrict site selection and neighborhoods to mask-true cells.", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask", "Boolean or uint8 mask that selects participating cells.", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_IgnoredDataArrayPaths_Key, "Attribute Arrays to Ignore", "Cell arrays that keep their current tuple values when a cell changes spin.",
                                                               MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray},
                                                               GetAllDataTypes()));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeatureIdsArrayPath_Key, "Feature IDs", "Int32 cell array that contains the spin IDs. The filter modifies this array in place.", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.linkParameters(k_UseSeed_Key, k_SeedValue_Key, true);
  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType PottsModelFilter::parametersVersion() const
{
  return 2;

  // Version 1 -> 2
  // Added k_IgnoredDataArrayPaths_Key. Pipelines that omit the key use the empty-list default.
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType PottsModelFilter::clone() const
{
  return std::make_unique<PottsModelFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult PottsModelFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                         const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  const auto iterations = filterArgs.value<int32>(k_Iterations_Key);
  const auto temperature = filterArgs.value<float64>(k_Temperature_Key);
  const auto useMask = filterArgs.value<bool>(k_UseMask_Key);
  const auto maskArrayPath = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  const auto ignoredDataArrayPaths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_IgnoredDataArrayPaths_Key);
  const auto featureIdsArrayPath = filterArgs.value<DataPath>(k_FeatureIdsArrayPath_Key);
  const auto seedArrayName = filterArgs.value<std::string>(k_SeedArrayName_Key);

  if(iterations <= 0)
  {
    return MakePreflightErrorResult(k_InvalidIterationsError, fmt::format("The 'Iterations' parameter must be greater than zero. The current value is {}.", iterations));
  }
  if(temperature <= 0.0)
  {
    return MakePreflightErrorResult(k_InvalidTemperatureError, fmt::format("The 'Temperature' parameter must be greater than zero kelvin. The current value is {}.", temperature));
  }

  const DataPath cellAttributeMatrixPath = featureIdsArrayPath.getParent();
  const DataPath imageGeometryPath = cellAttributeMatrixPath.getParent();
  const auto* imageGeometryPtr = dataStructure.getDataAs<ImageGeom>(imageGeometryPath);
  if(imageGeometryPtr == nullptr || imageGeometryPtr->getCellDataPath() != cellAttributeMatrixPath)
  {
    return MakePreflightErrorResult(k_InvalidFeatureIdsLocationError,
                                    fmt::format("The 'Feature IDs' array at path '{}' must be in the cell attribute matrix of an image geometry.", featureIdsArrayPath.toString()));
  }

  const auto imageDimensions = imageGeometryPtr->getDimensions().toArray();
  const usize singletonDimensionCount = std::count(imageDimensions.cbegin(), imageDimensions.cend(), 1);
  if(singletonDimensionCount > 1)
  {
    return MakePreflightErrorResult(k_InvalidDimensionalityError,
                                    fmt::format("The image geometry for the 'Feature IDs' array at path '{}' must be two-dimensional or three-dimensional. Its dimensions are [{}, {}, {}].",
                                                featureIdsArrayPath.toString(), imageDimensions[0], imageDimensions[1], imageDimensions[2]));
  }

  const auto& featureIds = dataStructure.getDataRefAs<Int32ArrayType>(featureIdsArrayPath);
  for(const DataPath& ignoredDataArrayPath : ignoredDataArrayPaths)
  {
    if(ignoredDataArrayPath.getParent() != cellAttributeMatrixPath)
    {
      return MakePreflightErrorResult(k_InvalidIgnoredArrayLocationError,
                                      fmt::format("The ignored array at path '{}' must be in the same attribute matrix as the 'Feature IDs' array at path '{}'. Select an array from '{}'.",
                                                  ignoredDataArrayPath.toString(), featureIdsArrayPath.toString(), cellAttributeMatrixPath.toString()));
    }
  }

  if(useMask)
  {
    const DataPath maskAttributeMatrixPath = maskArrayPath.getParent();
    const auto* maskImageGeometryPtr = dataStructure.getDataAs<ImageGeom>(maskAttributeMatrixPath.getParent());
    if(maskImageGeometryPtr == nullptr || maskImageGeometryPtr->getCellDataPath() != maskAttributeMatrixPath)
    {
      return MakePreflightErrorResult(k_InvalidMaskLocationError, fmt::format("The 'Mask' array at path '{}' must be in the cell attribute matrix of an image geometry.", maskArrayPath.toString()));
    }

    const auto& mask = dataStructure.getDataRefAs<IDataArray>(maskArrayPath);
    if(mask.getNumberOfTuples() != featureIds.getNumberOfTuples())
    {
      return MakePreflightErrorResult(k_MaskTupleCountMismatchError,
                                      fmt::format("The 'Mask' array at path '{}' has {} tuples, but the 'Feature IDs' array at path '{}' has {} tuples. The tuple counts must match.",
                                                  maskArrayPath.toString(), mask.getNumberOfTuples(), featureIdsArrayPath.toString(), featureIds.getNumberOfTuples()));
    }
  }

  Result<OutputActions> resultOutputActions;
  resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(DataType::uint64, std::vector<usize>{1}, std::vector<usize>{1}, DataPath({seedArrayName})));
  auto modifiedArrayExclusions = ignoredDataArrayPaths;
  std::erase(modifiedArrayExclusions, featureIdsArrayPath);
  if(useMask)
  {
    modifiedArrayExclusions.push_back(maskArrayPath);
  }
  AppendDataObjectModifications(dataStructure, resultOutputActions.value().modified_actions, cellAttributeMatrixPath, modifiedArrayExclusions);

  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> PottsModelFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                       const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto seed = filterArgs.value<uint64>(k_SeedValue_Key);
  if(!filterArgs.value<bool>(k_UseSeed_Key))
  {
    seed = static_cast<std::mt19937_64::result_type>(std::chrono::steady_clock::now().time_since_epoch().count());
  }

  dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({filterArgs.value<std::string>(k_SeedArrayName_Key)}))[0] = seed;

  PottsModelInputValues inputValues;
  inputValues.iterations = filterArgs.value<int32>(k_Iterations_Key);
  inputValues.temperature = filterArgs.value<float64>(k_Temperature_Key);
  inputValues.periodic_boundaries = filterArgs.value<bool>(k_PeriodicBoundaries_Key);
  inputValues.use_mask = filterArgs.value<bool>(k_UseMask_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  inputValues.ignored_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_IgnoredDataArrayPaths_Key);
  inputValues.feature_ids_array_path = filterArgs.value<DataPath>(k_FeatureIdsArrayPath_Key);
  inputValues.seed_value = seed;

  return PottsModel(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_IterationsKey = "Iterations";
constexpr StringLiteralType k_TemperatureKey = "Temperature";
constexpr StringLiteralType k_PeriodicBoundariesKey = "PeriodicBoundaries";
constexpr StringLiteralType k_UseMaskKey = "UseMask";
constexpr StringLiteralType k_MaskArrayPathKey = "MaskArrayPath";
constexpr StringLiteralType k_FeatureIdsArrayPathKey = "FeatureIdsArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> PottsModelFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = PottsModelFilter().getDefaultArguments();

  // Legacy Potts changed only FeatureIds. NX propagates cell data as documented by PottsModel-D1, so converted pipelines use the empty ignore list.
  args.insertOrAssign(k_IgnoredDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{}));

  std::vector<Result<>> results;
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_IterationsKey, k_Iterations_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DoubleFilterParameterConverterType>(args, json, simpl::k_TemperatureKey, k_Temperature_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_PeriodicBoundariesKey, k_PeriodicBoundaries_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_UseMaskKey, k_UseMask_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_MaskArrayPathKey, k_MaskArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_FeatureIdsArrayPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));
  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
