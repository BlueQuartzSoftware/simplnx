#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"

#include <nonstd/span.hpp>

#include <atomic>
#include <vector>

namespace nx::core
{
class ITemporaryRecordStore;
}

namespace nx::core::meshing_utilities
{
namespace detail
{
/**
 * @brief Reads requested XYZ tuples through caller-owned bounded buffers.
 * @param vertices Supplies three-component coordinates.
 * @param indexes Specifies vertex tuples in the required output order.
 * @param order Supplies one permutation element per request.
 * @param gathered Receives three coordinates per request, in the original order.
 * @param page Supplies a nonempty whole-XYZ read page when requests exist.
 * @return Shape, index, capacity, or read error, or success with backend warnings.
 * @note Sorts only read requests. The caller owns admission and cancellation checkpoints.
 */
SIMPLNX_EXPORT Result<> GatherVertexCoordinates(const Float32AbstractDataStoreType& vertices, nonstd::span<const IGeometry::MeshIndexType> indexes, nonstd::span<usize> order,
                                                nonstd::span<float32> gathered, nonstd::span<float32> page);

/**
 * @brief Reads temporary XYZ records through caller-owned bounded buffers.
 * @param vertices Supplies records of three float32 coordinates each.
 * @param indexes Specifies vertex records in the required output order.
 * @param order Supplies one permutation element per request.
 * @param gathered Receives three coordinates per request, in the original order.
 * @param page Supplies a whole-XYZ read page within the provider batch limit; nonempty when requests exist.
 * @return Record shape, index, capacity, or read error, or success with backend warnings.
 * @note Sorts only read requests. The caller owns admission and cancellation checkpoints.
 */
SIMPLNX_EXPORT Result<> GatherVertexCoordinates(const ITemporaryRecordStore& vertices, nonstd::span<const IGeometry::MeshIndexType> indexes, nonstd::span<usize> order, nonstd::span<float32> gathered,
                                                nonstd::span<float32> page);
} // namespace detail

enum SIMPLNX_EXPORT AxialAlignment : uint8
{
  X = 0,
  Y = 1,
  Z = 2
};

struct SIMPLNX_EXPORT SortedVerticesList
{
  AxialAlignment axis;
  std::vector<IGeometry::MeshIndexType> ordering;
};

/**
 * @brief Sorts vertex indices along the axis of greatest bounding-box extent, then the next two axes cyclically, then input index.
 * NaNs follow numbers on each axis. When two axes have the same extent, the first of them (X before Y before Z) is the primary axis.
 * @param geom Input mesh. The function does not modify the mesh.
 * @param shouldCancel Stops the sort. The order of the returned indices is then unspecified.
 * @return Sorted indices and the primary axis they were sorted on.
 */
SIMPLNX_EXPORT SortedVerticesList OrderSharedVertices(const INodeGeometry0D& geom, const std::atomic_bool& shouldCancel);

/**
 * @brief Sorts indices by the given axis, the next two axes cyclically, then input index. NaNs follow numbers on each axis.
 * @param axis Primary sort axis.
 * @param vertexList Input coordinates. The function does not modify the coordinates.
 * @param shouldCancel Skips sorting if cancellation is already requested. A store that is not an in-memory DataStore
 * is sorted serially, and that sort also stops soon after a later cancel request. The order of the returned indices is then unspecified.
 * @return Sorted vertex indices.
 */
SIMPLNX_EXPORT std::vector<IGeometry::MeshIndexType> OrderSharedVerticesAlongAxis(nx::core::meshing_utilities::AxialAlignment axis, const INodeGeometry0D::SharedVertexListType::StoreType& vertexList,
                                                                                  const std::atomic_bool& shouldCancel);

/**
 * @brief Finds adjacent vertices with exactly equal coordinates. Signed zeros are equal; NaNs are never equal.
 * @param verts Input coordinates.
 * @param sortedVertices Indices sorted by OrderSharedVertices or OrderSharedVerticesAlongAxis, without cancellation.
 * @return True if any two vertices have exactly equal X, Y, and Z coordinates.
 */
SIMPLNX_EXPORT bool HasDuplicateVertices(const IGeometry::SharedVertexListType::StoreType& verts, const SortedVerticesList& sortedVertices);
} // namespace nx::core::meshing_utilities
