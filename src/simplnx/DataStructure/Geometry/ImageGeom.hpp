#pragma once

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/BoundingBox.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/simplnx_export.hpp"

#include <map>
#include <vector>

namespace nx::core
{
/**
 * @class ImageGeom
 * @brief Represents a regular 3D grid geometry with uniform spacing in each dimension.
 * Stores origin, spacing, and dimensions to define a structured image-like grid of cells.
 */
class SIMPLNX_EXPORT ImageGeom : public IGridGeometry
{
public:
  friend class DataStructure;

  static constexpr StringLiteralType k_TypeName = "ImageGeom";

  static constexpr int32 k_InvalidSpacing = -1556;
  static constexpr int32 k_InvalidOrigin = -1557;

  /**
   * @brief Checks that spacing is finite and greater than zero on each axis.
   * @param spacing Spacing in X, Y, Z order.
   * @return Success or error -1556 with the first invalid axis and value.
   */
  [[nodiscard]] static Result<> ValidateSpacing(const FloatVec3Type& spacing);

  /**
   * @brief Checks that the origin is finite on each axis.
   * @param origin Origin coordinates in X, Y, Z order.
   * @return Success or error -1557 with the first invalid axis and value.
   */
  [[nodiscard]] static Result<> ValidateOrigin(const FloatVec3Type& origin);

  enum class ErrorType : EnumType
  {
    XOutOfBoundsLow = 0,
    XOutOfBoundsHigh = 1,
    YOutOfBoundsLow = 2,
    YOutOfBoundsHigh = 3,
    ZOutOfBoundsLow = 4,
    ZOutOfBoundsHigh = 5,
    IndexOutOfBounds = 6,
    NoError = 7
  };

  /**
   * @brief Creates a new ImageGeom object and adds it to the provided DataStructure.
   * @param dataStructure The DataStructure to which the ImageGeom will be added
   * @param name The name of the ImageGeom object
   * @param parentId Optional parent ID for hierarchical organization within the DataStructure
   * @return Pointer to the newly created ImageGeom object, or nullptr if creation failed
   */
  static ImageGeom* Create(DataStructure& dataStructure, std::string name, const std::optional<IdType>& parentId = {});

  /**
   * @brief Imports an existing ImageGeom object into the provided DataStructure with a specified ID.
   * @param dataStructure The DataStructure to which the ImageGeom will be imported
   * @param name The name of the ImageGeom object
   * @param importId The ID to assign to the imported ImageGeom
   * @param parentId Optional parent ID for hierarchical organization within the DataStructure
   * @return Pointer to the imported ImageGeom object, or nullptr if import failed
   */
  static ImageGeom* Import(DataStructure& dataStructure, std::string name, IdType importId, const std::optional<IdType>& parentId = {});

  ~ImageGeom() noexcept override = default;

  /**
   * @brief Copy constructor creates a new ImageGeom as a copy of another.
   * @param other The ImageGeom object to copy from
   */
  ImageGeom(const ImageGeom& other) = default;

  /**
   * @brief Move constructor transfers ownership from another ImageGeom.
   * @param other The ImageGeom object to move from
   */
  ImageGeom(ImageGeom&& other) noexcept = default;

  ImageGeom& operator=(const ImageGeom&) = delete;
  ImageGeom& operator=(ImageGeom&&) noexcept = delete;

  /**
   * @brief Returns the type of geometry.
   * @return The geometry type enumeration value for ImageGeom
   */
  IGeometry::Type getGeomType() const override;

  /**
   * @brief Returns an enumeration of the class or subclass. Used for quick comparison or type deduction
   * @return The DataObject type enumeration value for this object
   */
  DataObject::Type getDataObjectType() const override;

  /**
   * @brief Returns an enumeration of the class or subclass GroupType. Used for quick comparison or type deduction
   * @return The GroupType enumeration value for this geometry
   */
  GroupType getGroupType() const override;

  /**
   * @brief Returns typename of the DataObject as a std::string.
   * @return String representation of the DataObject type name
   */
  std::string getTypeName() const override;

  /**
   * @brief Creates a shallow copy of this ImageGeom object.
   * @return Pointer to the shallow copy DataObject
   */
  DataObject* shallowCopy() override;

  /**
   * @brief Creates a deep copy of this ImageGeom object at the specified path.
   * @param copyPath The DataPath where the deep copy will be placed
   * @param mode How to copy array values in this object and its descendants.
   * @return Shared pointer to the deep copy DataObject
   */
  std::shared_ptr<DataObject> deepCopy(const DataPath& copyPath, CopyMode mode) override;

  /**
   * @brief Gets the spacing (resolution) of the image geometry in X, Y, and Z dimensions.
   * @return FloatVec3 containing the spacing values for each dimension
   */
  FloatVec3Type getSpacing() const;

  /**
   * @brief Sets the spacing (resolution) of the image geometry in X, Y, and Z dimensions.
   * @param spacing Vector containing the spacing values for each dimension
   * @return Success or error -1556 if spacing is nonfinite or not greater than zero. The geometry is unchanged on error.
   */
  [[nodiscard]] Result<> setSpacing(const FloatVec3Type& spacing);

  /**
   * @brief Sets the spacing (resolution) of the image geometry using individual components.
   * @param x Spacing in the X dimension
   * @param y Spacing in the Y dimension
   * @param z Spacing in the Z dimension
   * @return Success or error -1556 if spacing is nonfinite or not greater than zero. The geometry is unchanged on error.
   */
  [[nodiscard]] Result<> setSpacing(float32 x, float32 y, float32 z);

  /**
   * @brief Gets the origin (lower-left corner) of the image geometry in 3D space.
   * @return FloatVec3 containing the origin coordinates for each dimension
   */
  FloatVec3Type getOrigin() const;

  /**
   * @brief Sets the origin (lower-left corner) of the image geometry in 3D space.
   * @param origin Vector containing the origin coordinates for each dimension
   * @return Success or error -1557 if the origin is nonfinite. The geometry is unchanged on error.
   */
  [[nodiscard]] Result<> setOrigin(const FloatVec3Type& origin);

  /**
   * @brief Sets the origin (lower-left corner) of the image geometry using individual components.
   * @param x Origin coordinate in the X dimension
   * @param y Origin coordinate in the Y dimension
   * @param z Origin coordinate in the Z dimension
   * @return Success or error -1557 if the origin is nonfinite. The geometry is unchanged on error.
   */
  [[nodiscard]] Result<> setOrigin(float32 x, float32 y, float32 z);

  /**
   * @brief Calculates and returns the 3D bounding box of the image geometry using 32-bit floats.
   * @return BoundingBox3D<float32> representing the spatial extent of the geometry
   */
  BoundingBox3DType<float32> getBoundingBoxf() const;

  /**
   * @brief Calculates and returns the 3D bounding box of the image geometry using 64-bit floats.
   * @return BoundingBox3D<float64> representing the spatial extent of the geometry
   */
  BoundingBox3DType<float64> getBoundingBox() const;

  /**
   * @brief Calculates the total number of cells in the image geometry.
   * @return Total number of cells (product of X, Y, and Z dimensions)
   */
  usize getNumberOfCells() const override;

  /**
   * @brief Fills the element sizes array with the product of the three spacing values.
   * The product includes the spacing on axes with only one cell.
   * @param recalculate Whether to refill an existing element sizes array.
   * @return Success or error -1532 if the element sizes array cannot be created.
   */
  Result<> findElementSizes(bool recalculate) override;

  /**
   * @brief Calculates the measure of one cell: the product of the spacings of the active axes.
   *
   * The measure is the cell volume for a 3D image, the cell area for a 2D image, and the cell length for a 1D image.
   * The spacing of an axis with only one cell is ignored. Use findElementSizes() for the 3D cell volume of every grid.
   * The function stores nothing and does not use the element sizes array.
   * @return Measure of one cell, or 1.0 (the empty product) when no axis is active.
   */
  float64 getCellMeasure() const;

  /**
   * @brief Returns the parametric center of the image geometry.
   * @return Vec3<float64> representing the parametric center coordinates
   */
  Vec3<float64> getParametricCenter() const override;

  /**
   * @brief Calculates shape functions at the given parametric coordinates.
   * @param pCoords The parametric coordinates where shape functions are evaluated
   * @param shape Output array to store the calculated shape function values
   */
  void getShapeFunctions(const Vec3<float64>& pCoords, float64* shape) const override;

  /**
   * @brief Determines the dimensionality of the geometry and returns either 1, 2, or 3.
   * Example 1: If this image geometry has dimensions 100 x 100 x 100, this method would return a dimensionality of 3.
   * Example 2: If this image geometry has dimensions 100 x 100 x 1, this method would return a dimensionality of 2.
   * Example 3: If this image geometry has dimensions 1 x 1 x 100, this method would return a dimensionality of 1.
   * Example 4: If this image geometry has dimensions 1 x 1 x 1, this method would return a dimensionality of 1.
   * @return The effective dimensionality (1, 2, or 3) based on non-singular dimensions
   */
  usize getDimensionality() const;

  /**
   * @brief Returns the dimensions of the image geometry in the order of X, Y, Z.
   * @return SizeVec3 containing the number of cells in each dimension [X, Y, Z]
   */
  SizeVec3Type getDimensions() const override;

  /**
   * @brief Sets the dimensions of the Image Geometry. Ordering is X (Fastest), then Y, then Z (Slowest). These values
   * become important when calculating things like an index based off of the Dimension values.
   * @param dims Vector containing the number of cells in each dimension [X, Y, Z]
   */
  void setDimensions(const SizeVec3Type& dims) override;

  /**
   * @brief Returns the number of cells in the X dimension.
   * @return Number of cells along the X axis
   */
  usize getNumXCells() const override;

  /**
   * @brief Returns the number of cells in the Y dimension.
   * @return Number of cells along the Y axis
   */
  usize getNumYCells() const override;

  /**
   * @brief Returns the number of cells in the Z dimension.
   * @return Number of cells along the Z axis
   */
  usize getNumZCells() const override;

  /**
   * @brief Gets the planar coordinates at the specified cell indices using 32-bit floats.
   * @param idx Array of 3 indices [x, y, z] specifying the cell location
   * @return Vec3<float32> representing the planar coordinates
   */
  Vec3<float32> getPlaneCoordsf(usize idx[3]) const override;

  /**
   * @brief Gets the planar coordinates at the specified cell indices using 32-bit floats.
   * @param x Cell index in the X dimension
   * @param y Cell index in the Y dimension
   * @param z Cell index in the Z dimension
   * @return Vec3<float32> representing the planar coordinates
   */
  Vec3<float32> getPlaneCoordsf(usize x, usize y, usize z) const override;

  /**
   * @brief Gets the planar coordinates for a flat cell index using 32-bit floats.
   * @param idx Flat (linearized) cell index
   * @return Vec3<float32> representing the planar coordinates
   */
  Vec3<float32> getPlaneCoordsf(usize idx) const override;

  /**
   * @brief Gets the planar coordinates at the specified cell indices using 64-bit floats.
   * @param idx Array of 3 indices [x, y, z] specifying the cell location
   * @return Vec3<float64> representing the planar coordinates
   */
  Vec3<float64> getPlaneCoords(usize idx[3]) const override;

  /**
   * @brief Gets the planar coordinates at the specified cell indices using 64-bit floats.
   * @param x Cell index in the X dimension
   * @param y Cell index in the Y dimension
   * @param z Cell index in the Z dimension
   * @return Vec3<float64> representing the planar coordinates
   */
  Vec3<float64> getPlaneCoords(usize x, usize y, usize z) const override;

  /**
   * @brief Gets the planar coordinates for a flat cell index using 64-bit floats.
   * @param idx Flat (linearized) cell index
   * @return Vec3<float64> representing the planar coordinates
   */
  Vec3<float64> getPlaneCoords(usize idx) const override;

  /**
   * @brief Gets the cell center coordinates at the specified cell indices using 32-bit floats.
   * @param idx Array of 3 indices [x, y, z] specifying the cell location
   * @return Vec3<float32> representing the cell center coordinates
   */
  Vec3<float32> getCoordsf(usize idx[3]) const override;

  /**
   * @brief Gets the cell center coordinates at the specified cell indices using 32-bit floats.
   * @param x Cell index in the X dimension
   * @param y Cell index in the Y dimension
   * @param z Cell index in the Z dimension
   * @return Vec3<float32> representing the cell center coordinates
   */
  Vec3<float32> getCoordsf(usize x, usize y, usize z) const override;

  /**
   * @brief Gets the cell center coordinates for a flat cell index using 32-bit floats.
   * @param idx Flat (linearized) cell index
   * @return Vec3<float32> representing the cell center coordinates
   */
  Vec3<float32> getCoordsf(usize idx) const override;

  /**
   * @brief Gets the cell center coordinates at the specified cell indices using 64-bit floats.
   * @param idx Array of 3 indices [x, y, z] specifying the cell location
   * @return Vec3<float64> representing the cell center coordinates
   */
  Vec3<float64> getCoords(usize idx[3]) const override;

  /**
   * @brief Gets the cell center coordinates at the specified cell indices using 64-bit floats.
   * @param x Cell index in the X dimension
   * @param y Cell index in the Y dimension
   * @param z Cell index in the Z dimension
   * @return Vec3<float64> representing the cell center coordinates
   */
  Vec3<float64> getCoords(usize x, usize y, usize z) const override;

  /**
   * @brief Gets the cell center coordinates for a flat cell index using 64-bit floats.
   * @param idx Flat (linearized) cell index
   * @return Vec3<float64> representing the cell center coordinates
   */
  Vec3<float64> getCoords(usize idx) const override;

  /**
   * @brief Computes the flat cell index from 3D coordinates using 32-bit floats.
   * @param xCoord X coordinate in physical space
   * @param yCoord Y coordinate in physical space
   * @param zCoord Z coordinate in physical space
   * @return Optional flat cell index if coordinates are within bounds, std::nullopt otherwise
   */
  std::optional<usize> getIndex(float32 xCoord, float32 yCoord, float32 zCoord) const override;

  /**
   * @brief Computes the flat cell index from 3D coordinates using 64-bit floats.
   * @param xCoord X coordinate in physical space
   * @param yCoord Y coordinate in physical space
   * @param zCoord Z coordinate in physical space
   * @return Optional flat cell index if coordinates are within bounds, std::nullopt otherwise
   */
  std::optional<usize> getIndex(float64 xCoord, float64 yCoord, float64 zCoord) const override;

  /**
   * @brief Computes the 3D cell index from physical coordinates.
   * @param coords Physical coordinates as a Vec3
   * @param index Output parameter to store the computed 3D cell indices [x, y, z]
   * @return ErrorType indicating success or the type of out-of-bounds error if any
   */
  ErrorType computeCellIndex(const Vec3<float32>& coords, SizeVec3Type& index) const;

protected:
  /**
   * @brief Protected constructor for creating an ImageGeom with a generated ID.
   * @param dataStructure The DataStructure that will own this ImageGeom
   * @param name The name of the ImageGeom object
   */
  ImageGeom(DataStructure& dataStructure, std::string name);

  /**
   * @brief Protected constructor for creating an ImageGeom with a specified import ID.
   * @param dataStructure The DataStructure that will own this ImageGeom
   * @param name The name of the ImageGeom object
   * @param importId The ID to assign to this ImageGeom
   */
  ImageGeom(DataStructure& dataStructure, std::string name, IdType importId);

private:
  FloatVec3Type m_Spacing = {1.0f, 1.0f, 1.0f};
  FloatVec3Type m_Origin = {0.0f, 0.0f, 0.0f};
  SizeVec3Type m_Dimensions;
};
} // namespace nx::core
