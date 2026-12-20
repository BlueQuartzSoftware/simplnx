#include "NearestPointFuseRegularGridsFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/NearestPointFuseRegularGrids.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/INeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <array>
#include <tuple>

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string NearestPointFuseRegularGridsFilter::name() const
{
  return FilterTraits<NearestPointFuseRegularGridsFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string NearestPointFuseRegularGridsFilter::className() const
{
  return FilterTraits<NearestPointFuseRegularGridsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid NearestPointFuseRegularGridsFilter::uuid() const
{
  return FilterTraits<NearestPointFuseRegularGridsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string NearestPointFuseRegularGridsFilter::humanName() const
{
  return "Fuse Regular Grids (Nearest Point)";
}

//------------------------------------------------------------------------------
std::vector<std::string> NearestPointFuseRegularGridsFilter::defaultTags() const
{
  return {className(), "Sampling", "Spacing"};
}

//------------------------------------------------------------------------------
Parameters NearestPointFuseRegularGridsFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseFill_Key, "Use Custom Fill Value", "If false all copied arrays will be filled with 0 by default", false));
  params.insert(std::make_unique<NumberParameter<float64>>(k_FillValue_Key, "Fill Value", "This is the value that will appear in the arrays outside the overlap", 0.0));

  params.insertSeparator(Parameters::Separator{"Input Sampling Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SamplingGeometryPath_Key, "Sampling Image Geometry",
                                                             "This is the geometry that will be copied into the reference geometry at the overlap", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(
      std::make_unique<AttributeMatrixSelectionParameter>(k_SamplingCellAttributeMatrixPath_Key, "Sampling Cell Attribute Matrix", "The attribute matrix for the sampling geometry", DataPath{}));

  params.insertSeparator(Parameters::Separator{"Input Reference Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_ReferenceGeometryPath_Key, "Reference Image Geometry", "This is the geometry that will store the values from the overlap", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(
      std::make_unique<AttributeMatrixSelectionParameter>(k_ReferenceCellAttributeMatrixPath_Key, "Reference Cell Attribute Matrix", "The attribute matrix for the reference geometry", DataPath{}));

  params.linkParameters(k_UseFill_Key, k_FillValue_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType NearestPointFuseRegularGridsFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType NearestPointFuseRegularGridsFilter::clone() const
{
  return std::make_unique<NearestPointFuseRegularGridsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult NearestPointFuseRegularGridsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                           const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pSamplingGeometryPathValue = filterArgs.value<DataPath>(k_SamplingGeometryPath_Key);
  auto pReferenceGeometryPathValue = filterArgs.value<DataPath>(k_ReferenceGeometryPath_Key);
  auto pSamplingCellAttributeMatrixPathValue = filterArgs.value<DataPath>(k_SamplingCellAttributeMatrixPath_Key);
  auto pReferenceCellAttributeMatrixPathValue = filterArgs.value<DataPath>(k_ReferenceCellAttributeMatrixPath_Key);

  const std::array<std::tuple<std::string_view, DataPath, DataPath>, 2> matrixGeometryPaths = {
      std::make_tuple("Sampling Cell Attribute Matrix", pSamplingCellAttributeMatrixPathValue, pSamplingGeometryPathValue),
      std::make_tuple("Reference Cell Attribute Matrix", pReferenceCellAttributeMatrixPathValue, pReferenceGeometryPathValue)};
  for(const auto& [parameterName, matrixPath, geometryPath] : matrixGeometryPaths)
  {
    const auto tupleCount = dataStructure.getDataRefAs<AttributeMatrix>(matrixPath).getNumberOfTuples();
    const usize cellCount = dataStructure.getDataRefAs<ImageGeom>(geometryPath).getNumberOfCells();
    if(tupleCount.has_value() && tupleCount->value != cellCount)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  -5565, fmt::format("**{}** Attribute Matrix '{}' has {} tuples, but the selected geometry '{}' has {} cells. Select an Attribute Matrix with one tuple per cell.", parameterName,
                                     matrixPath.toString(), tupleCount->value, geometryPath.toString(), cellCount))};
    }
  }

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto* sampleAmPtr = dataStructure.getDataAs<AttributeMatrix>(pSamplingCellAttributeMatrixPathValue);
  const auto* refAmPtr = dataStructure.getDataAs<AttributeMatrix>(pReferenceCellAttributeMatrixPathValue);

  // The reference grid needs matching arrays for sampling-grid values.
  {
    auto sampleVoxelArrays = sampleAmPtr->findAllChildrenOfType<IArray>();
    for(const auto& array : sampleVoxelArrays)
    {
      // Neighbor lists may implement IDataArray, but this filter intentionally does not create or
      // copy them. Only ordinary numeric/Boolean DataArray instances have regular-grid semantics.
      if(array->getArrayType() != IArray::ArrayType::DataArray)
      {
        continue;
      }
      const auto& dataArray = dynamic_cast<const IDataArray&>(*array);
      DataPath createdArrayPath = pReferenceCellAttributeMatrixPathValue.createChildPath(array->getName());
      auto createArrayAction = std::make_unique<CreateArrayAction>(dataArray.getDataType(), refAmPtr->getShape(), dataArray.getComponentShape(), createdArrayPath);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
  }

  {
    auto sampleVoxelArrays = sampleAmPtr->findAllChildrenOfType<StringArray>();
    for(const auto& array : sampleVoxelArrays)
    {
      DataPath createdArrayPath = pReferenceCellAttributeMatrixPathValue.createChildPath(array->getName());
      auto createArrayAction = std::make_unique<CreateStringArrayAction>(refAmPtr->getShape(), createdArrayPath);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
  }

  // !!!! Not implemented for v1 !!!!
  //  {
  //    auto sampleVoxelArrays = sampleAM->findAllChildrenOfType<INeighborList>();
  //    for(const auto& array : sampleVoxelArrays)
  //    {
  //      DataPath createdArrayPath = pReferenceCellAttributeMatrixPathValue.createChildPath(array->getName());
  //      auto createArrayAction = std::make_unique<CreateNeighborListAction>(array->getDataType(), array->getNumberOfTuples(), createdArrayPath);
  //      resultOutputActions.value().appendAction(std::move(createArrayAction));
  //    }
  //  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> NearestPointFuseRegularGridsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                         const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  NearestPointFuseRegularGridsInputValues inputValues;

  inputValues.sampling_geometry_path = filterArgs.value<DataPath>(k_SamplingGeometryPath_Key);
  inputValues.reference_geometry_path = filterArgs.value<DataPath>(k_ReferenceGeometryPath_Key);
  inputValues.sampling_cell_attribute_matrix_path = filterArgs.value<DataPath>(k_SamplingCellAttributeMatrixPath_Key);
  inputValues.reference_cell_attribute_matrix_path = filterArgs.value<DataPath>(k_ReferenceCellAttributeMatrixPath_Key);
  filterArgs.value<bool>(k_UseFill_Key) ? inputValues.fill_value = filterArgs.value<float64>(k_FillValue_Key) : inputValues.fill_value = 0.0;

  return NearestPointFuseRegularGrids(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_ReferenceCellAttributeMatrixPathKey = "ReferenceCellAttributeMatrixPath";
constexpr StringLiteralType k_SamplingCellAttributeMatrixPathKey = "SamplingCellAttributeMatrixPath";
} // namespace simpl
} // namespace

Result<Arguments> NearestPointFuseRegularGridsFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = NearestPointFuseRegularGridsFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_ReferenceCellAttributeMatrixPathKey, k_ReferenceGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_ReferenceCellAttributeMatrixPathKey,
                                                                                                                           k_ReferenceCellAttributeMatrixPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_SamplingCellAttributeMatrixPathKey, k_SamplingGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_SamplingCellAttributeMatrixPathKey,
                                                                                                                           k_SamplingCellAttributeMatrixPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
