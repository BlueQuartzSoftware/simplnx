#include "WriteStlFileFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/WriteStlFile.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <array>
#include <filesystem>
#include <limits>
#include <vector>

namespace fs = std::filesystem;

using namespace nx::core;

namespace
{
constexpr int32 k_FaceCountMismatch = -27888;
constexpr int32 k_GroupingCountMismatch = -27889;
constexpr int32 k_SingleFileOverflow = -27871;
constexpr int32 k_GroupedFileOverflow = -27875;

// Only the selected grouping determines which arrays the writer indexes by face.
std::vector<DataPath> GetGroupingPaths(const Arguments& args, GroupingType grouping)
{
  switch(grouping)
  {
  case GroupingType::Features:
    return {args.value<DataPath>(WriteStlFileFilter::k_FeatureIdsPath_Key)};
  case GroupingType::FeaturesAndPhases:
    return {args.value<DataPath>(WriteStlFileFilter::k_FeatureIdsPath_Key), args.value<DataPath>(WriteStlFileFilter::k_FeaturePhasesPath_Key)};
  case GroupingType::PartNumber:
    return {args.value<DataPath>(WriteStlFileFilter::k_PartNumberPath_Key)};
  case GroupingType::SingleFile:
    return {};
  }
  return {};
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string WriteStlFileFilter::name() const
{
  return FilterTraits<WriteStlFileFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string WriteStlFileFilter::className() const
{
  return FilterTraits<WriteStlFileFilter>::className;
}

//------------------------------------------------------------------------------
Uuid WriteStlFileFilter::uuid() const
{
  return FilterTraits<WriteStlFileFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string WriteStlFileFilter::humanName() const
{
  return "Write STL Files from Triangle Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> WriteStlFileFilter::defaultTags() const
{
  return {className(), "IO", "Output", "Write", "Export", "Triangles", "SurfaceMesh"};
}

//------------------------------------------------------------------------------
Parameters WriteStlFileFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(
      std::make_unique<ChoicesParameter>(k_GroupingType_Key, "File Grouping Type", "How to partition the stl files", to_underlying(GroupingType::Features),
                                         ChoicesParameter::ChoicesType{"Features", "Phases and Features", "Single File", "Part Index"})); // sequence dependent DO NOT REORDER
  params.insert(std::make_unique<FileSystemPathParameter>(k_OutputStlDirectory_Key, "Output STL Directory", "Directory to dump the STL file(s) to", fs::path(),
                                                          FileSystemPathParameter::ExtensionsType{}, FileSystemPathParameter::PathType::OutputDir, true));
  params.insert(std::make_unique<StringParameter>(k_OutputStlPrefix_Key, "Output STL File Prefix",
                                                  "The prefix name of created files (other values will be appended later - including the .stl extension)", "Triangle"));

  params.insert(std::make_unique<FileSystemPathParameter>(k_OutputStlFile_Key, "Output STL File", "STL File to dump the Triangle Geometry to", fs::path(),
                                                          FileSystemPathParameter::ExtensionsType{".stl"}, FileSystemPathParameter::PathType::OutputFile, false));

  params.insertSeparator(Parameters::Separator{"Input Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_TriangleGeomPath_Key, "Selected Triangle Geometry", "The geometry to print", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Triangle}));

  params.insertSeparator(Parameters::Separator{"Input Face Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeatureIdsPath_Key, "Face labels", "The triangle feature ids array to order/index files by", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::int32}, ArraySelectionParameter::AllowedComponentShapesType{{2}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeaturePhasesPath_Key, "Face Phases", "The face phases array (the phase on each side of each triangle) to further order/index files by",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{2}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_PartNumberPath_Key, "Part Numbers", "The Part Numbers to order/index files by", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::int32}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  // link params -- GroupingType enum is stored in the algorithm header [WriteStlFile.hpp]
  //------------ Group by Features -------------
  params.linkParameters(k_GroupingType_Key, k_OutputStlDirectory_Key, to_underlying(GroupingType::Features));
  params.linkParameters(k_GroupingType_Key, k_OutputStlPrefix_Key, to_underlying(GroupingType::Features));
  params.linkParameters(k_GroupingType_Key, k_FeatureIdsPath_Key, to_underlying(GroupingType::Features));

  //------- Group by Features and Phases -------
  params.linkParameters(k_GroupingType_Key, k_OutputStlDirectory_Key, to_underlying(GroupingType::FeaturesAndPhases));
  params.linkParameters(k_GroupingType_Key, k_OutputStlPrefix_Key, to_underlying(GroupingType::FeaturesAndPhases));
  params.linkParameters(k_GroupingType_Key, k_FeatureIdsPath_Key, to_underlying(GroupingType::FeaturesAndPhases));
  params.linkParameters(k_GroupingType_Key, k_FeaturePhasesPath_Key, to_underlying(GroupingType::FeaturesAndPhases));

  //--------------- Single File ----------------
  params.linkParameters(k_GroupingType_Key, k_OutputStlFile_Key, to_underlying(GroupingType::SingleFile));

  //--------------- Part Number ----------------
  params.linkParameters(k_GroupingType_Key, k_OutputStlDirectory_Key, to_underlying(GroupingType::PartNumber));
  params.linkParameters(k_GroupingType_Key, k_OutputStlPrefix_Key, to_underlying(GroupingType::PartNumber));
  params.linkParameters(k_GroupingType_Key, k_PartNumberPath_Key, to_underlying(GroupingType::PartNumber));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType WriteStlFileFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType WriteStlFileFilter::clone() const
{
  return std::make_unique<WriteStlFileFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult WriteStlFileFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                           const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  const auto grouping = static_cast<GroupingType>(filterArgs.value<ChoicesParameter::ValueType>(k_GroupingType_Key));
  const auto geometryPath = filterArgs.value<DataPath>(k_TriangleGeomPath_Key);
  const auto& geometry = dataStructure.getDataRefAs<TriangleGeom>(geometryPath);
  const auto& faces = geometry.getFacesRef();
  const auto paths = GetGroupingPaths(filterArgs, grouping);
  for(const auto& path : paths)
  {
    auto result = ValidateMeshTupleCount(dataStructure, geometryPath, faces, geometry.getFaceAttributeMatrix(), path, k_FaceCountMismatch);
    if(result.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(result))};
    }
  }

  // A pending face list without a known matrix count still permits comparing the two arrays.
  if(grouping == GroupingType::FeaturesAndPhases)
  {
    const auto labelCount = dataStructure.getDataRefAs<Int32ArrayType>(paths.front()).getNumberOfTuples();
    const auto phaseCount = dataStructure.getDataRefAs<Int32ArrayType>(paths.back()).getNumberOfTuples();
    if(CompareTupleCounts(std::array{labelCount, phaseCount}) == ShapeComparison::Different)
    {
      return MakePreflightErrorResult(k_GroupingCountMismatch, fmt::format("Face Labels '{}' has {} tuples and Face Phases '{}' has {}. Select one tuple per triangle in both arrays.",
                                                                           paths.front().toString(), FormatTupleCount(labelCount), paths.back().toString(), FormatTupleCount(phaseCount)));
    }
  }

  Result<OutputActions> actions;
  constexpr usize k_FileLimit = std::numeric_limits<int32>::max();
  if(const auto count = faces.getNumberOfTuples(); count.has_value() && count->value > k_FileLimit)
  {
    const bool singleFile = grouping == GroupingType::SingleFile;
    actions.warnings().push_back({.code = singleFile ? k_SingleFileOverflow : k_GroupedFileOverflow,
                                  .message = fmt::format("Triangle Geometry '{}' has {} triangles. This writer limits each file to {} triangles. {}", geometryPath.toString(), count->value,
                                                         k_FileLimit, singleFile ? "The writer will create overflow files." : "The writer may create overflow files for large groups.")});
  }
  return {.output_actions = std::move(actions)};
}

//------------------------------------------------------------------------------
Result<> WriteStlFileFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                         const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  WriteStlFileInputValues inputValues;

  inputValues.grouping_type = filterArgs.value<ChoicesParameter::ValueType>(k_GroupingType_Key);
  inputValues.output_stl_file = filterArgs.value<FileSystemPathParameter::ValueType>(k_OutputStlFile_Key);
  inputValues.output_stl_directory = filterArgs.value<FileSystemPathParameter::ValueType>(k_OutputStlDirectory_Key);
  inputValues.output_stl_prefix = filterArgs.value<StringParameter::ValueType>(k_OutputStlPrefix_Key);
  inputValues.feature_ids_path = filterArgs.value<DataPath>(k_FeatureIdsPath_Key);
  inputValues.feature_phases_path = filterArgs.value<DataPath>(k_FeaturePhasesPath_Key);
  inputValues.triangle_geom_path = filterArgs.value<DataPath>(k_TriangleGeomPath_Key);
  inputValues.part_number_path = filterArgs.value<DataPath>(k_PartNumberPath_Key);

  // Check before the writer creates an output directory or opens any files.
  const auto& geometry = dataStructure.getDataRefAs<TriangleGeom>(inputValues.triangle_geom_path);
  std::vector<DataObject::IdType> requiredIds = {geometry.getVerticesRef().getId(), geometry.getFacesRef().getId()};
  for(const auto& path : GetGroupingPaths(filterArgs, static_cast<GroupingType>(inputValues.grouping_type)))
  {
    requiredIds.push_back(dataStructure.getDataRefAs<Int32ArrayType>(path).getId());
  }
  auto resolved = dataStructure.validateResolvedTupleShapes(requiredIds);
  if(resolved.invalid())
  {
    return resolved;
  }

  return WriteStlFile(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_OutputStlDirectoryKey = "OutputStlDirectory";
constexpr StringLiteralType k_OutputStlPrefixKey = "OutputStlPrefix";
constexpr StringLiteralType k_SurfaceMeshFaceLabelsArrayPathKey = "SurfaceMeshFaceLabelsArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> WriteStlFileFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = WriteStlFileFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::OutputFileFilterParameterConverter>(args, json, simpl::k_OutputStlDirectoryKey, k_OutputStlDirectory_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_OutputStlPrefixKey, k_OutputStlPrefix_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsArrayPathKey, k_TriangleGeomPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsArrayPathKey, k_FeatureIdsPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
