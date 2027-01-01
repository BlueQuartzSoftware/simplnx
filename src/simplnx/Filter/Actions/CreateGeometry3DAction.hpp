#pragma once

#include "simplnx/Common/Array.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/HexahedralGeom.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/TetrahedralGeom.hpp"
#include "simplnx/Filter/Actions/CopyDataObjectAction.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/simplnx_export.hpp"

#include <fmt/core.h>

#include <array>
#include <memory>
#include <utility>

namespace nx::core
{

/**
 * @class CreateGeometry3DAction
 * @brief Creates a cell geometry with vertex and cell attribute matrices.
 * @tparam Geometry3DType Tetrahedral or hexahedral geometry type.
 *
 * The length unit describes the vertex coordinates. Applying the action leaves their scale unchanged.
 * When reusing coordinates from another geometry, pass that geometry's length unit.
 */
template <typename Geometry3DType>
class CreateGeometry3DAction : public IDataCreationAction
{
public:
  using DimensionType = std::vector<size_t>;

  /**
   * @brief Configures the action to allocate new coordinate and connectivity arrays.
   * @param geometryPath Destination path for the new geometry.
   * @param numCells Number of cells in the connectivity array.
   * @param numVertices Number of XYZ coordinate tuples.
   * @param vertexAttributeMatrixName Name of the attribute matrix with one tuple per vertex.
   * @param cellAttributeMatrixName Name of the attribute matrix with one tuple per cell.
   * @param sharedVerticesName Name of the vertex coordinate array.
   * @param sharedCellsName Name of the array that holds one vertex index for each corner of a cell.
   * @param units Length unit of the vertex coordinates. Defaults to Meter.
   */
  CreateGeometry3DAction(const DataPath& geometryPath, size_t numCells, size_t numVertices, std::string vertexAttributeMatrixName, std::string cellAttributeMatrixName, std::string sharedVerticesName,
                         std::string sharedCellsName, IGeometry::LengthUnit units = IGeometry::LengthUnit::Meter)
  : CreateGeometry3DAction(geometryPath, TupleShapeType({numCells}), TupleShapeType({numVertices}), std::move(vertexAttributeMatrixName), std::move(cellAttributeMatrixName),
                           std::move(sharedVerticesName), std::move(sharedCellsName), units)
  {
  }

  /** @brief Declares new lists with independent known or execution-dependent tuple shapes. */
  CreateGeometry3DAction(const DataPath& geometryPath, TupleShapeType cellShape, TupleShapeType vertexShape, std::string vertexAttributeMatrixName, std::string cellAttributeMatrixName,
                         std::string sharedVerticesName, std::string sharedCellsName, IGeometry::LengthUnit units = IGeometry::LengthUnit::Meter)
  : IDataCreationAction(geometryPath)
  , m_CellShape(std::move(cellShape))
  , m_VertexShape(std::move(vertexShape))
  , m_VertexDataName(std::move(vertexAttributeMatrixName))
  , m_CellDataName(std::move(cellAttributeMatrixName))
  , m_SharedVerticesName(std::move(sharedVerticesName))
  , m_SharedCellsName(std::move(sharedCellsName))
  , m_Units(units)
  {
  }

  /**
   * @brief Configures the action to use existing vertex coordinates and cell connectivity.
   * @param geometryPath Destination path for the new geometry.
   * @param inputVerticesArrayPath Path to the float32 array of XYZ coordinates.
   * @param inputCellsArrayPath Path to the mesh index array with one vertex index for each corner of a cell.
   * @param vertexAttributeMatrixName Name of the attribute matrix with the same tuple shape as the vertices.
   * @param cellAttributeMatrixName Name of the attribute matrix with the same tuple shape as the cells.
   * @param arrayType Copy duplicates both arrays. Move transfers them from their source parents. Reference shares them.
   * @param units Length unit of the supplied coordinates. Defaults to Meter.
   */
  CreateGeometry3DAction(const DataPath& geometryPath, const DataPath& inputVerticesArrayPath, const DataPath& inputCellsArrayPath, std::string vertexAttributeMatrixName,
                         std::string cellAttributeMatrixName, const ArrayHandlingType& arrayType, IGeometry::LengthUnit units = IGeometry::LengthUnit::Meter)
  : IDataCreationAction(geometryPath)
  , m_VertexDataName(std::move(vertexAttributeMatrixName))
  , m_CellDataName(std::move(cellAttributeMatrixName))
  , m_SharedVerticesName(inputVerticesArrayPath.getTargetName())
  , m_SharedCellsName(inputCellsArrayPath.getTargetName())
  , m_InputVertices(inputVerticesArrayPath)
  , m_InputCells(inputCellsArrayPath)
  , m_ArrayHandlingType(arrayType)
  , m_Units(units)
  {
  }

  ~CreateGeometry3DAction() noexcept override = default;

  CreateGeometry3DAction(const CreateGeometry3DAction&) = delete;
  CreateGeometry3DAction(CreateGeometry3DAction&&) noexcept = delete;
  CreateGeometry3DAction& operator=(const CreateGeometry3DAction&) = delete;
  CreateGeometry3DAction& operator=(CreateGeometry3DAction&&) noexcept = delete;

  /**
   * @brief Creates the geometry and sets its length unit in both preflight and execution.
   * @param dataStructure Destination data structure.
   * @param mode Preflight creates placeholders for new and copied arrays. Execute materializes their values.
   * @return Success, or an error if the action cannot create the geometry or attach its arrays or attribute matrices.
   * @throws std::runtime_error If a newly allocated coordinate or connectivity array cannot be retrieved at its path.
   */
  Result<> apply(DataStructure& dataStructure, Mode mode) const override
  {
    static constexpr StringLiteralType k_Prefix = "CreateGeometry3DAction: ";
    using MeshIndexType = IGeometry::MeshIndexType;
    using SharedCellListType = IGeometry::SharedFaceListType;
    const DataPath cellDataPath = getCellDataPath();
    const DataPath vertexDataPath = getVertexDataPath();

    if(getCreatedPath().empty())
    {
      return MakeErrorResult(-5601, fmt::format("{}CreateGeometry3DAction: Geometry Path cannot be empty", k_Prefix));
    }

    const BaseGroup* parentObjectPtr = dataStructure.getDataAs<BaseGroup>(getCreatedPath());
    if(parentObjectPtr != nullptr)
    {
      return MakeErrorResult(-5602, fmt::format("{}CreateGeometry3DAction: DataObject already exists at path '{}'", k_Prefix, getCreatedPath().toString()));
    }

    const DataPath parentPath = getCreatedPath().getParent();
    if(!parentPath.empty())
    {
      const Result<LinkedPath> geomPath = dataStructure.makePath(parentPath);
      if(geomPath.invalid())
      {
        return MakeErrorResult(-5603, fmt::format("{}CreateGeometry3DAction: Geometry could not be created at path:'{}'", k_Prefix, getCreatedPath().toString()));
      }
    }
    if(!dataStructure.getId(parentPath).has_value())
    {
      return MakeErrorResult(-5604, fmt::format("{}CreateGeometry3DAction: Parent Id was not available for path:'{}'", k_Prefix, parentPath.toString()));
    }

    auto* const verticesPtr = dataStructure.getDataAs<Float32ArrayType>(m_InputVertices);
    if(m_ArrayHandlingType != ArrayHandlingType::Create && verticesPtr == nullptr)
    {
      return MakeErrorResult(-5605, fmt::format("{}CreateGeometry3DAction: Could not find vertices array at path '{}'", k_Prefix, m_InputVertices.toString()));
    }

    auto* const cellsPtr = dataStructure.getDataAs<DataArray<MeshIndexType>>(m_InputCells);
    if(m_ArrayHandlingType != ArrayHandlingType::Create && cellsPtr == nullptr)
    {
      return MakeErrorResult(-5606, fmt::format("{}CreateGeometry3DAction: Could not find cells array at path '{}'", k_Prefix, m_InputCells.toString()));
    }

    if(mode == Mode::Execute && m_ArrayHandlingType != ArrayHandlingType::Create)
    {
      auto resolved = dataStructure.validateResolvedTupleShapes(std::array{verticesPtr->getId(), cellsPtr->getId()});
      if(resolved.invalid())
      {
        return resolved;
      }
    }

    auto geometry3dPtr = Geometry3DType::Create(dataStructure, getCreatedPath().getTargetName(), dataStructure.getId(parentPath));

    // Preview copies need only shape metadata. Execution copies values under the destination storage policy.
    const bool copy = m_ArrayHandlingType == ArrayHandlingType::Copy;
    if(copy && mode == Mode::Execute)
    {
      const auto vertexPath = getCreatedPath().createChildPath(m_SharedVerticesName);
      auto result = CopyDataObjectAction(m_InputVertices, vertexPath, {vertexPath}).apply(dataStructure, mode);
      if(result.invalid())
      {
        return result;
      }
      const auto elementPath = getCreatedPath().createChildPath(m_SharedCellsName);
      result = CopyDataObjectAction(m_InputCells, elementPath, {elementPath}).apply(dataStructure, mode);
      if(result.invalid())
      {
        return result;
      }
      geometry3dPtr->setPolyhedraList(dataStructure.getDataRefAs<DataArray<MeshIndexType>>(elementPath));
      geometry3dPtr->setVertices(dataStructure.getDataRefAs<Float32ArrayType>(vertexPath));
    }
    else if(m_ArrayHandlingType == ArrayHandlingType::Move)
    {
      const auto geomId = geometry3dPtr->getId();

      const auto verticesId = verticesPtr->getId();
      dataStructure.setAdditionalParent(verticesId, geomId);
      const auto oldVertexParentId = dataStructure.getId(m_InputVertices.getParent());
      if(!oldVertexParentId.has_value())
      {
        return MakeErrorResult(-5607, fmt::format("{}CreateGeometry3DAction: Failed to remove vertices array '{}' from parent at path '{}' while moving array", k_Prefix, m_SharedVerticesName,
                                                  m_InputVertices.getParent().toString()));
      }
      dataStructure.removeParent(verticesId, oldVertexParentId.value());

      const auto cellsId = cellsPtr->getId();
      dataStructure.setAdditionalParent(cellsId, geomId);
      const auto oldCellParentId = dataStructure.getId(m_InputCells.getParent());
      if(!oldCellParentId.has_value())
      {
        return MakeErrorResult(-5608, fmt::format("{}CreateGeometry3DAction: Failed to remove cells array '{}' from parent at path '{}' while moving array", k_Prefix, m_SharedCellsName,
                                                  m_InputCells.getParent().toString()));
      }
      dataStructure.removeParent(cellsId, oldCellParentId.value());

      geometry3dPtr->setVertices(*verticesPtr);
      geometry3dPtr->setPolyhedraList(*cellsPtr);
    }
    else if(m_ArrayHandlingType == ArrayHandlingType::Reference)
    {
      const auto geomId = geometry3dPtr->getId();
      dataStructure.setAdditionalParent(verticesPtr->getId(), geomId);
      dataStructure.setAdditionalParent(cellsPtr->getId(), geomId);
      geometry3dPtr->setVertices(*verticesPtr);
      geometry3dPtr->setPolyhedraList(*cellsPtr);
    }
    else
    {
      const DataPath cellsPath = getCreatedPath().createChildPath(m_SharedCellsName);
      Result result = CreateArrayAction(DataType::uint64, copy ? cellsPtr->getTupleShape() : m_CellShape, copy ? cellsPtr->getComponentShape() : ShapeType{Geometry3DType::k_NumVerts}, cellsPath)
                          .apply(dataStructure, mode);
      if(result.invalid())
      {
        return MergeResults(result, MakeErrorResult(-5609, fmt::format("{}CreateGeometry3DAction: Could not allocate SharedCellList '{}'", k_Prefix, cellsPath.toString())));
      }
      auto* polyhedronListPtr = dataStructure.getDataAs<SharedCellListType>(cellsPath);
      if(polyhedronListPtr == nullptr)
      {
        throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", cellsPath.toString()));
      }
      geometry3dPtr->setPolyhedraList(*polyhedronListPtr);

      // Vertices use three coordinates.
      const DataPath vertexPath = getCreatedPath().createChildPath(m_SharedVerticesName);

      result = CreateArrayAction(DataType::float32, copy ? verticesPtr->getTupleShape() : m_VertexShape, copy ? verticesPtr->getComponentShape() : ShapeType{3}, vertexPath).apply(dataStructure, mode);
      if(result.invalid())
      {
        return MergeResults(result, MakeErrorResult(-5610, fmt::format("{}CreateGeometry3DAction: Could not allocate SharedVertList '{}'", k_Prefix, vertexPath.toString())));
      }
      auto* vertexArrayPtr = dataStructure.getDataAs<Float32ArrayType>(vertexPath);
      if(vertexArrayPtr == nullptr)
      {
        throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", vertexPath.toString()));
      }
      geometry3dPtr->setVertices(*vertexArrayPtr);
    }

    auto* cellAttributeMatrixPtr = AttributeMatrix::Create(dataStructure, m_CellDataName, geometry3dPtr->getPolyhedraRef().getTupleShape(), geometry3dPtr->getId());
    if(cellAttributeMatrixPtr == nullptr)
    {
      return MakeErrorResult(-5611, fmt::format("{}CreateGeometry3DAction: Failed to create attribute matrix: '{}'", k_Prefix, cellDataPath.toString()));
    }
    geometry3dPtr->setPolyhedraAttributeMatrix(*cellAttributeMatrixPtr);

    auto* vertexAttributeMatrixPtr = AttributeMatrix::Create(dataStructure, m_VertexDataName, geometry3dPtr->getVerticesRef().getTupleShape(), geometry3dPtr->getId());
    if(vertexAttributeMatrixPtr == nullptr)
    {
      return MakeErrorResult(-5612, fmt::format("{}CreateGeometry3DAction: Failed to create attribute matrix: '{}'", k_Prefix, vertexDataPath.toString()));
    }
    geometry3dPtr->setVertexAttributeMatrix(*vertexAttributeMatrixPtr);
    geometry3dPtr->setUnits(m_Units);

    return {};
  }

  /**
   * @brief Copies the action configuration, including the length unit and array handling mode.
   * @return A new action for the same destination path.
   */
  UniquePointerType clone() const override
  {
    auto action = std::make_unique<CreateGeometry3DAction>(getCreatedPath(), m_CellShape, m_VertexShape, m_VertexDataName, m_CellDataName, m_SharedVerticesName, m_SharedCellsName, m_Units);
    action->m_InputVertices = m_InputVertices;
    action->m_InputCells = m_InputCells;
    action->m_ArrayHandlingType = m_ArrayHandlingType;
    return action;
  }

  const DataPath& geometryPath() const
  {
    return getCreatedPath();
  }

  DataPath getCellDataPath() const
  {
    return getCreatedPath().createChildPath(m_CellDataName);
  }

  DataPath getVertexDataPath() const
  {
    return getCreatedPath().createChildPath(m_VertexDataName);
  }

  /** @brief Returns the declared count, or no value for a pending or supplied list. */
  [[nodiscard]] TupleCountType numCells() const
  {
    return m_CellShape.getNumberOfTuples();
  }

  /** @brief Returns the declared count, or no value for a pending or supplied list. */
  [[nodiscard]] TupleCountType numVertices() const
  {
    return m_VertexShape.getNumberOfTuples();
  }

  /**
   * @brief Returns paths created by this action.
   * @return Geometry and attribute-matrix paths. Create and Copy also return
   * topology-array paths.
   */
  std::vector<DataPath> getAllCreatedPaths() const override
  {
    const auto topLevelCreatedPath = getCreatedPath();
    std::vector<DataPath> createdPaths = {topLevelCreatedPath, getCellDataPath(), getVertexDataPath()};
    if(m_ArrayHandlingType == ArrayHandlingType::Create || m_ArrayHandlingType == ArrayHandlingType::Copy)
    {
      createdPaths.push_back(topLevelCreatedPath.createChildPath(m_SharedVerticesName));
      createdPaths.push_back(topLevelCreatedPath.createChildPath(m_SharedCellsName));
    }
    return createdPaths;
  }

protected:
  CreateGeometry3DAction() = default;

private:
  TupleShapeType m_CellShape = TupleShapeType::ExecutionDependent();
  TupleShapeType m_VertexShape = TupleShapeType::ExecutionDependent();
  std::string m_VertexDataName;
  std::string m_CellDataName;
  std::string m_SharedVerticesName;
  std::string m_SharedCellsName;
  DataPath m_InputVertices;
  DataPath m_InputCells;
  ArrayHandlingType m_ArrayHandlingType = ArrayHandlingType::Create;
  IGeometry::LengthUnit m_Units = IGeometry::LengthUnit::Meter;
};

using CreateTetrahedralGeometryActionType = CreateGeometry3DAction<TetrahedralGeom>;
using CreateHexahedralGeometryActionType = CreateGeometry3DAction<HexahedralGeom>;
} // namespace nx::core
