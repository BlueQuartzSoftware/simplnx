#include "CombineStlFilesFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/CombineStlFiles.hpp"
#include "SimplnxCore/utils/StlUtilities.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry2DAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <filesystem>
#include <limits>
namespace fs = std::filesystem;

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string CombineStlFilesFilter::name() const
{
  return FilterTraits<CombineStlFilesFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string CombineStlFilesFilter::className() const
{
  return FilterTraits<CombineStlFilesFilter>::className;
}

//------------------------------------------------------------------------------
Uuid CombineStlFilesFilter::uuid() const
{
  return FilterTraits<CombineStlFilesFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string CombineStlFilesFilter::humanName() const
{
  return "Combine STL Files";
}

//------------------------------------------------------------------------------
std::vector<std::string> CombineStlFilesFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import"};
}

//------------------------------------------------------------------------------
Parameters CombineStlFilesFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<FileSystemPathParameter>(k_StlFilesPath_Key, "Path to STL Files", "The path to the folder containing all the STL files to be combined", fs::path(""),
                                                          FileSystemPathParameter::ExtensionsType{}, FileSystemPathParameter::PathType::InputDir));

  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_CreatePartNumbers_Key, "Generate Triangle Part Numbers", "When true, each triangle will get an index associated with the index of the STL file", true));

  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_CreateFaceLabels_Key, "Generate Triangle Face Labels", "When true, the 'Face Labels' array will be created.", true));

  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_LabelVertices_Key, "Generate Vertex Part Numbers", "When true, each vertex will get an index associated with the index of the STL file", true));

  params.insertSeparator(Parameters::Separator{"Output Geometry"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_TriangleGeometryPath_Key, "Triangle Geometry", "The path to the triangle geometry to be created from the combined STL files",
                                                             DataPath({"TriangleGeometry"})));
  params.insertSeparator(Parameters::Separator{"Output Face Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_FaceAttributeMatrixName_Key, "Face Attribute Matrix", "The name of the face level attribute matrix to be created with the geometry",
                                                          TriangleGeom::k_FaceAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_FaceNormalsArrayName_Key, "Face Normals", "The name of the data array in which to store the face normals for the created triangle geometry",
                                                          "FaceNormals"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_PartNumbersName_Key, "Created Part Number Array", "The name of the part numbers data array", "Part Number"));
  params.linkParameters(k_CreatePartNumbers_Key, k_PartNumbersName_Key, true);
  params.insert(std::make_unique<DataObjectNameParameter>(k_FaceLabelsName_Key, "Created Face Labels Array", "The name of the 'Face Labels' data array", "Face Labels"));
  params.linkParameters(k_CreateFaceLabels_Key, k_FaceLabelsName_Key, true);

  params.insertSeparator(Parameters::Separator{"Output Vertex Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_VertexAttributeMatrixName_Key, "Vertex Attribute Matrix", "The name of the vertex level attribute matrix to be created with the geometry",
                                                          TriangleGeom::k_VertexAttributeMatrixName));

  params.insert(std::make_unique<DataObjectNameParameter>(k_VertexLabelName_Key, "Created Part Number Labels", "The name of the part numbers data array", "Part Number"));
  params.linkParameters(k_LabelVertices_Key, k_VertexLabelName_Key, true);
  params.insertSeparator(Parameters::Separator{"Output Feature Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellFeatureAttributeMatrixName_Key, "Feature Attribute Matrix", "The name of the created feature attribute matrix", "Cell Feature Data"));
  params.insert(std::make_unique<DataObjectNameParameter>(
      k_ActiveArrayName_Key, "Active",
      "Specifies if the Feature is still in the sample (true if the Feature is in the sample and false if it is not). At the end of the Filter, all Features will be Active", "Active"));
  params.insert(
      std::make_unique<DataObjectNameParameter>(k_FileListName_Key, "File List Array", "The path to a String array that will store the input paths of each file that was read.", "STL File List"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType CombineStlFilesFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType CombineStlFilesFilter::clone() const
{
  return std::make_unique<CombineStlFilesFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult CombineStlFilesFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                              const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pStlFilesPathValue = filterArgs.value<FileSystemPathParameter::ValueType>(k_StlFilesPath_Key);
  auto pTriangleDataContainerNameValue = filterArgs.value<DataPath>(k_TriangleGeometryPath_Key);
  auto pFaceAttributeMatrixNameValue = filterArgs.value<std::string>(k_FaceAttributeMatrixName_Key);
  auto pFaceNormalsArrayNameValue = filterArgs.value<std::string>(k_FaceNormalsArrayName_Key);
  auto pVertexAttributeMatrixNameValue = filterArgs.value<std::string>(k_VertexAttributeMatrixName_Key);

  auto createPartNumbers = filterArgs.value<BoolParameter::ValueType>(k_CreatePartNumbers_Key);
  auto partNumbersName = filterArgs.value<std::string>(k_PartNumbersName_Key);

  auto createFaceLabels = filterArgs.value<BoolParameter::ValueType>(k_CreateFaceLabels_Key);
  auto faceLabelsName = filterArgs.value<std::string>(k_FaceLabelsName_Key);

  auto createVertexLabels = filterArgs.value<BoolParameter::ValueType>(k_LabelVertices_Key);
  auto vertexLabelsName = filterArgs.value<std::string>(k_VertexLabelName_Key);

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  std::vector<fs::path> stlFiles;
  for(const auto& dirEntry : std::filesystem::directory_iterator{pStlFilesPathValue})
  {
    if(fs::is_regular_file(dirEntry.path()) && string_utilities::ToLower(dirEntry.path().extension().string()) == ".stl")
    {
      stlFiles.push_back(dirEntry.path());
    }
  }
  if(stlFiles.empty())
  {
    return MakePreflightErrorResult(-9370, fmt::format("No STL files were found in the selected directory '{}'", pStlFilesPathValue.string()));
  }

  usize totalFaces = 0;
  for(const auto& path : stlFiles)
  {
    const auto header = stl_utilities::SanityCheckFile(path);
    if(header.error != 0)
    {
      return MakePreflightErrorResult(header.error, header.error_message);
    }
    if(header.num_triangles > std::numeric_limits<usize>::max() - totalFaces)
    {
      return MakePreflightErrorResult(stl_constants::k_MeshSizeOverflow, fmt::format("The triangle count exceeds the supported range when adding '{}'. Combine fewer files.", path.string()));
    }
    totalFaces += header.num_triangles;
  }
  const TupleShapeType faceShape({totalFaces});
  const auto vertexShape = totalFaces == 0 ? TupleShapeType({0}) : TupleShapeType::ExecutionDependent();

  {
    auto createTriangleGeometryAction = std::make_unique<CreateTriangleGeometryActionType>(pTriangleDataContainerNameValue, faceShape, vertexShape, pVertexAttributeMatrixNameValue,
                                                                                           pFaceAttributeMatrixNameValue, TriangleGeom::k_SharedVertexListName, TriangleGeom::k_SharedFacesListName);
    resultOutputActions.value().appendAction(std::move(createTriangleGeometryAction));
  }

  DataPath faceAttributeMatrixDataPath = pTriangleDataContainerNameValue.createChildPath(pFaceAttributeMatrixNameValue);
  // Create the Triangle Normals path
  {
    auto facePath = faceAttributeMatrixDataPath.createChildPath(pFaceNormalsArrayNameValue);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::float64, faceShape, std::vector<usize>{3}, facePath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  // If the user wants to label the faces
  if(createPartNumbers)
  {
    auto facePath = faceAttributeMatrixDataPath.createChildPath(partNumbersName);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::int32, faceShape, std::vector<usize>{1}, facePath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  // If the user wants to label the faces
  if(createFaceLabels)
  {
    auto facePath = faceAttributeMatrixDataPath.createChildPath(faceLabelsName);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::int32, faceShape, std::vector<usize>{2}, facePath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  // If the user wants to label the vertices
  if(createVertexLabels)
  {
    auto vertexPath = pTriangleDataContainerNameValue.createChildPath(pVertexAttributeMatrixNameValue).createChildPath(vertexLabelsName);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::int32, vertexShape, std::vector<usize>{1}, vertexPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  {
    auto pCellFeatureAttributeMatrixName = filterArgs.value<std::string>(k_CellFeatureAttributeMatrixName_Key);
    auto pActiveArrayName = filterArgs.value<std::string>(k_ActiveArrayName_Key);
    auto fileListArrayName = filterArgs.value<std::string>(k_FileListName_Key);

    auto pCellFeatureAttributeMatrixPath = pTriangleDataContainerNameValue.createChildPath(pCellFeatureAttributeMatrixName);
    auto activeArrayPath = pCellFeatureAttributeMatrixPath.createChildPath(pActiveArrayName);
    auto fileListPath = pCellFeatureAttributeMatrixPath.createChildPath(fileListArrayName);

    // Create output feature data structure items
    auto createFeatureGroupAction = std::make_unique<CreateAttributeMatrixAction>(pCellFeatureAttributeMatrixPath, TupleShapeType({stlFiles.size() + 1}));
    auto createActiveAction = std::make_unique<CreateArrayAction>(DataType::uint8, TupleShapeType({stlFiles.size() + 1}), std::vector<usize>{1}, activeArrayPath);
    auto createFileListAction = std::make_unique<CreateStringArrayAction>(TupleShapeType({stlFiles.size() + 1}), fileListPath);

    resultOutputActions.value().appendAction(std::move(createFeatureGroupAction));
    resultOutputActions.value().appendAction(std::move(createActiveAction));
    resultOutputActions.value().appendAction(std::move(createFileListAction));
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> CombineStlFilesFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                            const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto pVertexAttributeMatrixNameValue = filterArgs.value<std::string>(k_VertexAttributeMatrixName_Key);

  CombineStlFilesInputValues inputValues;

  inputValues.stl_files_path = filterArgs.value<FileSystemPathParameter::ValueType>(k_StlFilesPath_Key);
  inputValues.triangle_data_container_name = filterArgs.value<DataPath>(k_TriangleGeometryPath_Key);
  inputValues.face_attribute_matrix_name = inputValues.triangle_data_container_name.createChildPath(filterArgs.value<std::string>(k_FaceAttributeMatrixName_Key));
  inputValues.face_normals_array_name = inputValues.face_attribute_matrix_name.createChildPath(filterArgs.value<std::string>(k_FaceNormalsArrayName_Key));

  inputValues.create_part_numbers = filterArgs.value<BoolParameter::ValueType>(k_CreatePartNumbers_Key);
  inputValues.part_number_index_array_path = inputValues.face_attribute_matrix_name.createChildPath(filterArgs.value<std::string>(k_PartNumbersName_Key));

  inputValues.create_face_labels = filterArgs.value<BoolParameter::ValueType>(k_CreateFaceLabels_Key);
  inputValues.face_label_index_array_path = inputValues.face_attribute_matrix_name.createChildPath(filterArgs.value<std::string>(k_FaceLabelsName_Key));

  inputValues.label_vertices = filterArgs.value<BoolParameter::ValueType>(k_LabelVertices_Key);
  inputValues.vertex_file_index_array_path =
      inputValues.triangle_data_container_name.createChildPath(pVertexAttributeMatrixNameValue).createChildPath(filterArgs.value<std::string>(k_VertexLabelName_Key));

  inputValues.cell_feature_attribute_matrix_name = filterArgs.value<std::string>(k_CellFeatureAttributeMatrixName_Key);
  inputValues.active_array_name = filterArgs.value<std::string>(k_ActiveArrayName_Key);
  inputValues.file_list_array_name = filterArgs.value<std::string>(k_FileListName_Key);

  return CombineStlFiles(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_StlFilesPathKey = "StlFilesPath";
constexpr StringLiteralType k_TriangleDataContainerNameKey = "TriangleDataContainerName";
constexpr StringLiteralType k_FaceAttributeMatrixNameKey = "FaceAttributeMatrixName";
constexpr StringLiteralType k_FaceNormalsArrayNameKey = "FaceNormalsArrayName";
} // namespace simpl
} // namespace

Result<Arguments> CombineStlFilesFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = CombineStlFilesFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::InputFileFilterParameterConverter>(args, json, simpl::k_StlFilesPathKey, k_StlFilesPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringToDataPathFilterParameterConverter>(args, json, simpl::k_TriangleDataContainerNameKey, k_TriangleGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_FaceAttributeMatrixNameKey, k_FaceAttributeMatrixName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_FaceNormalsArrayNameKey, k_FaceNormalsArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
