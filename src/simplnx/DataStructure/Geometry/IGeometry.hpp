#pragma once

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/DynamicListArray.hpp"

namespace nx::core
{
class SIMPLNX_EXPORT IGeometry : public BaseGroup
{
public:
  friend class DataStructure;

  using MeshIndexType = uint64;
  using MeshIndexArrayType = DataArray<MeshIndexType>;
  using SharedVertexListType = Float32ArrayType;
  using SharedEdgeListType = MeshIndexArrayType;
  using SharedFaceListType = MeshIndexArrayType;
  using SharedTriListType = MeshIndexArrayType;
  using SharedQuadListType = MeshIndexArrayType;
  using SharedTetListType = MeshIndexArrayType;
  using SharedHexListType = MeshIndexArrayType;
  using ElementDynamicListType = DynamicListArray<uint16, MeshIndexType>;

  static constexpr StringLiteralType k_VoxelSizes = "Voxel Sizes";
  static constexpr StringLiteralType k_TypeName = "IGeometry";

  /* We are leveraging the bounded nature of the following enum to expedite processing
   *
   * Steps for modification:
   * Tack new Type on the end of enum
   * Specify it's underlying value explicitly (increment of one from previous highest value)
   * Add the new typename to k_GeomTypeStrings
   *
   * DO NOT REORDER */
  enum class Type : uint32
  {
    Image = 0u,
    RectGrid = 1u,
    Vertex = 2u,
    Edge = 3u,
    Triangle = 4u,
    Quad = 5u,
    Tetrahedral = 6u,
    Hexahedral = 7u
  };

  static constexpr std::array<StringLiteralType, 8> k_GeomTypeStrings = {"Image", "RectGrid", "Vertex", "Edge", "Triangle", "Quad", "Tetrahedral", "Hexahedral"};

  enum class LengthUnit : EnumType
  {
    Yoctometer = 0,
    Zeptometer = 1,
    Attometer = 2,
    Femtometer = 3,
    Picometer = 4,
    Nanometer = 5,
    Micrometer = 6,
    Millimeter = 7,
    Centimeter = 8,
    Decimeter = 9,
    Meter = 10,
    Decameter = 11,
    Hectometer = 12,
    Kilometer = 13,
    Megameter = 14,
    Gigameter = 15,
    Terameter = 16,
    Petameter = 17,
    Exameter = 18,
    Zettameter = 19,
    Yottameter = 20,
    Angstrom = 21,
    Mil = 22,
    Inch = 23,
    Foot = 24,
    Mile = 25,
    Fathom = 26,
    Unspecified = 100U,
    Unknown = 101U
  };

  IGeometry() = delete;

  IGeometry(const IGeometry&) = default;
  IGeometry(IGeometry&&) noexcept = default;

  IGeometry& operator=(const IGeometry&) = delete;
  IGeometry& operator=(IGeometry&&) noexcept = delete;

  ~IGeometry() noexcept override = default;

  /**
   * @brief Returns the type of geometry.
   * @return
   */
  virtual IGeometry::Type getGeomType() const = 0;

  /**
   * @brief Returns the number of Cells (NOT POINTS) of a Geometry
   * @return usize
   */
  virtual usize getNumberOfCells() const = 0;

  /**
   * @brief Pure-Virtual intended to calculate the sizes of each element
   * in the geometry and store it in a new or existing array in the datastructure
   * @param recalculate This will allow for skipping execution when an Element Sizes
   * Array exists and recalculate is `false`
   * @return Result<>
   */
  virtual Result<> findElementSizes(bool recalculate) = 0;

  /**
   * @brief Returns a pointer to the array containing element sizes.
   * @return const Float32Array* Pointer to the element sizes array, or nullptr if not available
   */
  const Float32ArrayType* getElementSizes() const;

  /**
   * @brief Returns the optional ID of the element sizes array.
   * @return OptionalId The ID of the element sizes array if it exists
   */
  OptionalIdType getElementSizesId() const;

  /**
   * @brief Sets the ID of the element sizes array.
   * @param sizesId The ID of the element sizes array
   */
  void setElementSizesId(const OptionalIdType& sizesId);

  /**
   * @brief Deletes the element sizes array from the geometry.
   */
  void deleteElementSizes();

  /**
   * @brief Returns the parametric center of the geometry element.
   * @return Vec3<float64> The parametric center coordinates
   */
  virtual Vec3<float64> getParametricCenter() const = 0;

  /**
   * @brief Calculates shape functions at the given parametric coordinates.
   * @param pCoords The parametric coordinates
   * @param shape Output array to store the calculated shape function values
   */
  virtual void getShapeFunctions(const Vec3<float64>& pCoords, float64* shape) const = 0;

  /**
   * @brief Returns the topological dimension of the geometry's primary element.
   * The geometry type fixes this value at construction. Vertices are 0D, edges are 1D,
   * faces are 2D, and cells are 3D. Image and rectilinear grids use cells even for a single slice.
   * @return 0 for vertices, 1 for edges, 2 for faces, 3 for cells.
   */
  uint32 getUnitDimensionality() const;

  /**
   * @brief Returns the dimension of the coordinate space. All geometries use XYZ coordinates.
   * @return 3, including for planar meshes and single-slice images.
   * @see getUnitDimensionality() for the dimension of an element.
   */
  uint32 getSpatialDimensionality() const;

  /**
   * @brief Converts a set of geometry types to a set of their string representations.
   * @param geomTypes Set of geometry types to convert
   * @return std::set<std::string> Set of geometry type strings
   */
  static std::set<std::string> StringListFromGeometryType(const std::set<Type>& geomTypes);

  /**
   * @brief Returns a set of all available geometry types.
   * @return const std::set<Type>& Reference to the set of all geometry types
   */
  static const std::set<Type>& GetAllGeomTypes();

  /**
   * @brief Returns a vector of all available length unit strings.
   * @return const std::vector<std::string>& Reference to the vector of length unit strings
   */
  static const std::vector<std::string>& GetAllLengthUnitStrings();

  /**
   * @brief Maps a saved choice index in GetAllLengthUnitStrings() to its geometry length unit.
   * @param index Zero-based position in the length unit choices.
   * @return The corresponding unit, or Unknown for an unrecognized index.
   */
  static LengthUnit GetLengthUnitFromChoiceIndex(uint64 index);

  /**
   * @brief Returns the length units used by the geometry.
   * @return LengthUnit
   */
  LengthUnit getUnits() const;

  /**
   * @brief Sets the length units used by the geometry.
   * @param units
   */
  void setUnits(LengthUnit units);

  /**
   * @brief Converts a geometry type to its string representation.
   * @param geomType The geometry type to convert
   * @return std::string The string representation of the geometry type
   */
  static std::string GeomTypeToString(Type geomType);

  /**
   * @brief Converts a length unit enum to its string representation.
   * @param unit The length unit to convert
   * @return std::string The string representation of the length unit
   */
  static std::string LengthUnitToString(LengthUnit unit);

  /**
   * @brief validates that linkages between shared node lists and their associated Attribute Matrix is correct.
   * @return A Result<> object possibly with error code and message.
   */
  virtual Result<> validate() const = 0;

protected:
  /**
   * @brief Identifies the primary element of a geometry by its topological dimension.
   * Each level of the node geometry hierarchy forwards the dimension of the most derived type.
   */
  enum class UnitDimension : uint32
  {
    Vertex = 0,
    Edge = 1,
    Face = 2,
    Cell = 3
  };

  /**
   * @brief Constructs an IGeometry with the specified name.
   * @param dataStructure The DataStructure this geometry belongs to
   * @param name The name for this geometry
   * @param unitDimension Topological dimension of the primary element
   */
  IGeometry(DataStructure& dataStructure, std::string name, UnitDimension unitDimension);

  /**
   * @brief Constructs an IGeometry with the specified name and import ID.
   * @param dataStructure The DataStructure this geometry belongs to
   * @param name The name for this geometry
   * @param importId The ID to use for this imported object
   * @param unitDimension Topological dimension of the primary element
   */
  IGeometry(DataStructure& dataStructure, std::string name, IdType importId, UnitDimension unitDimension);

  /**
   * @brief Updates the array IDs. Should only be called by DataObject::checkUpdatedIds.
   * @param updatedIdsMap
   */
  void checkUpdatedIdsImpl(const std::unordered_map<DataObject::IdType, DataObject::IdType>& updatedIdsMap) override;

  /**
   * @brief Reproduces an owned child object beneath a geometry copy and returns the copy's identifier.
   *
   * A geometry's deepCopy() first deep-copies its data map, which already reproduces every child the
   * geometry is the parent of. For those children this only resolves the identifier of the copy that
   * already exists; children owned elsewhere in the DataStructure are deep-copied under copyPath here.
   *
   * @param copyPath Path of the geometry copy being populated
   * @param child Child of this geometry to reproduce; nullptr when the geometry does not have one
   * @param mode How to copy a child owned outside the geometry.
   * @return Identifier of the child beneath copyPath, or std::nullopt when child is nullptr
   */
  std::optional<IdType> deepCopyOwnedChild(const DataPath& copyPath, DataObject* child, CopyMode mode);

  /**
   * @brief Returns the identifier of an optional child array that the data map copy already produced.
   *
   * Used for the derived arrays a geometry references but does not create while copying: element
   * sizes, element neighbors, elements containing a vertex, centroids, and the unshared element lists.
   *
   * @tparam T Type the child array is expected to have
   * @param copyPath Path of the geometry copy being populated
   * @param childName Name of the child beneath copyPath
   * @return Identifier of the child, or std::nullopt when it is absent or has another type
   */
  template <class T>
  std::optional<IdType> adoptCopiedChild(const DataPath& copyPath, const std::string& childName)
  {
    const auto* childCopyPtr = getDataStructureRef().template getDataAs<T>(copyPath.createChildPath(childName));
    if(childCopyPtr == nullptr)
    {
      return {};
    }
    return childCopyPtr->getId();
  }

  /**
   * @brief Copies the length unit and resolves the copied element sizes.
   *
   * Each deepCopy() implementation calls its base class's copyMembersInto() to copy inherited
   * data. The destination constructor has already established both dimensionalities.
   *
   * @param copy Geometry copy to populate
   * @param copyPath Path of the geometry copy
   */
  void copyMembersInto(IGeometry& copy, const DataPath& copyPath);

private:
  std::optional<IdType> m_ElementSizesId;

  LengthUnit m_Units = LengthUnit::Meter;
  const UnitDimension m_UnitDimensionality;
  const uint32 m_SpatialDimensionality = 3;
};
} // namespace nx::core
