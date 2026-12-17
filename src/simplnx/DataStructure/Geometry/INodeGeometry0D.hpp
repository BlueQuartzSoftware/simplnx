#pragma once

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/BoundingBox.hpp"
#include "simplnx/Common/StringLiteral.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"

#include <optional>

namespace nx::core
{
class SIMPLNX_EXPORT INodeGeometry0D : public IGeometry
{
public:
  static constexpr StringLiteralType k_TypeName = "INodeGeometry0D";
  static constexpr StringLiteralType k_SharedVertexListName = "Shared Vertex List";
  static constexpr StringLiteralType k_VertexAttributeMatrixName = "Vertex Data";

  INodeGeometry0D() = delete;
  INodeGeometry0D(const INodeGeometry0D&) = default;
  INodeGeometry0D(INodeGeometry0D&&) noexcept = default;

  INodeGeometry0D& operator=(const INodeGeometry0D&) = delete;
  INodeGeometry0D& operator=(INodeGeometry0D&&) noexcept = delete;

  ~INodeGeometry0D() noexcept override = default;

  /**
   * @brief Returns a shared pointer to the vertex coordinates array
   * @return
   */
  SharedVertexListType* getVertices();

  /**
   * @brief Returns a shared pointer to the vertex coordinates array
   * @return
   */
  const SharedVertexListType* getVertices() const;

  /**
   * @brief Returns a reference to the vertex coordinates array
   * @return
   */
  SharedVertexListType& getVerticesRef();

  /**
   * @brief Returns a reference to the vertex coordinates array
   * @return
   */
  const SharedVertexListType& getVerticesRef() const;

  /**
   * @brief Sets the internal reference to vertex coordinates to vertices
   * @param vertices Coordinate array to use for vertex coordinates.
   */
  void setVertices(const SharedVertexListType& vertices);

  /**
   * @brief Returns the optional ID of the vertex list array.
   * @return std::optional<IdType> The vertex list ID if it exists
   */
  std::optional<IdType> getVertexListId() const;

  /**
   * @brief Sets the ID of the vertex list array.
   * @param vertices The optional ID of the vertex list array
   */
  void setVertexListId(const std::optional<IdType>& vertices);

  /**
   * @brief Resizes the vertex list to the target size.
   * @param size Specifies the new vertex count.
   * @return Error if the vertex store cannot resize.
   */
  [[nodiscard]] Result<> resizeVertexList(usize size);

  /**
   * @brief Returns the number of vertices in the geometry.
   * @return usize
   */
  usize getNumberOfVertices() const;

  /**
   * @brief Returns the number of vertices for this geometry
   * @return
   */
  usize getNumberOfCells() const override;

  /**
   * @brief Calculates and returns the bounding box for this geometry
   * @return
   */
  BoundingBox3DfType getBoundingBox() const;

  /**
   * @brief Returns whether this geometry is in a YZ plane.
   * Returns empty if the vertex list does not exist.
   * @return
   */
  Result<bool> isYZPlane() const;

  /**
   * @brief Returns whether this geometry is in a XY plane
   * Returns empty if the vertex list does not exist.
   * @return
   */
  Result<bool> isXYPlane() const;

  /**
   * @brief Returns whether this geometry is in a XZ plane
   * Returns empty if the vertex list does not exist.
   * @return
   */
  Result<bool> isXZPlane() const;

  /**
   * @brief Gets the coordinates at the target vertex ID.
   * @param vertId
   * @return
   */
  Vec3<float32> getVertexCoordinate(usize vertId) const;

  /**
   * @brief Sets the coordinates for the specified vertex ID.
   * @param vertId
   * @param coordinate
   */
  void setVertexCoordinate(usize vertId, const Vec3<float32>& coordinate);

  /**
   * @brief Returns the DataStructure unique ID of the vertex coordinate array
   * @return
   */
  const std::optional<IdType>& getSharedVertexDataArrayId() const;

  /**
   * @brief Returns the DataStructure unique ID of the Attribute Matrix that holds data assigned to each vertex coordinate
   * @return
   */
  const std::optional<IdType>& getVertexAttributeMatrixId() const;

  /**
   * @brief Sets the ID of the vertex data array.
   * @param vertexDataId The optional ID of the vertex data array
   */
  void setVertexDataId(const OptionalIdType& vertexDataId);

  /**
   * @brief Returns pointer to the Attribute Matrix that holds data assigned to each vertex coordinate
   * @return
   */
  AttributeMatrix* getVertexAttributeMatrix();

  /**
   * @brief Returns pointer to the Attribute Matrix that holds data assigned to each vertex coordinate
   * @return
   */
  const AttributeMatrix* getVertexAttributeMatrix() const;

  /**
   * @brief Returns reference to the Attribute Matrix that holds data assigned to each vertex coordinate
   * @return
   */
  AttributeMatrix& getVertexAttributeMatrixRef();

  /**
   * @brief Returns reference to the Attribute Matrix that holds data assigned to each vertex coordinate
   * @return
   */
  const AttributeMatrix& getVertexAttributeMatrixRef() const;

  /**
   * @brief Returns the DataPath to the AttributeMatrix for the vertex data
   * @return
   */
  DataPath getVertexAttributeMatrixDataPath() const;

  /**
   * @brief Sets the Attribute Matrix for the data assigned to the vertex coordinates
   * @param attributeMatrix
   */
  void setVertexAttributeMatrix(const AttributeMatrix& attributeMatrix);

  /**
   * @brief validates that linkages between shared node lists and their associated Attribute Matrix is correct.
   * @return A Result<> object possibly with error code and message.
   */
  Result<> validate() const override;

protected:
  /**
   * @brief Constructs an INodeGeometry0D with the specified name.
   * @param dataStructure The DataStructure this geometry belongs to
   * @param name The name for this geometry
   * @param unitDimension Topological dimension of the primary element
   */
  INodeGeometry0D(DataStructure& dataStructure, std::string name, UnitDimension unitDimension = UnitDimension::Vertex);

  /**
   * @brief Constructs an INodeGeometry0D with the specified name and import ID.
   * @param dataStructure The DataStructure this geometry belongs to
   * @param name The name for this geometry
   * @param importId The ID to use for this imported object
   * @param unitDimension Topological dimension of the primary element
   */
  INodeGeometry0D(DataStructure& dataStructure, std::string name, IdType importId, UnitDimension unitDimension = UnitDimension::Vertex);

  /**
   * @brief Updates the array IDs. Should only be called by DataObject::checkUpdatedIds.
   * @param updatedIdsMap
   */
  void checkUpdatedIdsImpl(const std::unordered_map<DataObject::IdType, DataObject::IdType>& updatedIdsMap) override;

  /* ***************************************************************************
   * These variables are the Ids of the arrays from the DataStructure object.
   */
  /**
   * @brief Copies the members INodeGeometry0D declares into a geometry copy.
   *
   * Chains to IGeometry::copyMembersInto so that a copy performed at any level of the hierarchy
   * reproduces every inherited member exactly once.
   *
   * @param copy Geometry copy to populate
   * @param copyPath Path of the geometry copy
   * @param mode How to copy arrays owned outside the geometry.
   */
  void copyMembersInto(INodeGeometry0D& copy, const DataPath& copyPath, CopyMode mode);

private:
  std::optional<IdType> m_VertexDataArrayId;
  std::optional<IdType> m_VertexAttributeMatrixId;

  /**
   * @brief Helper function that returns whether or not this geometry is in a plane
   * Returns empty if the vertex list or data store does not exist.
   * @param dimensionIndex The dimensional index to check for equality.
   * YZ plane --> dimensionIndex = 0
   * XZ plane --> dimensionIndex = 1
   * XY plane --> dimensionIndex = 2
   * @return
   */
  Result<bool> isPlane(usize dimensionIndex) const;
};
} // namespace nx::core
