#include "ReadDREAM3DFilter.hpp"

#include "simplnx/Common/StringLiteral.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry3D.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/IO/HDF5/RectGridGeomIO.hpp"
#include "simplnx/Filter/Actions/ImportH5ObjectPathsAction.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/Dream3dImportParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dPreflightCache.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <algorithm>
#include <fmt/core.h>
#include <nlohmann/json.hpp>
#include <set>
#include <unordered_set>
#include <utility>

namespace nx::core
{
namespace
{
constexpr int32 k_NoImportPathError = -1;
constexpr int32 k_UnsupportedPathImportPolicyError = -51;

/**
 * @brief Appends the placements below a newly discovered container or a selected Statistics array.
 */
void AppendSubtree(const DataObject& object, const DataPath& path, std::vector<DataPath>& selected)
{
  selected.push_back(path);
  if(const auto* groupPtr = dynamic_cast<const BaseGroup*>(&object); groupPtr != nullptr)
  {
    for(const auto& [id, child] : *groupPtr)
    {
      AppendSubtree(*child, path.createChildPath(child->getName()), selected);
    }
  }
}

/**
 * @brief Collects coordinate, connectivity and derived topology arrays represented by the geometry.
 * Attribute Matrix references obey their own saved selection.
 */
std::set<DataObject::IdType> GeometryArrayIds(const IGeometry& geometry)
{
  std::set<DataObject::IdType> ids;
  const auto add = [&ids](DataObject::OptionalIdType id) {
    if(id.has_value())
    {
      ids.insert(*id);
    }
  };
  add(geometry.getElementSizesId());
  if(const auto* gridPtr = dynamic_cast<const RectGridGeom*>(&geometry); gridPtr != nullptr)
  {
    add(gridPtr->getXBoundsId());
    add(gridPtr->getYBoundsId());
    add(gridPtr->getZBoundsId());
  }
  if(const auto* nodesPtr = dynamic_cast<const INodeGeometry0D*>(&geometry); nodesPtr != nullptr)
  {
    add(nodesPtr->getVertexListId());
  }
  if(const auto* edgesPtr = dynamic_cast<const INodeGeometry1D*>(&geometry); edgesPtr != nullptr)
  {
    add(edgesPtr->getEdgeListId());
    add(edgesPtr->getElementContainingVertId());
    add(edgesPtr->getElementNeighborsId());
    add(edgesPtr->getElementCentroidsId());
  }
  if(const auto* facesPtr = dynamic_cast<const INodeGeometry2D*>(&geometry); facesPtr != nullptr)
  {
    add(facesPtr->getFaceListId());
    add(facesPtr->getUnsharedEdgesId());
  }
  if(const auto* cellsPtr = dynamic_cast<const INodeGeometry3D*>(&geometry); cellsPtr != nullptr)
  {
    add(cellsPtr->getPolyhedronListId());
    add(cellsPtr->getUnsharedFacesId());
  }
  return ids;
}

std::vector<DataPath> SelectLegacyPaths(const dream3d::NeutralMetadataHandout& metadata, const Dream3dImportParameter::ImportData& selection)
{
  std::unordered_set<std::string> checked;
  checked.reserve(selection.data_paths.size());
  for(const auto& path : selection.data_paths)
  {
    checked.insert(path.toString());
  }
  const std::unordered_set<std::string> excluded(selection.legacy_excluded_containers.begin(), selection.legacy_excluded_containers.end());
  std::set<DataObject::IdType> selectedStatistics;
  for(const auto& [proxyPath, groupId] : metadata.legacy_statistics_ids)
  {
    if(checked.contains(proxyPath.toString()))
    {
      selectedStatistics.insert(groupId);
    }
  }

  std::vector<DataPath> selected;
  // Iterate the file hierarchy so saved objects that are no longer in the file disappear from the selection.
  for(const auto& [id, root] : metadata.data_structure.getDataMap())
  {
    const auto& name = root->getName();
    if(excluded.contains(name))
    {
      continue;
    }
    const DataPath containerPath({name});
    if(!checked.contains(name))
    {
      AppendSubtree(*root, containerPath, selected);
      continue;
    }
    const auto* containerPtr = dynamic_cast<const BaseGroup*>(root.get());
    if(containerPtr == nullptr)
    {
      continue;
    }
    selected.push_back(containerPath);
    const auto* geometryPtr = dynamic_cast<const IGeometry*>(containerPtr);
    const auto topology = geometryPtr != nullptr ? GeometryArrayIds(*geometryPtr) : std::set<DataObject::IdType>{};
    for(const auto& [childId, child] : *containerPtr)
    {
      const auto childPath = containerPath.createChildPath(child->getName());
      if(selectedStatistics.contains(childId))
      {
        AppendSubtree(*child, childPath, selected);
        continue;
      }
      if(topology.contains(childId))
      {
        selected.push_back(childPath);
        continue;
      }
      const auto* matrixPtr = dynamic_cast<const AttributeMatrix*>(child.get());
      if(matrixPtr == nullptr || !checked.contains(childPath.toString()))
      {
        continue;
      }
      selected.push_back(childPath);
      for(const auto& [arrayId, array] : *matrixPtr)
      {
        auto arrayPath = childPath.createChildPath(array->getName());
        if(checked.contains(arrayPath.toString()))
        {
          selected.push_back(std::move(arrayPath));
        }
      }
    }
  }
  return selected;
}
} // namespace

//------------------------------------------------------------------------------
std::string ReadDREAM3DFilter::name() const
{
  return FilterTraits<ReadDREAM3DFilter>::name;
}

//------------------------------------------------------------------------------
std::string ReadDREAM3DFilter::className() const
{
  return FilterTraits<ReadDREAM3DFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ReadDREAM3DFilter::uuid() const
{
  return FilterTraits<ReadDREAM3DFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ReadDREAM3DFilter::humanName() const
{
  return Dream3dImportParameter::k_ReadFilterHumanName.str();
}

//------------------------------------------------------------------------------
std::vector<std::string> ReadDREAM3DFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import"};
}

//------------------------------------------------------------------------------
Parameters ReadDREAM3DFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(
      std::make_unique<Dream3dImportParameter>(k_ImportFileData, "Import File Path", "The HDF5 file path the DataStructure should be imported from.", Dream3dImportParameter::ImportData({})));
  params.insert(std::make_unique<BoolParameter>(k_UseDefaultGeometryValues_Key, Dream3dImportParameter::k_UseDefaultGeometryValuesLabel,
                                                "Use 0 for invalid stored origin components and 1 for invalid stored spacing components in the loaded image geometry. "
                                                "The file is not changed. Invalid rectilinear grid bounds still produce an error.",
                                                false));
  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ReadDREAM3DFilter::parametersVersion() const
{
  // Version 2: Added Use Default Origin/Spacing for Invalid Values.
  return 2;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ReadDREAM3DFilter::clone() const
{
  return std::make_unique<ReadDREAM3DFilter>();
}

IFilter::PreflightResult ReadDREAM3DFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                          const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto importData = filterArgs.value<Dream3dImportParameter::ImportData>(k_ImportFileData);
  if(importData.file_path.empty())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(k_NoImportPathError, "Import file path not provided.")};
  }

  const bool useDefaultGeometryValues = filterArgs.value<bool>(k_UseDefaultGeometryValues_Key);

  // Neutral metadata avoids source-policy decisions before the destination action can plan selected arrays.
  auto dataStructureResult = dream3d::Dream3dPreflightCache::Instance().fetchSelectableMetadata(importData.file_path);

  Result<OutputActions> result;

  if(dataStructureResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(dataStructureResult)), {})};
  }
  result.warnings() = std::move(dataStructureResult.warnings());
  const auto& importedDataStructure = dataStructureResult.value().data_structure;

  std::vector<DataPath> selectedPaths;
  if(importData.import_policy == Dream3dImportParameter::PathImportPolicy::LegacySelection)
  {
    selectedPaths = SelectLegacyPaths(dataStructureResult.value(), importData);
  }
  else if(importData.import_policy == Dream3dImportParameter::PathImportPolicy::IncludeList)
  {
    for(const auto& dataPath : importData.data_paths)
    {
      if(!importedDataStructure.containsData(dataPath))
      {
        result.warnings().push_back(
            Warning{.code = -12, .message = fmt::format("The Include List path '{}' does not exist in the input file '{}'.", dataPath.toString(), importData.file_path.string())});
      }
    }
    auto allDataPaths = importedDataStructure.getAllDataPaths();
    selectedPaths = dream3d::ExpandSelectedPathsToDescendants(importData.data_paths, allDataPaths);
    selectedPaths = dream3d::ExpandSelectedPathsToAncestors(selectedPaths);

    if(selectedPaths.empty())
    {
      result.warnings().push_back(
          Warning{.code = -10, .message = "The import policy is set to 'Include List' and the file paths list is empty.  This will result in no data being imported.  Is this what you meant to do?"});
    }
  }
  else if(importData.import_policy == Dream3dImportParameter::PathImportPolicy::ExcludeList || importData.import_policy == Dream3dImportParameter::PathImportPolicy::All)
  {
    auto allDataPaths = importedDataStructure.getAllDataPaths();
    if(importData.import_policy == Dream3dImportParameter::PathImportPolicy::ExcludeList)
    {
      if(importData.data_paths.empty())
      {
        result.warnings().push_back(
            Warning{.code = -11,
                    .message = "The import policy is set to 'Exclude List' and the file paths list is empty.  This will result in all data being imported.  You can accomplish the same "
                               "result by setting the import policy to 'All'."});
        selectedPaths = std::move(allDataPaths);
      }
      else
      {
        auto expandedDataPaths = dream3d::ExpandSelectedPathsToDescendants(importData.data_paths, allDataPaths);

        // Erase the expandedDataPaths from allPaths to create finalDataPaths
        std::vector<nx::core::DataPath> finalDataPaths = allDataPaths;
        for(const auto& dataPath : expandedDataPaths)
        {
          auto iter = std::ranges::find(finalDataPaths, dataPath);
          if(iter != finalDataPaths.end())
          {
            finalDataPaths.erase(iter);
          }
        }

        selectedPaths = std::move(finalDataPaths);
      }
    }
    else
    {
      selectedPaths = std::move(allDataPaths);
    }
  }
  else
  {
    auto failure = MakeErrorResult<OutputActions>(k_UnsupportedPathImportPolicyError, "The chosen PathImportPolicy is not supported by this filter.  Please contact the developers.");
    failure.warnings() = std::move(result.warnings());
    return {.output_actions = std::move(failure)};
  }

  auto validation = dataStructureResult.value().applyImageMetadata(importData.file_path, selectedPaths, useDefaultGeometryValues);
  if(validation.invalid())
  {
    for(auto& error : validation.errors())
    {
      if(error.code == ImageGeom::k_InvalidOrigin || error.code == ImageGeom::k_InvalidSpacing)
      {
        error.message += fmt::format(" Enable '{}' to use defaults for invalid components in the loaded geometry.", Dream3dImportParameter::k_UseDefaultGeometryValuesLabel.view());
      }
    }
    auto failure = ConvertInvalidResult<OutputActions>(std::move(validation));
    failure.warnings() = std::move(result.warnings());
    return {.output_actions = std::move(failure)};
  }

  auto boundsValidation = hdf5::RectGridGeomIO::ValidateImportedBounds(importedDataStructure, importData.file_path, selectedPaths);
  if(boundsValidation.invalid())
  {
    auto failure = ConvertInvalidResult<OutputActions>(std::move(boundsValidation));
    failure.warnings() = std::move(result.warnings());
    return {.output_actions = std::move(failure)};
  }

  // The action reports each selected geometry's defaulted values when applied in either mode.
  result.value().appendAction(std::make_unique<ImportH5ObjectPathsAction>(importData.file_path, selectedPaths, useDefaultGeometryValues));
  return {.output_actions = std::move(result)};
}

Result<> ReadDREAM3DFilter::executeImpl(DataStructure& /*dataStructure*/, const Arguments& /*filterArgs*/, const PipelineFilter* /*pipelineNode*/, const MessageHandler& /*messageHandler*/,
                                        const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  return {};
}

nlohmann::json ReadDREAM3DFilter::toJson(const Arguments& args) const
{
  auto json = IFilter::toJson(args);
  // Disabled writing pipeline json from DREAM3D file to prevent infinite recursive loop
  // when the pipeline reads and writes to the same file
  // See https://github.com/BlueQuartzSoftware/simplnx/pull/1033

  // auto importData = filterArgs.value<Dream3dImportParameter::ImportData>(k_ImportFileData);
  // if(!importData.FilePath.empty())
  // {
  //   auto d3dReader = nx::core::HDF5::H5FileIO::ReadFile(importData.FilePath);
  //   if(d3dReader.isValid())
  //   {
  //     std::string fileVersion = DREAM3D::GetFileVersion(d3dReader);
  //     // File version checking should be more robust
  //     if(fileVersion == DREAM3D::k_CurrentFileVersion)
  //     {
  //       Result<Pipeline> pipelineResult = DREAM3D::ImportPipelineFromFile(d3dReader);
  //       if(pipelineResult.valid())
  //       {
  //         json[k_ImportFileData] = pipelineResult.value().toJson();
  //       }
  //     }
  //   }
  // }
  return json;
}

Result<Arguments> ReadDREAM3DFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ReadDREAM3DFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertTopParameters<simpl_conversion::DataContainerReaderFilterParameterConverter>(args, json, k_ImportFileData));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
