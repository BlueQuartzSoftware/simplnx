#pragma once

#include "simplnx/Common/Array.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"
#include "simplnx/simplnx_export.hpp"

#include <fmt/core.h>

#include <memory>
#include <utility>

namespace nx::core
{

/**
 * @class CreateGeometry1DAction
 * @brief Creates an edge geometry with vertex and edge attribute matrices.
 * @tparam Geometry1DType Edge geometry type.
 *
 * The length unit describes the vertex coordinates. Applying the action leaves their scale unchanged.
 * When reusing coordinates from another geometry, pass that geometry's length unit.
 */
template <typename Geometry1DType>
class CreateGeometry1DAction : public IDataCreationAction
{
public:
  using DimensionType = std::vector<size_t>;

  /**
   * @brief Configures the action to allocate new coordinate and connectivity arrays.
   * @param geometryPath Destination path for the new geometry.
   * @param numEdges Number of edges in the connectivity array.
   * @param numVertices Number of XYZ coordinate tuples.
   * @param vertexAttributeMatrixName Name of the attribute matrix with one tuple per vertex.
   * @param edgeAttributeMatrixName Name of the attribute matrix with one tuple per edge.
   * @param sharedVerticesName Name of the vertex coordinate array.
   * @param sharedEdgesName Name of the array that holds two vertex indices per edge.
   * @param units Length unit of the vertex coordinates. Defaults to Meter.
   */
  CreateGeometry1DAction(const DataPath& geometryPath, size_t numEdges, size_t numVertices, std::string vertexAttributeMatrixName, std::string edgeAttributeMatrixName, std::string sharedVerticesName,
                         std::string sharedEdgesName, IGeometry::LengthUnit units = IGeometry::LengthUnit::Meter)
  : IDataCreationAction(geometryPath)
  , m_NumEdges(numEdges)
  , m_NumVertices(numVertices)
  , m_VertexDataName(std::move(vertexAttributeMatrixName))
  , m_EdgeDataName(std::move(edgeAttributeMatrixName))
  , m_SharedVerticesName(std::move(sharedVerticesName))
  , m_SharedEdgesName(std::move(sharedEdgesName))
  , m_Units(units)
  {
  }

  /**
   * @brief Configures the action to use existing vertex coordinates and edge connectivity.
   * @param geometryPath Destination path for the new geometry.
   * @param inputVerticesArrayPath Path to the float32 array of XYZ coordinates.
   * @param inputEdgesArrayPath Path to the mesh index array with two vertex indices per edge.
   * @param vertexAttributeMatrixName Name of the attribute matrix with the same tuple shape as the vertices.
   * @param edgeAttributeMatrixName Name of the attribute matrix with the same tuple shape as the edges.
   * @param arrayType Copy duplicates both arrays. Move transfers them from their source parents. Reference shares them.
   * @param units Length unit of the supplied coordinates. Defaults to Meter.
   */
  CreateGeometry1DAction(const DataPath& geometryPath, const DataPath& inputVerticesArrayPath, const DataPath& inputEdgesArrayPath, std::string vertexAttributeMatrixName,
                         std::string edgeAttributeMatrixName, const ArrayHandlingType& arrayType, IGeometry::LengthUnit units = IGeometry::LengthUnit::Meter)
  : IDataCreationAction(geometryPath)
  , m_VertexDataName(std::move(vertexAttributeMatrixName))
  , m_EdgeDataName(std::move(edgeAttributeMatrixName))
  , m_SharedVerticesName(inputVerticesArrayPath.getTargetName())
  , m_SharedEdgesName(inputEdgesArrayPath.getTargetName())
  , m_InputVertices(inputVerticesArrayPath)
  , m_InputEdges(inputEdgesArrayPath)
  , m_ArrayHandlingType(arrayType)
  , m_Units(units)
  {
  }

  ~CreateGeometry1DAction() noexcept override = default;

  CreateGeometry1DAction(const CreateGeometry1DAction&) = delete;
  CreateGeometry1DAction(CreateGeometry1DAction&&) noexcept = delete;
  CreateGeometry1DAction& operator=(const CreateGeometry1DAction&) = delete;
  CreateGeometry1DAction& operator=(CreateGeometry1DAction&&) noexcept = delete;

  /**
   * @brief Creates the geometry and sets its length unit in both preflight and execution.
   * @param dataStructure Destination data structure.
   * @param mode Preflight creates placeholders for new and copied arrays. Execute materializes their values.
   * @return Success, or an error if the action cannot create the geometry or attach its arrays or attribute matrices.
   * @throws std::runtime_error If a newly allocated coordinate or connectivity array cannot be retrieved at its path.
   */
  Result<> apply(DataStructure& dataStructure, Mode mode) const override
  {
    static constexpr StringLiteralType k_Prefix = "CreateGeometry1DAction: ";

    using MeshIndexType = IGeometry::MeshIndexType;
    using SharedEdgeListType = IGeometry::SharedEdgeListType;
    DataPath edgeDataPath = getEdgeDataPath();
    DataPath vertexDataPath = getVertexDataPath();

    if(getCreatedPath().empty())
    {
      return MakeErrorResult(-5401, fmt::format("{}CreateGeometry1DAction: Geometry Path cannot be empty", k_Prefix));
    }

    const BaseGroup* parentObjectPtr = dataStructure.getDataAs<BaseGroup>(getCreatedPath());
    if(parentObjectPtr != nullptr)
    {
      return MakeErrorResult(-5402, fmt::format("{}CreateGeometry1DAction: DataObject already exists at path '{}'", k_Prefix, getCreatedPath().toString()));
    }

    DataPath parentPath = getCreatedPath().getParent();
    if(!parentPath.empty())
    {
      Result<LinkedPath> geomPath = dataStructure.makePath(parentPath);
      if(geomPath.invalid())
      {
        return MakeErrorResult(-5403, fmt::format("{}CreateGeometry1DAction: Geometry could not be created at path:'{}'", k_Prefix, getCreatedPath().toString()));
      }
    }
    if(!dataStructure.getId(parentPath).has_value())
    {
      return MakeErrorResult(-5404, fmt::format("{}CreateGeometry1DAction: Parent Id was not available for path:'{}'", k_Prefix, parentPath.toString()));
    }

    auto* const verticesPtr = dataStructure.getDataAs<Float32ArrayType>(m_InputVertices);
    if(m_ArrayHandlingType != ArrayHandlingType::Create && verticesPtr == nullptr)
    {
      return MakeErrorResult(-5405, fmt::format("{}CreateGeometry1DAction: Could not find vertices array at path '{}'", k_Prefix, m_InputVertices.toString()));
    }

    auto* const edgesPtr = dataStructure.getDataAs<DataArray<MeshIndexType>>(m_InputEdges);
    if(m_ArrayHandlingType != ArrayHandlingType::Create && edgesPtr == nullptr)
    {
      return MakeErrorResult(-5406, fmt::format("{}CreateGeometry1DAction: Could not find edges array at path '{}'", k_Prefix, m_InputEdges.toString()));
    }

    auto geometry1dPtr = Geometry1DType::Create(dataStructure, getCreatedPath().getTargetName(), dataStructure.getId(parentPath));
    DimensionType edgeTupleShape = {m_NumEdges};
    DimensionType vertexTupleShape = {m_NumVertices};

    if(m_ArrayHandlingType != ArrayHandlingType::Create)
    {
      edgeTupleShape = edgesPtr->getTupleShape().copyDimensions();
      vertexTupleShape = verticesPtr->getTupleShape().copyDimensions();
    }

    if(m_ArrayHandlingType == ArrayHandlingType::Copy)
    {
      std::shared_ptr<DataObject> vertexCopy = CopyDataObject(*verticesPtr, getCreatedPath().createChildPath(m_SharedVerticesName), mode);
      const auto vertexArray = std::dynamic_pointer_cast<Float32ArrayType>(vertexCopy);

      std::shared_ptr<DataObject> edgesCopy = CopyDataObject(*edgesPtr, getCreatedPath().createChildPath(m_SharedEdgesName), mode);
      const auto edgesArray = std::dynamic_pointer_cast<DataArray<MeshIndexType>>(edgesCopy);

      geometry1dPtr->setEdgeList(*edgesArray);
      geometry1dPtr->setVertices(*vertexArray);
    }
    else if(m_ArrayHandlingType == ArrayHandlingType::Move)
    {
      const auto geomId = geometry1dPtr->getId();

      const auto verticesId = verticesPtr->getId();
      dataStructure.setAdditionalParent(verticesId, geomId);
      const auto oldVertexParentId = dataStructure.getId(m_InputVertices.getParent());
      if(!oldVertexParentId.has_value())
      {
        return MakeErrorResult(-5407, fmt::format("{}CreateGeometry1DAction: Failed to remove vertices array '{}' from parent at path '{}' while moving array", k_Prefix, m_SharedVerticesName,
                                                  m_InputVertices.getParent().toString()));
      }
      dataStructure.removeParent(verticesId, oldVertexParentId.value());

      const auto edgesId = edgesPtr->getId();
      dataStructure.setAdditionalParent(edgesId, geomId);
      const auto oldEdgeParentId = dataStructure.getId(m_InputEdges.getParent());
      if(!oldEdgeParentId.has_value())
      {
        return MakeErrorResult(-5408, fmt::format("{}CreateGeometry1DAction: Failed to remove edges array '{}' from parent at path '{}' while moving array", k_Prefix, m_SharedEdgesName,
                                                  m_InputEdges.getParent().toString()));
      }
      dataStructure.removeParent(edgesId, oldEdgeParentId.value());

      geometry1dPtr->setVertices(*verticesPtr);
      geometry1dPtr->setEdgeList(*edgesPtr);
    }
    else if(m_ArrayHandlingType == ArrayHandlingType::Reference)
    {
      const auto geomId = geometry1dPtr->getId();
      dataStructure.setAdditionalParent(verticesPtr->getId(), geomId);
      dataStructure.setAdditionalParent(edgesPtr->getId(), geomId);
      geometry1dPtr->setVertices(*verticesPtr);
      geometry1dPtr->setEdgeList(*edgesPtr);
    }
    else
    {
      DataPath edgesPath = getCreatedPath().createChildPath(m_SharedEdgesName);
      Result result = array_creation_utilities::CreateArray<MeshIndexType>(dataStructure, edgeTupleShape, {2}, edgesPath, mode);
      if(result.invalid())
      {
        return MergeResults(result, MakeErrorResult(-5409, fmt::format("{}CreateGeometry1DAction: Could not allocate SharedEdgeList '{}'", k_Prefix, edgesPath.toString())));
      }
      auto* createdEdgesPtr = dataStructure.getDataAs<SharedEdgeListType>(edgesPath);
      if(createdEdgesPtr == nullptr)
      {
        throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", edgesPath.toString()));
      }
      geometry1dPtr->setEdgeList(*createdEdgesPtr);

      // Vertices use three coordinates.
      DataPath vertexPath = getCreatedPath().createChildPath(m_SharedVerticesName);

      result = array_creation_utilities::CreateArray<float32>(dataStructure, vertexTupleShape, {3}, vertexPath, mode);
      if(result.invalid())
      {
        return MergeResults(result, MakeErrorResult(-5410, fmt::format("{}CreateGeometry1DAction: Could not allocate SharedVertList '{}'", k_Prefix, vertexPath.toString())));
      }
      auto* vertexArrayPtr = dataStructure.getDataAs<Float32ArrayType>(vertexPath);
      if(vertexArrayPtr == nullptr)
      {
        throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", vertexPath.toString()));
      }
      geometry1dPtr->setVertices(*vertexArrayPtr);
    }

    auto* edgeAttributeMatrixPtr = AttributeMatrix::Create(dataStructure, m_EdgeDataName, TupleShapeType::FromStorage(edgeTupleShape), geometry1dPtr->getId());
    if(edgeAttributeMatrixPtr == nullptr)
    {
      return MakeErrorResult(-5411, fmt::format("{}CreateGeometry1DAction: Failed to create attribute matrix: '{}'", k_Prefix, edgeDataPath.toString()));
    }
    geometry1dPtr->setEdgeAttributeMatrix(*edgeAttributeMatrixPtr);

    auto* vertexAttributeMatrixPtr = AttributeMatrix::Create(dataStructure, m_VertexDataName, TupleShapeType::FromStorage(vertexTupleShape), geometry1dPtr->getId());
    if(vertexAttributeMatrixPtr == nullptr)
    {
      return MakeErrorResult(-5412, fmt::format("{}CreateGeometry1DAction: Failed to create attribute matrix: '{}'", k_Prefix, vertexDataPath.toString()));
    }
    geometry1dPtr->setVertexAttributeMatrix(*vertexAttributeMatrixPtr);
    geometry1dPtr->setUnits(m_Units);

    return {};
  }

  /**
   * @brief Copies the action configuration, including the length unit and array handling mode.
   * @return A new action for the same destination path.
   */
  UniquePointerType clone() const override
  {
    auto action = std::make_unique<CreateGeometry1DAction>(getCreatedPath(), m_NumEdges, m_NumVertices, m_VertexDataName, m_EdgeDataName, m_SharedVerticesName, m_SharedEdgesName, m_Units);
    action->m_InputVertices = m_InputVertices;
    action->m_InputEdges = m_InputEdges;
    action->m_ArrayHandlingType = m_ArrayHandlingType;
    return action;
  }

  const DataPath& geometryPath() const
  {
    return getCreatedPath();
  }

  DataPath getEdgeDataPath() const
  {
    return getCreatedPath().createChildPath(m_EdgeDataName);
  }

  DataPath getVertexDataPath() const
  {
    return getCreatedPath().createChildPath(m_VertexDataName);
  }

  IGeometry::MeshIndexType numEdges() const
  {
    return m_NumEdges;
  }

  IGeometry::MeshIndexType numVertices() const
  {
    return m_NumVertices;
  }

  /**
   * @brief Returns paths created by this action.
   * @return Geometry and attribute-matrix paths. Create and Copy also return
   * topology-array paths.
   */
  std::vector<DataPath> getAllCreatedPaths() const override
  {
    auto topLevelCreatedPath = getCreatedPath();
    std::vector<DataPath> createdPaths = {topLevelCreatedPath, getEdgeDataPath(), getVertexDataPath()};
    if(m_ArrayHandlingType == ArrayHandlingType::Create || m_ArrayHandlingType == ArrayHandlingType::Copy)
    {
      createdPaths.push_back(topLevelCreatedPath.createChildPath(m_SharedVerticesName));
      createdPaths.push_back(topLevelCreatedPath.createChildPath(m_SharedEdgesName));
    }
    return createdPaths;
  }

protected:
  CreateGeometry1DAction() = default;

private:
  IGeometry::MeshIndexType m_NumEdges = 1;
  IGeometry::MeshIndexType m_NumVertices = 2;
  std::string m_VertexDataName;
  std::string m_EdgeDataName;
  std::string m_SharedVerticesName;
  std::string m_SharedEdgesName;
  DataPath m_InputVertices;
  DataPath m_InputEdges;
  ArrayHandlingType m_ArrayHandlingType = ArrayHandlingType::Create;
  IGeometry::LengthUnit m_Units = IGeometry::LengthUnit::Meter;
};

using CreateEdgeGeometryActionType = CreateGeometry1DAction<EdgeGeom>;
} // namespace nx::core
