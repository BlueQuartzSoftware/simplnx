#include "M3CSurfaceMeshing.hpp"

#include "SimplnxCore/Filters/Algorithms/TupleTransfer.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/IO/Generic/ITemporaryRecordStore.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/BoundedRecordPageCache.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/InMemoryTemporaryRecordStore.hpp"
#include "simplnx/Utilities/Meshing/TriangleUtilities.hpp"

#include <fmt/format.h>

#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ProgressEstimator.hpp"
#include <algorithm>
#include <array>
#include <atomic>

#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace nx::core;

// The M3C core closely follows legacy DREAM3D M3CEntireVolume. Its flat,
// 1-based arrays preserve legacy topology and output ordering.
namespace
{
/**
 * @brief Converts a triangle side's spin to the FaceLabels value that QuickSurfaceMesh and SurfaceNets use.
 * @param spin Spin on one side of the triangle.
 * @param maxGrainId Spin that stands for the reserved Feature ID 0.
 * @return -1 for a negative ghost spin, 0 for maxGrainId, and the spin itself otherwise.
 */
int32 ToFaceLabel(int32 spin, int32 maxGrainId)
{
  if(spin < 0)
  {
    return -1;
  }
  return spin == maxGrainId ? 0 : spin;
}

/**
 * @class TemporaryRecordVector
 * @brief Fixed-record scratch vector with a bounded typed page cache.
 * @tparam T Specifies the fixed scratch-record type.
 *
 * Candidate nodes, cube offsets, and triangle metadata use this wrapper. A
 * genuine OOC dispatch cannot fall back to resident scratch.
 */
template <typename T>
class TemporaryRecordVector
{
public:
  /**
   * @brief Creates the record store and its bounded typed cache.
   * @param recordCount Specifies initial fixed-record count.
   * @param requireExternalStore Prevents resident fallback during genuine OOC.
   * @param shouldCancel Stops before storage allocation when true.
   * @param recordsPerPage Specifies records per backing-store request.
   * @param cachePages Specifies maximum resident pages.
   * @return Initialized record vector, or a provider/allocation error.
   */
  static Result<TemporaryRecordVector> Create(uint64 recordCount, bool requireExternalStore, const std::atomic_bool& shouldCancel, uint64 recordsPerPage = 4096, usize cachePages = 8)
  {
    if(recordCount > 0 && shouldCancel)
    {
      return MakeErrorResult<TemporaryRecordVector>(-90540, "M3C temporary-record vector creation was cancelled.");
    }
    if(recordsPerPage == 0 || cachePages == 0 || recordsPerPage > std::numeric_limits<uint64>::max() / sizeof(T))
    {
      return MakeErrorResult<TemporaryRecordVector>(-90541, "M3C temporary-record vector configuration is invalid.");
    }

    TemporaryRecordStoreConfig config;
    config.record_size = sizeof(T);
    config.max_records_per_batch = recordsPerPage;
    config.initial_record_count = recordCount;
    auto storeResult = data_store_utilities::GetIOCollection().createTemporaryRecordStore(config);

    std::unique_ptr<ITemporaryRecordStore> store;
    if(storeResult.valid())
    {
      store = std::move(storeResult.value());
    }
    else if(!requireExternalStore)
    {
      auto fallbackResult = InMemoryTemporaryRecordStore::Create(config);
      if(fallbackResult.invalid())
      {
        return ConvertInvalidResult<TemporaryRecordVector>(std::move(fallbackResult));
      }
      store = std::move(fallbackResult.value());
    }
    else
    {
      return ConvertInvalidResult<TemporaryRecordVector>(std::move(storeResult));
    }
    if(store == nullptr)
    {
      return MakeErrorResult<TemporaryRecordVector>(-90542, "M3C temporary-record provider returned a null store.");
    }

    TemporaryRecordVector vector;
    vector.m_Store = std::move(store);
    try
    {
      vector.m_Cache = std::make_unique<BoundedRecordPageCache<T>>(*vector.m_Store, recordsPerPage, cachePages);
    } catch(const std::bad_alloc&)
    {
      return MakeErrorResult<TemporaryRecordVector>(-90543, "M3C temporary-record vector could not allocate its bounded page cache.");
    }
    return {std::move(vector)};
  }

  TemporaryRecordVector() = default;
  ~TemporaryRecordVector() noexcept = default;
  TemporaryRecordVector(const TemporaryRecordVector&) = delete;
  TemporaryRecordVector(TemporaryRecordVector&&) noexcept = default;
  TemporaryRecordVector& operator=(const TemporaryRecordVector&) = delete;
  TemporaryRecordVector& operator=(TemporaryRecordVector&&) noexcept = default;

  /**
   * @brief Returns the owned byte-record store.
   * @return Store used for bulk operations.
   */
  ITemporaryRecordStore& store() noexcept
  {
    return *m_Store;
  }

  /**
   * @brief Returns the owned typed page cache.
   * @return Cache used for localized random access.
   */
  BoundedRecordPageCache<T>& cache() noexcept
  {
    return *m_Cache;
  }

  /**
   * @brief Writes dirty pages before the next algorithm phase.
   * @param shouldCancel Stops cache flushing when true.
   * @return Error from cache flushing, or success.
   */
  Result<> flush(const std::atomic_bool& shouldCancel)
  {
    return m_Cache->flush(shouldCancel);
  }

private:
  std::unique_ptr<ITemporaryRecordStore> m_Store;
  std::unique_ptr<BoundedRecordPageCache<T>> m_Cache;
};

/**
 * @struct M3CCandidateNodeRecord
 * @brief External scratch record for one possible M3C node.
 * @p type records whether/how the candidate is used; @p pruneReferences records
 * whether dropped or surviving triangles reference it; @p compactId is assigned
 * after counting all live candidates so output vertices can be written densely.
 */
struct M3CCandidateNodeRecord
{
  int8 type = 0;
  uint8 prune_references = 0;
  std::array<std::byte, 6> padding{};
  uint64 compact_id = 0;
};
static_assert(std::is_trivially_copyable_v<M3CCandidateNodeRecord>);

// A SiteId indexes the padded Feature Id grid. The 64-bit type prevents overflow
// when a large grid derives seven candidate-node IDs from each site.
using SiteIdType = int64;
constexpr int32 k_FeatureIdUpperBound = -5351;
constexpr int32 k_FeatureTransferOutOfRange = -62073;

// This sentinel marks candidate slots that are not real mesh nodes.
constexpr uint32 k_UnusedNodeId = std::numeric_limits<uint32>::max();

constexpr int32 k_NumNeigh = 26;

// --- M3C working structs (mirror SIMPL/Geometry/MeshStructs.h SurfaceMesh::M3C) ---
struct Node
{
  float32 coord[3];
};
struct VoxelCoord
{
  float32 coord[3];
};
/**
 * @struct Neighbor
 * @brief Stores one-based indexes for 26 neighboring sites.
 */
struct Neighbor
{
  SiteIdType neigh_id[27]; // 1-based; index 0 unused. 64-bit: these index the FeatureId grid.
};
/**
 * @struct Face
 * @brief Stores one marching square's edges and center node.
 */
struct Face
{
  // Recompute corner sites to keep this largest working array compact. Edge IDs
  // are 32-bit mesh indexes. Face-center node IDs retain 64-bit site indexes.
  uint32 edge_id[4];
  SiteIdType f_cnode; // face-center node id, -1 if none
  uint8 n_edge;
  int8 effect; // 0 = useless square, 1 = straddles >=2 labels
};
/**
 * @struct Segment
 * @brief Stores one oriented face-edge segment and its labels.
 */
struct Segment
{
  int64 node_id[2];
  int32 n_spin[2]; // labels on left/right of the arrow
};
/**
 * @struct Triangle
 * @brief Stores one generated triangle and its adjacent labels.
 */
struct Triangle
{
  int64 node_id[3];
  int32 n_spin[2];
};

// Coordinates are pure functions of the padded site index. Compute them on
// demand to avoid full-volume coordinate arrays.
/**
 * @struct SiteCoords
 * @brief Calculates padded-grid coordinates on demand.
 */
struct SiteCoords
{
  usize file_dim0;
  usize file_dim1;
  usize file_nsp; // fileDim0 * fileDim1
  float32 res[3];
  float32 origin[3];

  /**
   * @brief Calculates one site coordinate.
   * @param site Specifies a one-based padded site index.
   * @return Coordinate in image units.
   */
  VoxelCoord operator[](int64 site) const
  {
    const usize linear = static_cast<usize>(site - 1);
    // Subtract the ghost shell so padded site (1,1,1) maps to the image origin.
    const int64 i = static_cast<int64>(linear % file_dim0) - 1;
    const int64 j = static_cast<int64>((linear / file_dim0) % file_dim1) - 1;
    const int64 k = static_cast<int64>(linear / file_nsp) - 1;
    // A site is a CELL CENTRE, not the cell's lower corner. initialize_nodes (legacy) places the 7
    // candidate nodes of a site at +half-spacing offsets, and the marching cube spans from one site
    // to its (+1,+1,+1) neighbour - so the interface between two adjacent cells falls on the plane
    // midway between their centres, which is exactly their shared face. Returning the lower corner
    // here instead shifted every vertex by half a cell, placing the mesh partly outside the volume.
    return VoxelCoord{{(static_cast<float32>(i) + 0.5f) * res[0] + origin[0], (static_cast<float32>(j) + 0.5f) * res[1] + origin[1], (static_cast<float32>(k) + 0.5f) * res[2] + origin[2]}};
  }
};

/**
 * @struct NodeCoords
 * @brief Calculates seven M3C candidate-node coordinates per site.
 */
struct NodeCoords
{
  SiteCoords sites;

  /**
   * @brief Calculates one candidate-node coordinate.
   * @param id Specifies a zero-based candidate-node index.
   * @return Edge-midpoint, face-center, or body-center coordinate.
   *
   * Each site has three positive-edge midpoints, three positive-face centers,
   * and one body center. Their order matches the legacy node layout.
   */
  Node operator[](int64 id) const
  {
    const int64 site = id / 7 + 1;
    const int32 kind = static_cast<int32>(id % 7);
    const VoxelCoord b = sites[site];
    const float32 hx = sites.res[0] / 2.0f;
    const float32 hy = sites.res[1] / 2.0f;
    const float32 hz = sites.res[2] / 2.0f;
    Node n{{b.coord[0], b.coord[1], b.coord[2]}};
    switch(kind)
    {
    case 0:
      n.coord[0] += hx;
      break;
    case 1:
      n.coord[1] += hy;
      break;
    case 2:
      n.coord[2] += hz;
      break;
    case 3:
      n.coord[0] += hx;
      n.coord[1] += hy;
      break;
    case 4:
      n.coord[0] += hx;
      n.coord[2] += hz;
      break;
    case 5:
      n.coord[1] += hy;
      n.coord[2] += hz;
      break;
    case 6:
      n.coord[0] += hx;
      n.coord[1] += hy;
      n.coord[2] += hz;
      break;
    default:
      break;
    }
    return n;
  }
};

// These 20 multi-material marching-square cases match the legacy slice and
// whole-volume algorithms. Each case contains at most four edges.
// k_EdgeTable2d maps node-slot pairs to edges. Slots 0 through 3 are edge
// midpoints, and slot 4 is the face center.
// k_NsTable2d maps each edge to the two corner labels on its sides.
// clang-format off
constexpr int32 k_EdgeTable2d[20][8] = {
    {-1, -1, -1, -1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1, -1, -1}, {0, 1, -1, -1, -1, -1, -1, -1},   {-1, -1, -1, -1, -1, -1, -1, -1},
    {0, 2, -1, -1, -1, -1, -1, -1},   {1, 2, -1, -1, -1, -1, -1, -1},   {0, 4, 2, 4, 1, 4, -1, -1},       {-1, -1, -1, -1, -1, -1, -1, -1}, {3, 0, -1, -1, -1, -1, -1, -1},
    {3, 1, -1, -1, -1, -1, -1, -1},   {3, 4, 0, 4, 1, 4, -1, -1},       {2, 3, -1, -1, -1, -1, -1, -1},   {3, 4, 0, 4, 2, 4, -1, -1},       {3, 4, 1, 4, 2, 4, -1, -1},
    {3, 0, 1, 2, -1, -1, -1, -1},     {0, 1, 2, 3, -1, -1, -1, -1},     {0, 1, 2, 3, -1, -1, -1, -1},     {3, 0, 1, 2, -1, -1, -1, -1},     {3, 4, 1, 4, 0, 4, 2, 4}};

constexpr int32 k_NsTable2d[20][8] = {
    {-1, -1, -1, -1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1, -1, -1}, {1, 0, -1, -1, -1, -1, -1, -1},   {-1, -1, -1, -1, -1, -1, -1, -1},
    {1, 0, -1, -1, -1, -1, -1, -1},   {2, 1, -1, -1, -1, -1, -1, -1},   {1, 0, 3, 2, 2, 1, -1, -1},       {-1, -1, -1, -1, -1, -1, -1, -1}, {0, 3, -1, -1, -1, -1, -1, -1},
    {0, 3, -1, -1, -1, -1, -1, -1},   {0, 3, 1, 0, 2, 1, -1, -1},       {3, 2, -1, -1, -1, -1, -1, -1},   {0, 3, 1, 0, 3, 2, -1, -1},       {0, 3, 2, 1, 3, 2, -1, -1},
    {0, 3, 2, 1, -1, -1, -1, -1},     {1, 0, 3, 2, -1, -1, -1, -1},     {1, 0, 3, 2, -1, -1, -1, -1},     {0, 3, 2, 1, -1, -1, -1, -1},     {0, 3, 2, 1, 1, 0, 3, 2}};
// clang-format on

// -----------------------------------------------------------------------------
// Copy FeatureIds into a 1-based working grid, wrapping it in a ghost shell of
// negative labels when addSurfaceLayer is true, fill voxel coordinates,
// and renumber any FeatureId==0 to maxGrainId. Returns maxGrainId (the value that
// zeros were remapped to; callers revert it on output). Transcribed from
// M3CEntireVolume::initialize_micro_from_grainIds.
// -----------------------------------------------------------------------------
// The single sentinel used for every cell of the ghost shell. Any negative value works; only the
// sign is tested. It must be the SAME for all ghost cells - see initialize_micro.
constexpr int32 k_GhostLabel = -3;

int32 InitializeMicro(bool addSurfaceLayer, const std::array<usize, 3>& dims, const std::array<usize, 3>& fileDim, const AbstractDataStore<int32>& grainIds, int32* p)
{
  int32 maxGrainId = 0;

  if(!addSurfaceLayer)
  {
    usize totalPoints = dims[0] * dims[1] * dims[2];
    for(usize i = 0; i < totalPoints; ++i)
    {
      p[i + 1] = grainIds[i];
      maxGrainId = std::max(p[i + 1], maxGrainId);
    }
  }
  else
  {
    // Wrap the volume in a one-cell ghost shell. Ghost cells carry a NEGATIVE sentinel label so the
    // marching-cubes code treats them as "outside the volume"; only the sign is ever tested.
    //
    // Legacy used six DISTINCT sentinels here (-3 bottom z-slice, -4/-7 the y-row pads, -5/-6 the
    // per-row x-end pads, -8 top z-slice) to record which face or edge of the shell a ghost cell
    // belonged to. Nothing reads that back, but the marching cubes compares labels for INEQUALITY,
    // so neighbouring ghost cells with different sentinels looked like a material interface and were
    // triangulated - generating surface outside the volume along the shell's own internal seams.
    // A single shared sentinel leaves the shell internally uniform, so the only interfaces it can
    // produce are the real ghost-to-feature ones that form the volume's exterior surface.
    usize index = 0;
    usize gIdx = 0;

    // Bottom wrapping slice
    for(usize i = 0; i < (fileDim[0] * fileDim[1]); ++i)
    {
      p[++index] = k_GhostLabel;
    }
    // Bulk of the volume, wrapped per-plane and per-row
    for(usize z = 0; z < dims[2]; ++z)
    {
      for(usize i = 0; i < fileDim[0]; ++i)
      {
        p[++index] = k_GhostLabel;
      }
      for(usize y = 0; y < dims[1]; ++y)
      {
        p[++index] = k_GhostLabel; // leading surface voxel for this row
        for(usize x = 0; x < dims[0]; ++x)
        {
          p[++index] = grainIds[gIdx++];
          maxGrainId = std::max(p[index], maxGrainId);
        }
        p[++index] = k_GhostLabel; // trailing surface voxel for this row
      }
      for(usize i = 0; i < fileDim[0]; ++i)
      {
        p[++index] = k_GhostLabel;
      }
    }
    // Top wrapping slice
    for(usize i = 0; i < (fileDim[0] * fileDim[1]); ++i)
    {
      p[++index] = k_GhostLabel;
    }
  }

  // Reserve one positive label for input Feature Id 0.
  maxGrainId = maxGrainId + 1;

  p[0] = 0; // Point 0 is garbage

  // Renumber zero labels without changing negative ghost cells. Coordinates are
  // computed on demand by SiteCoords and NodeCoords.
  const usize totalPoints = fileDim[0] * fileDim[1] * fileDim[2];
  for(usize id = 1; id <= totalPoints; id++)
  {
    if(p[id] == 0)
    {
      p[id] = maxGrainId;
    }
  }
  return maxGrainId;
}

/**
 * @struct NeighborAccessor
 * @brief Reconstructs 26 legacy neighbors for one padded site.
 *
 * The ghost shell makes toroidal border indexes harmless. Cache the returned
 * Neighbor when a caller needs multiple neighbor indexes.
 */
struct NeighborAccessor
{
  SiteIdType ns;
  SiteIdType nsp;
  int32 x_dim;

  /**
   * @brief Calculates the 26 neighbors of one padded site.
   * @param site_id Specifies a one-based padded site index.
   * @return Neighbor indexes in the legacy order.
   */
  Neighbor operator[](SiteIdType site_id) const
  {
    // Recover the legacy loop coordinates for this one-based site.
    const SiteIdType within = (site_id - 1) % nsp; // == j + (i - 1)
    const SiteIdType i = within % x_dim + 1;       // 1..xDim
    const SiteIdType j = within - (i - 1);         // multiple of xDim, 0..nsp-xDim
    const SiteIdType k = ((site_id - 1) / nsp) * nsp;

    Neighbor n{};
    n.neigh_id[0] = 0; // index 0 unused

    // same plane
    n.neigh_id[1] = k + j + i % x_dim + 1;
    n.neigh_id[2] = k + (j - x_dim + nsp) % nsp + i % x_dim + 1;
    n.neigh_id[3] = k + (j - x_dim + nsp) % nsp + i;
    n.neigh_id[4] = k + (j - x_dim + nsp) % nsp + (i - 2 + x_dim) % x_dim + 1;
    n.neigh_id[5] = k + j + (i - 2 + x_dim) % x_dim + 1;
    n.neigh_id[6] = k + (j + x_dim) % nsp + (i - 2 + x_dim) % x_dim + 1;
    n.neigh_id[7] = k + (j + x_dim) % nsp + i;
    n.neigh_id[8] = k + (j + x_dim) % nsp + i % x_dim + 1;

    // upper plane
    n.neigh_id[9] = (k - nsp + ns) % ns + j + i;
    n.neigh_id[10] = (k - nsp + ns) % ns + j + i % x_dim + 1;
    n.neigh_id[11] = (k - nsp + ns) % ns + (j - x_dim + nsp) % nsp + i % x_dim + 1;
    n.neigh_id[12] = (k - nsp + ns) % ns + (j - x_dim + nsp) % nsp + i;
    n.neigh_id[13] = (k - nsp + ns) % ns + (j - x_dim + nsp) % nsp + (i - 2 + x_dim) % x_dim + 1;
    n.neigh_id[14] = (k - nsp + ns) % ns + j + (i - 2 + x_dim) % x_dim + 1;
    n.neigh_id[15] = (k - nsp + ns) % ns + (j + x_dim) % nsp + (i - 2 + x_dim) % x_dim + 1;
    n.neigh_id[16] = (k - nsp + ns) % ns + (j + x_dim) % nsp + i;
    n.neigh_id[17] = (k - nsp + ns) % ns + (j + x_dim) % nsp + i % x_dim + 1;

    // lower plane
    n.neigh_id[18] = (k + nsp) % ns + j + i;
    n.neigh_id[19] = (k + nsp) % ns + j + i % x_dim + 1;
    n.neigh_id[20] = (k + nsp) % ns + (j - x_dim + nsp) % nsp + i % x_dim + 1;
    n.neigh_id[21] = (k + nsp) % ns + (j - x_dim + nsp) % nsp + i;
    n.neigh_id[22] = (k + nsp) % ns + (j - x_dim + nsp) % nsp + (i - 2 + x_dim) % x_dim + 1;
    n.neigh_id[23] = (k + nsp) % ns + j + (i - 2 + x_dim) % x_dim + 1;
    n.neigh_id[24] = (k + nsp) % ns + (j + x_dim) % nsp + (i - 2 + x_dim) % x_dim + 1;
    n.neigh_id[25] = (k + nsp) % ns + (j + x_dim) % nsp + i;
    n.neigh_id[26] = (k + nsp) % ns + (j + x_dim) % nsp + i % x_dim + 1;
    return n;
  }
};

/**
 * @brief Calculates the four corner sites of a marching square.
 * @param squareId Encodes the source site and square orientation.
 * @param neighbors Provides padded-grid neighbor indexes.
 * @return Corner site indexes in marching-square order.
 *
 * On-demand calculation keeps four site indexes out of every Face record.
 */
std::array<SiteIdType, 4> SquareCorners(SiteIdType squareId, const NeighborAccessor& neighbors)
{
  const SiteIdType site = squareId / 3 + 1;
  const int32 ord = static_cast<int32>(squareId % 3);
  const Neighbor nb = neighbors[site];
  switch(ord)
  {
  case 0: // top (same z)
    return {site, nb.neigh_id[1], nb.neigh_id[8], nb.neigh_id[7]};
  case 1: // back (same y)
    return {site, nb.neigh_id[1], nb.neigh_id[19], nb.neigh_id[18]};
  default: // left (same x)
    return {nb.neigh_id[7], site, nb.neigh_id[18], nb.neigh_id[25]};
  }
}

/**
 * @brief Initializes three empty marching squares per padded site.
 * @param sq Receives empty edge and flag fields.
 * @param ns Specifies padded site count.
 *
 * Candidate coordinates are calculated on demand. The node-type vector uses
 * value initialization, so neither data set needs a separate initialization pass.
 */
void InitializeSquares(Face* sq, SiteIdType ns)
{
  for(SiteIdType sqId = 0; sqId < 3 * ns; sqId++)
  {
    for(uint32& j : sq[sqId].edge_id)
    {
      j = k_UnusedNodeId;
    }
    sq[sqId].n_edge = 0;
    sq[sqId].f_cnode = -1;
    sq[sqId].effect = 0;
  }
}

/**
 * @namespace M3CNodeType
 * @brief Defines node categories consumed by mesh-smoothing algorithms.
 *
 * These values match the legacy SurfaceMesh NodeType contract.
 */
namespace m3_c_node_type
{
constexpr int8 k_Unused = 0;
constexpr int8 k_Default = 2;
constexpr int8 k_TriplePoint = 3;
constexpr int8 k_QuadPoint = 4;
constexpr int8 k_SurfaceDefault = 12;
constexpr int8 k_SurfaceTriplePoint = 13;
constexpr int8 k_SurfaceQuadPoint = 14;
} // namespace m3_c_node_type

/**
 * @brief Classifies four corner labels into a marching-square case.
 * @param tns Provides four corner labels in square order.
 * @return Case index from 0 through 19.
 */
int32 GetSquareIndex(const std::array<int32, 4>& tns)
{
  int32 aBit[6];
  aBit[0] = (tns[0] == tns[1]) ? 0 : 1;
  aBit[1] = (tns[1] == tns[2]) ? 0 : 1;
  aBit[2] = (tns[2] == tns[3]) ? 0 : 1;
  aBit[3] = (tns[3] == tns[0]) ? 0 : 1;
  aBit[4] = (tns[0] == tns[2]) ? 0 : 1;
  aBit[5] = (tns[1] == tns[3]) ? 0 : 1;

  int32 tempIndex = 8 * aBit[3] + 4 * aBit[2] + 2 * aBit[1] + 1 * aBit[0];
  if(tempIndex == 15)
  {
    int32 subIndex = 2 * aBit[4] + 1 * aBit[5];
    if(subIndex != 0)
    {
      tempIndex = tempIndex + subIndex + 1;
    }
  }
  return tempIndex;
}

/**
 * @brief Resolves the case-15 saddle from eight in-plane neighbors.
 * @param tnst Provides four corner site indexes.
 * @param p1 Provides padded Feature Id values.
 * @param n1 Calculates padded-grid neighbors.
 * @param sqid Is unused by the legacy-compatible calculation.
 * @return Zero or one to select the case-15 topology.
 *
 * The algorithm matches M3CSliceBySlice by connecting the corner with the fewest
 * in-plane same-label neighbors. The 26-neighbor volume variant can create ties
 * that are resolved arbitrarily and produce spurious handles.
 */
int32 TreatAnomaly(const std::array<SiteIdType, 4>& tnst, const int32* p1, const NeighborAccessor& n1, SiteIdType /*sqid*/)
{
  int32 numNeigh[4] = {0, 0, 0, 0};

  for(int32 i = 0; i < 4; i++)
  {
    SiteIdType csite = tnst[i];
    int32 cspin = p1[csite];
    const Neighbor nb = n1[csite]; // Cache the 8 in-plane neighbors read below.
    for(int32 j = 1; j <= 8; j++)
    {
      SiteIdType nsite = nb.neigh_id[j];
      int32 nspin = p1[nsite];
      if(cspin == nspin)
      {
        numNeigh[i] = numNeigh[i] + 1;
      }
    }
  }

  int32 min = 1000;
  int32 minid = -1;
  for(int32 ii = 0; ii < 4; ii++)
  {
    if(numNeigh[ii] < min)
    {
      min = numNeigh[ii];
      minid = ii;
    }
  }

  int32 tempFlag = 0;
  if(minid == -1 || minid == 1 || minid == 3)
  {
    tempFlag = 0;
  }
  else
  {
    tempFlag = 1;
  }
  return tempFlag;
}

/**
 * @brief Maps edge-table slots to candidate-node indexes.
 * @param cst Specifies the square origin site.
 * @param ord Specifies the square orientation.
 * @param nidx Provides two edge-table node slots.
 * @param nid Receives two candidate-node indexes.
 * @param nsp1 Specifies padded sites per Z plane.
 * @param xDim1 Specifies padded X dimension.
 */
void GetNodes(SiteIdType cst, int32 ord, const std::array<int32, 2>& nidx, std::array<SiteIdType, 2>& nid, SiteIdType nsp1, int32 xDim1)
{
  for(int32 ii = 0; ii < 2; ii++)
  {
    int32 tempIndex = nidx[ii];
    if(ord == 0)
    {
      switch(tempIndex)
      {
      case 0:
        nid[ii] = 7 * (cst - 1);
        break;
      case 1:
        nid[ii] = 7 * cst + 1;
        break;
      case 2:
        nid[ii] = 7 * (cst + xDim1 - 1);
        break;
      case 3:
        nid[ii] = 7 * (cst - 1) + 1;
        break;
      case 4:
        nid[ii] = 7 * (cst - 1) + 3;
        break;
      default:
        break;
      }
    }
    else if(ord == 1)
    {
      switch(tempIndex)
      {
      case 0:
        nid[ii] = 7 * (cst - 1);
        break;
      case 1:
        nid[ii] = 7 * cst + 2;
        break;
      case 2:
        nid[ii] = 7 * (cst + nsp1 - 1);
        break;
      case 3:
        nid[ii] = 7 * (cst - 1) + 2;
        break;
      case 4:
        nid[ii] = 7 * (cst - 1) + 4;
        break;
      default:
        break;
      }
    }
    else
    {
      switch(tempIndex)
      {
      case 0:
        nid[ii] = 7 * (cst - 1) + 1;
        break;
      case 1:
        nid[ii] = 7 * (cst - 1) + 2;
        break;
      case 2:
        nid[ii] = 7 * (cst + nsp1 - 1) + 1;
        break;
      case 3:
        nid[ii] = 7 * (cst + xDim1 - 1) + 2;
        break;
      case 4:
        nid[ii] = 7 * (cst - 1) + 5;
        break;
      default:
        break;
      }
    }
  }
}

/**
 * @brief Maps square-corner slots to two edge-side labels.
 * @param p1 Provides padded Feature Id values.
 * @param cst Specifies the square origin site.
 * @param ord Specifies the square orientation.
 * @param pID Provides two square-corner slots.
 * @param pSpin Receives the two Feature Id values.
 * @param nsp1 Specifies padded sites per Z plane.
 * @param xDim1 Specifies padded X dimension.
 */
void GetSpins(const int32* p1, SiteIdType cst, int32 ord, const std::array<int32, 2>& pID, std::array<int32, 2>& pSpin, SiteIdType nsp1, int32 xDim1)
{
  for(int32 i = 0; i < 2; i++)
  {
    int32 pixTemp = pID[i];
    if(ord == 0)
    {
      switch(pixTemp)
      {
      case 0:
        pSpin[i] = p1[cst];
        break;
      case 1:
        pSpin[i] = p1[cst + 1];
        break;
      case 2:
        pSpin[i] = p1[cst + xDim1 + 1];
        break;
      case 3:
        pSpin[i] = p1[cst + xDim1];
        break;
      default:
        break;
      }
    }
    else if(ord == 1)
    {
      switch(pixTemp)
      {
      case 0:
        pSpin[i] = p1[cst];
        break;
      case 1:
        pSpin[i] = p1[cst + 1];
        break;
      case 2:
        pSpin[i] = p1[cst + nsp1 + 1];
        break;
      case 3:
        pSpin[i] = p1[cst + nsp1];
        break;
      default:
        break;
      }
    }
    else if(ord == 2)
    {
      switch(pixTemp)
      {
      case 0:
        pSpin[i] = p1[cst + xDim1];
        break;
      case 1:
        pSpin[i] = p1[cst];
        break;
      case 2:
        pSpin[i] = p1[cst + nsp1];
        break;
      case 3:
        pSpin[i] = p1[cst + nsp1 + xDim1];
        break;
      default:
        break;
      }
    }
  }
}

/**
 * @brief Counts face edges and marks effective squares.
 * @param sq Receives each square's effect flag.
 * @param p Provides padded Feature Id values.
 * @param n Calculates padded-grid neighbors.
 * @param ns Specifies padded site count.
 * @param shouldCancel Stops before later squares when true.
 * @return Count accumulated before completion or cancellation.
 *
 * The count permits one exact allocation before edge generation.
 */
int64 GetNumberFEdges(Face* sq, const int32* p, const NeighborAccessor& n, SiteIdType ns, const std::atomic_bool& shouldCancel)
{
  int64 sumEdge = 0;
  for(SiteIdType k = 0; k < (3 * ns); k++)
  {
    if(shouldCancel)
    {
      return sumEdge;
    }
    const std::array<SiteIdType, 4> tnsite = SquareCorners(k, n);
    std::array<int32, 4> tnspin{};
    int32 numGhostCorners = 0;
    for(int32 m = 0; m < 4; m++)
    {
      tnspin[m] = p[tnsite[m]];
      if(tnspin[m] < 0)
      {
        numGhostCorners++;
      }
    }
    if(numGhostCorners != 4)
    {
      sq[k].effect = 1; // mark as effective (can be marching-cubed)
    }

    if(numGhostCorners != 4)
    {
      int32 sqIndex = GetSquareIndex(tnspin);
      if(sqIndex == 15)
      {
        sqIndex = sqIndex + TreatAnomaly(tnsite, p, n, k);
      }

      int32 numCEdge = 0;
      if(sqIndex == 0)
      {
        numCEdge = 0;
      }
      else if(sqIndex == 19)
      {
        numCEdge = 4;
      }
      else if(sqIndex == 15 || sqIndex == 16 || sqIndex == 17 || sqIndex == 18)
      {
        numCEdge = 2;
      }
      else if(sqIndex == 7 || sqIndex == 11 || sqIndex == 13 || sqIndex == 14)
      {
        if(numGhostCorners == 3)
        {
          numCEdge = 2;
        }
        else if(numGhostCorners == 1)
        {
          // A single negative corner is not a valid legacy square case.
          numCEdge = 0;
        }
        else
        {
          numCEdge = 3;
        }
      }
      else
      {
        numCEdge = 1;
      }
      sumEdge = sumEdge + numCEdge;
    }
  }
  return sumEdge;
}

/**
 * @brief Creates face edges and classifies their candidate nodes.
 * @param sq Receives edge indexes and face-center nodes.
 * @param p Provides padded Feature Id values.
 * @param n Calculates padded-grid neighbors.
 * @param nodeType Receives candidate-node categories.
 * @param e Receives face-edge records.
 * @param ns Specifies padded site count.
 * @param nsp Specifies padded sites per Z plane.
 * @param xDim Specifies padded X dimension.
 * @param shouldCancel Stops before later squares when true.
 */
void GetNodesFEdges(Face* sq, const int32* p, const NeighborAccessor& n, int8* nodeType, Segment* e, SiteIdType ns, SiteIdType nsp, int32 xDim, const std::atomic_bool& shouldCancel)
{
  int64 eid = 0;
  for(SiteIdType k = 0; k < (3 * ns); k++)
  {
    if(shouldCancel)
    {
      return;
    }
    SiteIdType cubeOrigin = k / 3 + 1;
    int32 sqOrder = static_cast<int32>(k % 3);

    const std::array<SiteIdType, 4> tnsite = SquareCorners(k, n);
    std::array<int32, 4> tnspin{};
    int32 numGhostCorners = 0;
    for(int32 m = 0; m < 4; m++)
    {
      tnspin[m] = p[tnsite[m]];
      if(tnspin[m] < 0)
      {
        numGhostCorners++;
      }
    }

    int32 edgeCount = 0;
    if(numGhostCorners != 4)
    {
      int32 sqIndex = GetSquareIndex(tnspin);
      if(sqIndex == 15)
      {
        sqIndex = sqIndex + TreatAnomaly(tnsite, p, n, k);
      }
      if(sqIndex != 0)
      {
        for(int32 j = 0; j < 8; j = j + 2)
        {
          if(k_EdgeTable2d[sqIndex][j] != -1)
          {
            std::array<int32, 2> nodeIndex = {k_EdgeTable2d[sqIndex][j], k_EdgeTable2d[sqIndex][j + 1]};
            std::array<int32, 2> pixIndex = {k_NsTable2d[sqIndex][j], k_NsTable2d[sqIndex][j + 1]};
            std::array<SiteIdType, 2> nodeID{};
            std::array<int32, 2> pixSpin{};
            GetNodes(cubeOrigin, sqOrder, nodeIndex, nodeID, nsp, xDim);
            GetSpins(p, cubeOrigin, sqOrder, pixIndex, pixSpin, nsp, xDim);

            if(pixSpin[0] > 0 || pixSpin[1] > 0)
            {
              e[eid].node_id[0] = nodeID[0];
              e[eid].node_id[1] = nodeID[1];
              e[eid].n_spin[0] = pixSpin[0];
              e[eid].n_spin[1] = pixSpin[1];
              sq[k].edge_id[edgeCount] = static_cast<uint32>(eid);
              edgeCount++;
              eid++;
            }
            else
            {
              // Pure exterior edges do not create output mesh nodes.
              nodeType[nodeID[0]] = m3_c_node_type::k_Unused;
              nodeType[nodeID[1]] = m3_c_node_type::k_Unused;
            }

            // Face centers represent triple or quad points. Other slots represent
            // default interface nodes.
            for(int32 ii = 0; ii < 2; ii++)
            {
              if(nodeIndex[ii] == 4)
              {
                if(sqIndex == 7 || sqIndex == 11 || sqIndex == 13 || sqIndex == 14)
                {
                  SiteIdType tnode = nodeID[ii];
                  sq[k].f_cnode = tnode;
                  nodeType[tnode] = m3_c_node_type::k_TriplePoint;
                }
                else if(sqIndex == 19)
                {
                  SiteIdType tnode = nodeID[ii];
                  sq[k].f_cnode = tnode;
                  nodeType[tnode] = m3_c_node_type::k_QuadPoint;
                }
              }
              else
              {
                // Every interior edge endpoint is a real mesh node. Without this
                // promotion, compaction can remove a node that stored edges reference.
                SiteIdType tnode = nodeID[ii];
                nodeType[tnode] = m3_c_node_type::k_Default;
              }
            }
          }
        }
      }
    }
    sq[k].n_edge = edgeCount;
  }
}

/**
 * @struct FaceEdgeLoops
 * @brief Holds the closed face-edge loops of one cube.
 * @details Each case handler walks the face edges of a cube loop by loop to
 * make triangles. A handler needs the edges in loop order and the size of
 * each loop. This struct keeps those results together, so one helper
 * computes them once for every handler.
 */
struct FaceEdgeLoops
{
  /** Lists the face edges in loop order. A handler reads this list to follow one loop. */
  std::vector<SiteIdType> burnt_list;
  /** Gives the edge count of each loop. The index is the loop number, so element 0 stays unused. */
  std::vector<int32> count;
  /** Gives one more than the highest loop number. A handler counts from 1 up to this value. */
  int32 loop_id = 0;
};

/**
 * @brief Groups the face edges of one cube into closed loops.
 * @details The helper starts at each unburnt edge. It then adds every edge that
 * has the same two labels and one common node. The helper does not change the
 * edge records. The handlers that call it start each triangle fan at a known
 * node, so they do not need a common edge direction.
 * @param afe Provides cube face-edge indexes.
 * @param e1 Provides face-edge records. The helper only reads them.
 * @param nfedge Specifies cube face-edge count.
 * @return Edges in loop order, loop sizes and loop count.
 */
FaceEdgeLoops BurnFaceEdgeLoops(const SiteIdType* afe, const Segment* e1, int32 nfedge)
{
  std::vector<int32> burnt(nfedge, 0);
  std::vector<SiteIdType> burntList(nfedge, -1);

  int32 loopID = 1;
  int32 tail = 0;
  int32 head = 0;

  for(int32 i = 0; i < nfedge; i++)
  {
    SiteIdType cedge = afe[i];
    if(burnt[i] == 0)
    {
      burnt[i] = loopID;
      burntList[tail] = cedge;
      int32 coin = 0;
      do
      {
        SiteIdType chaser = burntList[tail];
        int32 cspin1 = e1[chaser].n_spin[0];
        int32 cspin2 = e1[chaser].n_spin[1];
        SiteIdType cnode1 = static_cast<SiteIdType>(e1[chaser].node_id[0]);
        SiteIdType cnode2 = static_cast<SiteIdType>(e1[chaser].node_id[1]);

        for(int32 j = 0; j < nfedge; j++)
        {
          SiteIdType nedge = afe[j];
          if(burnt[j] == 0)
          {
            int32 nspin1 = e1[nedge].n_spin[0];
            int32 nspin2 = e1[nedge].n_spin[1];
            SiteIdType nnode1 = static_cast<SiteIdType>(e1[nedge].node_id[0]);
            SiteIdType nnode2 = static_cast<SiteIdType>(e1[nedge].node_id[1]);
            int32 spinFlag = (((cspin1 == nspin1) && (cspin2 == nspin2)) || ((cspin1 == nspin2) && (cspin2 == nspin1))) ? 1 : 0;
            // The edges share exactly one node.
            const bool sharesOneNode =
                ((cnode1 == nnode1) && (cnode2 != nnode2)) || ((cnode1 == nnode2) && (cnode2 != nnode1)) || ((cnode2 == nnode1) && (cnode1 != nnode2)) || ((cnode2 == nnode2) && (cnode1 != nnode1));
            const int32 nodeFlag = sharesOneNode ? 1 : 0;
            if(spinFlag == 1 && nodeFlag == 1)
            {
              head = head + 1;
              burntList[head] = nedge;
              burnt[j] = loopID;
            }
          }
        }

        if(tail == head)
        {
          coin = 0;
          tail = tail + 1;
          head = tail;
          loopID++;
        }
        else
        {
          tail = tail + 1;
          coin = 1;
        }
      } while(coin != 0);
    }
  }

  std::vector<int32> count(loopID, 0);
  for(int32 k = 1; k < loopID; k++)
  {
    for(int32 kk = 0; kk < nfedge; kk++)
    {
      if(k == burnt[kk])
      {
        count[k] = count[k] + 1;
      }
    }
  }

  return FaceEdgeLoops{.burnt_list = std::move(burntList), .count = std::move(count), .loop_id = loopID};
}

/**
 * @brief Groups the face edges of one cube into closed loops and turns them to one direction.
 * @details The helper matches the head node of the current edge against each
 * node of a candidate edge. A match on the tail node means the candidate edge
 * points the wrong way. The helper then writes through @p e1 and swaps the two
 * labels and the two nodes of that edge. Thus all edges of a loop point the
 * same way. The case 0 handlers need this direction, because they make a
 * triangle fan directly from the loop order.
 * @param afe Provides cube face-edge indexes.
 * @param e1 Provides face-edge records. The helper writes the turned records back.
 * @param nfedge Specifies cube face-edge count.
 * @return Edges in loop order, loop sizes and loop count.
 */
FaceEdgeLoops BurnAndOrientFaceEdgeLoops(const SiteIdType* afe, Segment* e1, int32 nfedge)
{
  std::vector<int32> burnt(nfedge, 0);
  std::vector<SiteIdType> burntList(nfedge, -1);

  int32 loopID = 1;
  int32 tail = 0;
  int32 head = 0;

  for(int32 i = 0; i < nfedge; i++)
  {
    SiteIdType cedge = afe[i];
    if(burnt[i] == 0)
    {
      burnt[i] = loopID;
      burntList[tail] = cedge;
      int32 coin = 0;
      do
      {
        SiteIdType chaser = burntList[tail];
        int32 cspin1 = e1[chaser].n_spin[0];
        int32 cspin2 = e1[chaser].n_spin[1];
        SiteIdType cnode1 = static_cast<SiteIdType>(e1[chaser].node_id[0]);
        SiteIdType cnode2 = static_cast<SiteIdType>(e1[chaser].node_id[1]);

        for(int32 j = 0; j < nfedge; j++)
        {
          SiteIdType nedge = afe[j];
          if(burnt[j] == 0)
          {
            int32 nspin1 = e1[nedge].n_spin[0];
            int32 nspin2 = e1[nedge].n_spin[1];
            SiteIdType nnode1 = static_cast<SiteIdType>(e1[nedge].node_id[0]);
            SiteIdType nnode2 = static_cast<SiteIdType>(e1[nedge].node_id[1]);
            int32 spinFlag = (((cspin1 == nspin1) && (cspin2 == nspin2)) || ((cspin1 == nspin2) && (cspin2 == nspin1))) ? 1 : 0;
            int32 nodeFlag = 0;
            int32 flip = 0;
            if((cnode2 == nnode1) && (cnode1 != nnode2))
            {
              nodeFlag = 1;
              flip = 0;
            }
            else if((cnode2 == nnode2) && (cnode1 != nnode1))
            {
              nodeFlag = 1;
              flip = 1;
            }
            else
            {
              nodeFlag = 0;
              flip = 0;
            }
            if(spinFlag == 1 && nodeFlag == 1)
            {
              head = head + 1;
              burntList[head] = nedge;
              burnt[j] = loopID;
              if(flip == 1)
              {
                e1[nedge].n_spin[0] = nspin2;
                e1[nedge].n_spin[1] = nspin1;
                e1[nedge].node_id[0] = nnode2;
                e1[nedge].node_id[1] = nnode1;
              }
            }
          }
        }

        if(tail == head)
        {
          coin = 0;
          tail = tail + 1;
          head = tail;
          loopID++;
        }
        else
        {
          tail = tail + 1;
          coin = 1;
        }
      } while(coin != 0);
    }
  }

  std::vector<int32> count(loopID, 0);
  for(int32 k = 1; k < loopID; k++)
  {
    for(int32 kk = 0; kk < nfedge; kk++)
    {
      if(k == burnt[kk])
      {
        count[k] = count[k] + 1;
      }
    }
  }

  return FaceEdgeLoops{.burnt_list = std::move(burntList), .count = std::move(count), .loop_id = loopID};
}

/**
 * @brief Counts triangles for a cube without face centers.
 * @param afe Provides cube face-edge indexes.
 * @param e1 Provides oriented face-edge records.
 * @param nfedge Specifies cube face-edge count.
 * @return Triangle count after closed-loop fan triangulation.
 */
int32 GetNumberCase0Triangles(const SiteIdType* afe, Segment* e1, int32 nfedge)
{
  const FaceEdgeLoops loops = BurnAndOrientFaceEdgeLoops(afe, e1, nfedge);
  const std::vector<int32>& count = loops.count;
  const int32 loopID = loops.loop_id;

  int32 numTri = 0;
  for(int32 jj = 1; jj < loopID; jj++)
  {
    int32 numN = count[jj];
    if(numN == 3)
    {
      numTri = numTri + 1;
    }
    else if(numN > 3)
    {
      numTri = numTri + (numN - 2);
    }
  }
  return numTri;
}

/**
 * @brief Counts triangles for a cube with two face centers.
 * @param afe Provides cube face-edge indexes.
 * @param e1 Provides mutable oriented face-edge records.
 * @param nfedge Specifies cube face-edge count.
 * @param afc Provides face-center node indexes.
 * @param nfctr Is fixed at two and is unused.
 * @return Triangle count after open- and closed-loop triangulation.
 *
 * Valid label data extends each chase loop by one edge. Loop guards bound
 * malformed or non-manifold input instead of overrunning a buffer.
 */
int32 GetNumberCase2Triangles(const SiteIdType* afe, Segment* e1, int32 nfedge, const std::array<SiteIdType, 6>& afc, int32 /*nfctr*/)
{
  const FaceEdgeLoops loops = BurnFaceEdgeLoops(afe, e1, nfedge);
  const std::vector<SiteIdType>& burntList = loops.burnt_list;
  const std::vector<int32>& count = loops.count;
  const int32 loopID = loops.loop_id;

  int32 numTri = 0;
  SiteIdType start = afc[0];
  int32 to = 0;
  int32 from = 0;

  for(int32 j1 = 1; j1 < loopID; j1++)
  {
    int32 openL = 0;
    int32 flip = 0;
    SiteIdType startEdge = -1;
    int32 numN = count[j1];
    to = to + numN;
    from = to - numN;
    std::vector<SiteIdType> burntLoop(static_cast<usize>(numN) + 2, 0);

    for(int32 i1 = from; i1 < to; i1++)
    {
      SiteIdType cedge = burntList[i1];
      SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
      SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
      if(start == cnode1)
      {
        openL = 1;
        startEdge = cedge;
        flip = 0;
      }
      else if(start == cnode2)
      {
        openL = 1;
        startEdge = cedge;
        flip = 1;
      }
    }

    if(openL == 1)
    {
      if(flip == 1)
      {
        SiteIdType tnode = static_cast<SiteIdType>(e1[startEdge].node_id[0]);
        int32 tspin = e1[startEdge].n_spin[0];
        e1[startEdge].node_id[0] = e1[startEdge].node_id[1];
        e1[startEdge].node_id[1] = tnode;
        e1[startEdge].n_spin[0] = e1[startEdge].n_spin[1];
        e1[startEdge].n_spin[1] = tspin;
      }

      burntLoop[0] = startEdge;
      int32 index = 1;
      SiteIdType endNode = static_cast<SiteIdType>(e1[startEdge].node_id[1]);
      SiteIdType chaser = startEdge;
      do
      {
        const int32 passStart = index; // chase-loop guard: detect a pass that fails to extend the chain
        for(int32 n = from; n < to; n++)
        {
          SiteIdType cedge = burntList[n];
          SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
          SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
          if((cedge != chaser) && (endNode == cnode1))
          {
            burntLoop[index] = cedge;
            index++;
          }
          else if((cedge != chaser) && (endNode == cnode2))
          {
            burntLoop[index] = cedge;
            index++;
            SiteIdType tnode = static_cast<SiteIdType>(e1[cedge].node_id[0]);
            int32 tspin = e1[cedge].n_spin[0];
            e1[cedge].node_id[0] = e1[cedge].node_id[1];
            e1[cedge].node_id[1] = tnode;
            e1[cedge].n_spin[0] = e1[cedge].n_spin[1];
            e1[cedge].n_spin[1] = tspin;
          }
          if(index >= numN)
          {
            break; // chain complete; also caps degenerate multi-match passes so burnt_loop cannot overrun
          }
        }
        if(index == passStart)
        {
          break; // degenerate input: the pass matched no edge, so the chain can never close
        }
        chaser = burntLoop[index - 1];
        endNode = static_cast<SiteIdType>(e1[chaser].node_id[1]);
      } while(index < numN);

      if((numN + 1) == 3)
      {
        numTri = numTri + 1;
      }
      else if((numN + 1) > 3)
      {
        numTri = numTri + ((numN + 1) - 2);
      }
    }
    else
    {
      SiteIdType startEdge2 = burntList[from];
      burntLoop[0] = startEdge2;
      int32 index = 1;
      SiteIdType endNode = static_cast<SiteIdType>(e1[startEdge2].node_id[1]);
      SiteIdType chaser = startEdge2;
      do
      {
        const int32 passStart = index; // chase-loop guard: detect a pass that fails to extend the chain
        for(int32 n = from; n < to; n++)
        {
          SiteIdType cedge = burntList[n];
          SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
          SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
          if((cedge != chaser) && (endNode == cnode1))
          {
            burntLoop[index] = cedge;
            index++;
          }
          else if((cedge != chaser) && (endNode == cnode2))
          {
            burntLoop[index] = cedge;
            index++;
            SiteIdType tnode = static_cast<SiteIdType>(e1[cedge].node_id[0]);
            int32 tspin = e1[cedge].n_spin[0];
            e1[cedge].node_id[0] = e1[cedge].node_id[1];
            e1[cedge].node_id[1] = tnode;
            e1[cedge].n_spin[0] = e1[cedge].n_spin[1];
            e1[cedge].n_spin[1] = tspin;
          }
          if(index >= numN)
          {
            break; // chain complete; also caps degenerate multi-match passes so burnt_loop cannot overrun
          }
        }
        if(index == passStart)
        {
          break; // degenerate input: the pass matched no edge, so the chain can never close
        }
        chaser = burntLoop[index - 1];
        endNode = static_cast<SiteIdType>(e1[chaser].node_id[1]);
      } while(index < numN);

      if(numN == 3)
      {
        numTri = numTri + 1;
      }
      else if(numN > 3)
      {
        numTri = numTri + (numN - 2);
      }
    }
  }
  return numTri;
}

/**
 * @brief Counts triangles for a cube with three or more face centers.
 * @param afe Provides cube face-edge indexes.
 * @param e1 Provides mutable oriented face-edge records.
 * @param nfedge Specifies cube face-edge count.
 * @param afc Provides face-center node indexes.
 * @param nfctr Specifies face-center count.
 * @return Triangle count after body-center and closed-loop triangulation.
 */
int32 GetNumberCaseMTriangles(const SiteIdType* afe, Segment* e1, int32 nfedge, const std::array<SiteIdType, 6>& afc, int32 nfctr)
{
  const FaceEdgeLoops loops = BurnFaceEdgeLoops(afe, e1, nfedge);
  const std::vector<SiteIdType>& burntList = loops.burnt_list;
  const std::vector<int32>& count = loops.count;
  const int32 loopID = loops.loop_id;

  int32 numTri = 0;
  int32 to = 0;
  int32 from = 0;

  for(int32 j1 = 1; j1 < loopID; j1++)
  {
    int32 openL = 0;
    int32 flip = 0;
    SiteIdType startEdge = -1;
    int32 numN = count[j1];
    to = to + numN;
    from = to - numN;
    std::vector<SiteIdType> burntLoop(static_cast<usize>(numN) + 2, 0);

    for(int32 i1 = from; i1 < to; i1++)
    {
      SiteIdType cedge = burntList[i1];
      SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
      SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
      for(int32 n1 = 0; n1 < nfctr; n1++)
      {
        SiteIdType start = afc[n1];
        if(start == cnode1)
        {
          openL = 1;
          startEdge = cedge;
          flip = 0;
        }
        else if(start == cnode2)
        {
          openL = 1;
          startEdge = cedge;
          flip = 1;
        }
      }
    }

    if(openL == 1)
    {
      if(flip == 1)
      {
        SiteIdType tnode = static_cast<SiteIdType>(e1[startEdge].node_id[0]);
        int32 tspin = e1[startEdge].n_spin[0];
        e1[startEdge].node_id[0] = e1[startEdge].node_id[1];
        e1[startEdge].node_id[1] = tnode;
        e1[startEdge].n_spin[0] = e1[startEdge].n_spin[1];
        e1[startEdge].n_spin[1] = tspin;
      }

      burntLoop[0] = startEdge;
      int32 index = 1;
      SiteIdType endNode = static_cast<SiteIdType>(e1[startEdge].node_id[1]);
      SiteIdType chaser = startEdge;
      do
      {
        const int32 passStart = index; // chase-loop guard: detect a pass that fails to extend the chain
        for(int32 n = from; n < to; n++)
        {
          SiteIdType cedge = burntList[n];
          SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
          SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
          if((cedge != chaser) && (endNode == cnode1))
          {
            burntLoop[index] = cedge;
            index++;
          }
          else if((cedge != chaser) && (endNode == cnode2))
          {
            burntLoop[index] = cedge;
            index++;
            SiteIdType tnode = static_cast<SiteIdType>(e1[cedge].node_id[0]);
            int32 tspin = e1[cedge].n_spin[0];
            e1[cedge].node_id[0] = e1[cedge].node_id[1];
            e1[cedge].node_id[1] = tnode;
            e1[cedge].n_spin[0] = e1[cedge].n_spin[1];
            e1[cedge].n_spin[1] = tspin;
          }
          if(index >= numN)
          {
            break; // chain complete; also caps degenerate multi-match passes so burnt_loop cannot overrun
          }
        }
        if(index == passStart)
        {
          break; // degenerate input: the pass matched no edge, so the chain can never close
        }
        chaser = burntLoop[index - 1];
        endNode = static_cast<SiteIdType>(e1[chaser].node_id[1]);
      } while(index < numN);

      if((numN + 2) == 3)
      {
        numTri = numTri + 1;
      }
      else if((numN + 2) > 3)
      {
        numTri = numTri + ((numN + 2) - 2);
      }
    }
    else
    {
      SiteIdType startEdge2 = burntList[from];
      burntLoop[0] = startEdge2;
      int32 index = 1;
      SiteIdType endNode = static_cast<SiteIdType>(e1[startEdge2].node_id[1]);
      SiteIdType chaser = startEdge2;
      do
      {
        const int32 passStart = index; // chase-loop guard: detect a pass that fails to extend the chain
        for(int32 n = from; n < to; n++)
        {
          SiteIdType cedge = burntList[n];
          SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
          SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
          if((cedge != chaser) && (endNode == cnode1))
          {
            burntLoop[index] = cedge;
            index++;
          }
          else if((cedge != chaser) && (endNode == cnode2))
          {
            burntLoop[index] = cedge;
            index++;
            SiteIdType tnode = static_cast<SiteIdType>(e1[cedge].node_id[0]);
            int32 tspin = e1[cedge].n_spin[0];
            e1[cedge].node_id[0] = e1[cedge].node_id[1];
            e1[cedge].node_id[1] = tnode;
            e1[cedge].n_spin[0] = e1[cedge].n_spin[1];
            e1[cedge].n_spin[1] = tspin;
          }
          if(index >= numN)
          {
            break; // chain complete; also caps degenerate multi-match passes so burnt_loop cannot overrun
          }
        }
        if(index == passStart)
        {
          break; // degenerate input: the pass matched no edge, so the chain can never close
        }
        chaser = burntLoop[index - 1];
        endNode = static_cast<SiteIdType>(e1[chaser].node_id[1]);
      } while(index < numN);

      if(numN == 3)
      {
        numTri = numTri + 1;
      }
      else if(numN > 3)
      {
        numTri = numTri + (numN - 2);
      }
    }
  }
  return numTri;
}

/**
 * @brief Counts all triangles and classifies body-center nodes.
 * @param p Provides padded Feature Id values.
 * @param sq Provides marching-square records.
 * @param neighbors Calculates padded-grid neighbors.
 * @param nodeType Receives body-center node categories.
 * @param e Provides mutable oriented face-edge records.
 * @param ns Specifies padded site count.
 * @param nsp Specifies padded sites per Z plane.
 * @param xDim Specifies padded X dimension.
 * @param shouldCancel Stops before later cubes when true.
 * @return Triangle count accumulated before completion or cancellation.
 */
int64 GetNumberTriangles(const int32* p, Face* sq, const NeighborAccessor& neighbors, int8* nodeType, Segment* e, SiteIdType ns, SiteIdType nsp, int32 xDim, const std::atomic_bool& shouldCancel)
{
  int64 nTri0 = 0;
  int64 nTri2 = 0;
  int64 nTriM = 0;

  for(SiteIdType i = 1; i <= (ns - nsp); i++)
  {
    if(shouldCancel)
    {
      return 0;
    }
    int32 cubeFlag = 0;
    SiteIdType sqID[6];
    sqID[0] = 3 * (i - 1);
    sqID[1] = 3 * (i - 1) + 1;
    sqID[2] = 3 * (i - 1) + 2;
    sqID[3] = 3 * i + 2;
    sqID[4] = 3 * (i + xDim - 1) + 1;
    sqID[5] = 3 * (i + nsp - 1);
    SiteIdType bCnode = 7 * (i - 1) + 6;
    int32 nFC = 0;
    int32 nFE = 0;
    int32 eff = 0;
    std::array<SiteIdType, 6> arrayFC{};
    for(SiteIdType& ii : arrayFC)
    {
      ii = -1;
    }
    int32 fcid = 0;
    for(const SiteIdType tsq : sqID)
    {
      SiteIdType tFCnode = sq[tsq].f_cnode;
      if(tFCnode != -1)
      {
        arrayFC[fcid] = tFCnode;
        fcid++;
      }
      nFE = nFE + sq[tsq].n_edge;
      eff = eff + sq[tsq].effect;
    }
    nFC = fcid;
    if(eff > 0)
    {
      cubeFlag = 1;
    }

    if(nFC >= 3)
    {
      const std::array<SiteIdType, 4> corners1 = SquareCorners(sqID[0], neighbors);
      const std::array<SiteIdType, 4> corners2 = SquareCorners(sqID[5], neighbors);
      int32 arraySpin[8];
      for(int32 j = 0; j < 4; j++)
      {
        arraySpin[j] = p[corners1[j]];
        arraySpin[j + 4] = p[corners2[j]];
      }
      int32 nds = 0;
      int32 nburnt = 0;
      for(int32& k : arraySpin)
      {
        int32 cspin = k;
        if(cspin != -1)
        {
          nds++;
          k = -1;
          nburnt++;
          for(int32& kk : arraySpin)
          {
            if(cspin == kk)
            {
              kk = -1;
              nburnt++;
            }
          }
        }
      }
      (void)nburnt;
      // Five or more labels can meet at a body center. NodeType supports only
      // the "four or more" category used by downstream mesh consumers.
      nodeType[bCnode] = static_cast<int8>(std::min(nds, static_cast<int32>(m3_c_node_type::k_QuadPoint)));
    }

    if(cubeFlag == 1 && nFE > 2)
    {
      std::vector<SiteIdType> arrayFE(nFE);
      int32 tindex = 0;
      for(const SiteIdType tsq : sqID)
      {
        int32 tnfe = sq[tsq].n_edge;
        for(int32 i2 = 0; i2 < tnfe; i2++)
        {
          arrayFE[tindex] = sq[tsq].edge_id[i2];
          tindex++;
        }
      }

      // Square cases determine face-center count. A cube can have zero or two
      // through six centers. One crossing cannot terminate inside one cube.
      if(nFC == 0)
      {
        nTri0 = nTri0 + GetNumberCase0Triangles(arrayFE.data(), e, nFE);
      }
      else if(nFC == 2)
      {
        nTri2 = nTri2 + GetNumberCase2Triangles(arrayFE.data(), e, nFE, arrayFC, nFC);
      }
      else if(nFC > 2 && nFC <= 6)
      {
        nTriM = nTriM + GetNumberCaseMTriangles(arrayFE.data(), e, nFE, arrayFC, nFC);
      }
    }
  }
  return nTri0 + nTri2 + nTriM;
}

/**
 * @brief Generates triangles for a cube without face centers.
 * @param t1 Receives triangle records.
 * @param mCubeID Receives the source cube for each triangle.
 * @param afe Provides cube face-edge indexes.
 * @param v1 Is retained by the legacy call shape and is unused.
 * @param e1 Provides mutable oriented face-edge records.
 * @param nfedge Specifies cube face-edge count.
 * @param tin Specifies the first output triangle index.
 * @param tout Receives the next unused output triangle index.
 * @param tcrd1 Is retained by the legacy call shape and is unused.
 * @param tcrd2 Is retained by the legacy call shape and is unused.
 * @param mcid Specifies the source cube index.
 */
void GetCase0Triangles(Triangle* t1, SiteIdType* mCubeID, const SiteIdType* afe, const NodeCoords& /*v1*/, Segment* e1, int32 nfedge, int64 tin, int64* tout, const std::array<float64, 3>& /*tcrd1*/,
                       const std::array<float64, 3>& /*tcrd2*/, SiteIdType mcid)
{

  const FaceEdgeLoops loops = BurnAndOrientFaceEdgeLoops(afe, e1, nfedge);
  const std::vector<SiteIdType>& burntList = loops.burnt_list;
  const std::vector<int32>& count = loops.count;
  const int32 loopID = loops.loop_id;

  int32 sumN = 0;
  int64 ctid = tin;

  for(int32 jj = 1; jj < loopID; jj++)
  {
    int32 numN = count[jj];
    sumN = sumN + numN;
    int32 from = sumN - numN;
    std::vector<SiteIdType> loop(numN);
    for(int32 mm = 0; mm < numN; mm++)
    {
      loop[mm] = burntList[from + mm];
    }

    if(numN == 3)
    {
      SiteIdType te0 = loop[0];
      SiteIdType te1 = loop[1];
      SiteIdType te2 = loop[2];
      SiteIdType tv0 = static_cast<SiteIdType>(e1[te0].node_id[0]);
      SiteIdType tv1 = static_cast<SiteIdType>(e1[te1].node_id[0]);
      SiteIdType tv2 = static_cast<SiteIdType>(e1[te2].node_id[0]);
      t1[ctid].node_id[0] = tv0;
      t1[ctid].node_id[1] = tv1;
      t1[ctid].node_id[2] = tv2;
      t1[ctid].n_spin[0] = e1[te0].n_spin[0];
      t1[ctid].n_spin[1] = e1[te0].n_spin[1];
      mCubeID[ctid] = mcid;
      ctid++;
    }
    else if(numN > 3)
    {
      int32 numT = numN - 2;
      int32 cnumT = 0;
      int32 front = 0;
      int32 back = numN - 1;

      SiteIdType te0 = loop[front];
      SiteIdType te1 = loop[back];
      SiteIdType tv0 = static_cast<SiteIdType>(e1[te0].node_id[0]);
      SiteIdType tv1 = static_cast<SiteIdType>(e1[te0].node_id[1]);
      SiteIdType tv2 = static_cast<SiteIdType>(e1[te1].node_id[0]);
      t1[ctid].node_id[0] = tv0;
      t1[ctid].node_id[1] = tv1;
      t1[ctid].node_id[2] = tv2;
      t1[ctid].n_spin[0] = e1[te0].n_spin[0];
      t1[ctid].n_spin[1] = e1[te0].n_spin[1];
      mCubeID[ctid] = mcid;
      SiteIdType newNode0 = tv2;
      cnumT++;
      ctid++;

      do
      {
        if((cnumT % 2) != 0)
        {
          front = front + 1;
          SiteIdType ce = loop[front];
          tv0 = static_cast<SiteIdType>(e1[ce].node_id[0]);
          tv1 = static_cast<SiteIdType>(e1[ce].node_id[1]);
          tv2 = newNode0;
          t1[ctid].node_id[0] = tv0;
          t1[ctid].node_id[1] = tv1;
          t1[ctid].node_id[2] = tv2;
          t1[ctid].n_spin[0] = e1[ce].n_spin[0];
          t1[ctid].n_spin[1] = e1[ce].n_spin[1];
          mCubeID[ctid] = mcid;
          newNode0 = tv1;
          cnumT++;
          ctid++;
        }
        else
        {
          back = back - 1;
          SiteIdType ce = loop[back];
          tv0 = static_cast<SiteIdType>(e1[ce].node_id[0]);
          tv1 = static_cast<SiteIdType>(e1[ce].node_id[1]);
          tv2 = newNode0;
          t1[ctid].node_id[0] = tv0;
          t1[ctid].node_id[1] = tv1;
          t1[ctid].node_id[2] = tv2;
          t1[ctid].n_spin[0] = e1[ce].n_spin[0];
          t1[ctid].n_spin[1] = e1[ce].n_spin[1];
          mCubeID[ctid] = mcid;
          newNode0 = tv0;
          cnumT++;
          ctid++;
        }
      } while(cnumT < numT);
    }
  }
  *tout = ctid;
}

/**
 * @brief Generates triangles for a cube with two face centers.
 * @param t1 Receives triangle records.
 * @param mCubeID Receives the source cube for each triangle.
 * @param afe Provides cube face-edge indexes.
 * @param v1 Is retained by the legacy call shape and is unused.
 * @param e1 Provides mutable oriented face-edge records.
 * @param nfedge Specifies cube face-edge count.
 * @param afc Provides face-center node indexes.
 * @param nfctr Is fixed at two and is unused.
 * @param tin Specifies the first output triangle index.
 * @param tout Receives the next unused output triangle index.
 * @param tcrd1 Is retained by the legacy call shape and is unused.
 * @param tcrd2 Is retained by the legacy call shape and is unused.
 * @param mcid Specifies the source cube index.
 */
void GetCase2Triangles(Triangle* t1, SiteIdType* mCubeID, const SiteIdType* afe, const NodeCoords& /*v1*/, Segment* e1, int32 nfedge, const std::array<SiteIdType, 6>& afc, int32 /*nfctr*/, int64 tin,
                       int64* tout, const std::array<float64, 3>& /*tcrd1*/, const std::array<float64, 3>& /*tcrd2*/, SiteIdType mcid)
{

  const FaceEdgeLoops loops = BurnFaceEdgeLoops(afe, e1, nfedge);
  const std::vector<SiteIdType>& burntList = loops.burnt_list;
  const std::vector<int32>& count = loops.count;
  const int32 loopID = loops.loop_id;

  SiteIdType start = afc[0];
  int32 to = 0;
  int32 from = 0;
  int64 ctid = tin;

  for(int32 j1 = 1; j1 < loopID; j1++)
  {
    int32 openL = 0;
    int32 flip = 0;
    SiteIdType startEdge = -1;
    int32 numN = count[j1];
    to = to + numN;
    from = to - numN;
    std::vector<SiteIdType> burntLoop(static_cast<usize>(numN) + 2, 0);

    for(int32 i1 = from; i1 < to; i1++)
    {
      SiteIdType cedge = burntList[i1];
      SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
      SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
      if(start == cnode1)
      {
        openL = 1;
        startEdge = cedge;
        flip = 0;
      }
      else if(start == cnode2)
      {
        openL = 1;
        startEdge = cedge;
        flip = 1;
      }
    }

    if(openL == 1)
    {
      if(flip == 1)
      {
        SiteIdType tnode = static_cast<SiteIdType>(e1[startEdge].node_id[0]);
        int32 tspin = e1[startEdge].n_spin[0];
        e1[startEdge].node_id[0] = e1[startEdge].node_id[1];
        e1[startEdge].node_id[1] = tnode;
        e1[startEdge].n_spin[0] = e1[startEdge].n_spin[1];
        e1[startEdge].n_spin[1] = tspin;
      }
      burntLoop[0] = startEdge;
      int32 index = 1;
      SiteIdType endNode = static_cast<SiteIdType>(e1[startEdge].node_id[1]);
      SiteIdType chaser = startEdge;
      do
      {
        const int32 passStart = index; // chase-loop guard: detect a pass that fails to extend the chain
        for(int32 n = from; n < to; n++)
        {
          SiteIdType cedge = burntList[n];
          SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
          SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
          if((cedge != chaser) && (endNode == cnode1))
          {
            burntLoop[index] = cedge;
            index++;
          }
          else if((cedge != chaser) && (endNode == cnode2))
          {
            burntLoop[index] = cedge;
            index++;
            SiteIdType tnode = static_cast<SiteIdType>(e1[cedge].node_id[0]);
            int32 tspin = e1[cedge].n_spin[0];
            e1[cedge].node_id[0] = e1[cedge].node_id[1];
            e1[cedge].node_id[1] = tnode;
            e1[cedge].n_spin[0] = e1[cedge].n_spin[1];
            e1[cedge].n_spin[1] = tspin;
          }
          if(index >= numN)
          {
            break; // chain complete; also caps degenerate multi-match passes so burnt_loop cannot overrun
          }
        }
        if(index == passStart)
        {
          break; // degenerate input: the pass matched no edge, so the chain can never close
        }
        chaser = burntLoop[index - 1];
        endNode = static_cast<SiteIdType>(e1[chaser].node_id[1]);
      } while(index < numN);

      if(numN == 2)
      {
        SiteIdType te0 = burntLoop[0];
        SiteIdType te1 = burntLoop[1];
        SiteIdType tv0 = static_cast<SiteIdType>(e1[te0].node_id[0]);
        SiteIdType tv1 = static_cast<SiteIdType>(e1[te1].node_id[0]);
        SiteIdType tv2 = static_cast<SiteIdType>(e1[te1].node_id[1]);
        t1[ctid].node_id[0] = tv0;
        t1[ctid].node_id[1] = tv1;
        t1[ctid].node_id[2] = tv2;
        t1[ctid].n_spin[0] = e1[te0].n_spin[0];
        t1[ctid].n_spin[1] = e1[te0].n_spin[1];
        mCubeID[ctid] = mcid;
        ctid++;
      }
      else if(numN > 2)
      {
        int32 numT = numN - 1;
        int32 cnumT = 0;
        int32 front = 0;
        int32 back = numN;
        SiteIdType te0 = burntLoop[front];
        SiteIdType te1 = burntLoop[back - 1];
        SiteIdType tv0 = static_cast<SiteIdType>(e1[te0].node_id[0]);
        SiteIdType tv1 = static_cast<SiteIdType>(e1[te0].node_id[1]);
        SiteIdType tv2 = static_cast<SiteIdType>(e1[te1].node_id[1]);
        t1[ctid].node_id[0] = tv0;
        t1[ctid].node_id[1] = tv1;
        t1[ctid].node_id[2] = tv2;
        t1[ctid].n_spin[0] = e1[te0].n_spin[0];
        t1[ctid].n_spin[1] = e1[te0].n_spin[1];
        mCubeID[ctid] = mcid;
        SiteIdType newNode0 = tv2;
        cnumT++;
        ctid++;
        do
        {
          if((cnumT % 2) != 0)
          {
            front = front + 1;
            SiteIdType ce = burntLoop[front];
            tv0 = static_cast<SiteIdType>(e1[ce].node_id[0]);
            tv1 = static_cast<SiteIdType>(e1[ce].node_id[1]);
            tv2 = newNode0;
            t1[ctid].node_id[0] = tv0;
            t1[ctid].node_id[1] = tv1;
            t1[ctid].node_id[2] = tv2;
            t1[ctid].n_spin[0] = e1[ce].n_spin[0];
            t1[ctid].n_spin[1] = e1[ce].n_spin[1];
            mCubeID[ctid] = mcid;
            newNode0 = tv1;
            cnumT++;
            ctid++;
          }
          else
          {
            back = back - 1;
            SiteIdType ce = burntLoop[back];
            tv0 = static_cast<SiteIdType>(e1[ce].node_id[0]);
            tv1 = static_cast<SiteIdType>(e1[ce].node_id[1]);
            tv2 = newNode0;
            t1[ctid].node_id[0] = tv0;
            t1[ctid].node_id[1] = tv1;
            t1[ctid].node_id[2] = tv2;
            t1[ctid].n_spin[0] = e1[ce].n_spin[0];
            t1[ctid].n_spin[1] = e1[ce].n_spin[1];
            mCubeID[ctid] = mcid;
            newNode0 = tv0;
            cnumT++;
            ctid++;
          }
        } while(cnumT < numT);
      }
    }
    else
    {
      SiteIdType startEdge2 = burntList[from];
      burntLoop[0] = startEdge2;
      int32 index = 1;
      SiteIdType endNode = static_cast<SiteIdType>(e1[startEdge2].node_id[1]);
      SiteIdType chaser = startEdge2;
      do
      {
        const int32 passStart = index; // chase-loop guard: detect a pass that fails to extend the chain
        for(int32 n = from; n < to; n++)
        {
          SiteIdType cedge = burntList[n];
          SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
          SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
          if((cedge != chaser) && (endNode == cnode1))
          {
            burntLoop[index] = cedge;
            index++;
          }
          else if((cedge != chaser) && (endNode == cnode2))
          {
            burntLoop[index] = cedge;
            index++;
            SiteIdType tnode = static_cast<SiteIdType>(e1[cedge].node_id[0]);
            int32 tspin = e1[cedge].n_spin[0];
            e1[cedge].node_id[0] = e1[cedge].node_id[1];
            e1[cedge].node_id[1] = tnode;
            e1[cedge].n_spin[0] = e1[cedge].n_spin[1];
            e1[cedge].n_spin[1] = tspin;
          }
          if(index >= numN)
          {
            break; // chain complete; also caps degenerate multi-match passes so burnt_loop cannot overrun
          }
        }
        if(index == passStart)
        {
          break; // degenerate input: the pass matched no edge, so the chain can never close
        }
        chaser = burntLoop[index - 1];
        endNode = static_cast<SiteIdType>(e1[chaser].node_id[1]);
      } while(index < numN);

      if(numN == 3)
      {
        SiteIdType te0 = burntLoop[0];
        SiteIdType te1 = burntLoop[1];
        SiteIdType te2 = burntLoop[2];
        SiteIdType tv0 = static_cast<SiteIdType>(e1[te0].node_id[0]);
        SiteIdType tv1 = static_cast<SiteIdType>(e1[te1].node_id[0]);
        SiteIdType tv2 = static_cast<SiteIdType>(e1[te2].node_id[0]);
        t1[ctid].node_id[0] = tv0;
        t1[ctid].node_id[1] = tv1;
        t1[ctid].node_id[2] = tv2;
        t1[ctid].n_spin[0] = e1[te0].n_spin[0];
        t1[ctid].n_spin[1] = e1[te0].n_spin[1];
        mCubeID[ctid] = mcid;
        ctid++;
      }
      else if(numN > 3)
      {
        int32 numT = numN - 2;
        int32 cnumT = 0;
        int32 front = 0;
        int32 back = numN - 1;
        SiteIdType te0 = burntLoop[front];
        SiteIdType te1 = burntLoop[back];
        SiteIdType tv0 = static_cast<SiteIdType>(e1[te0].node_id[0]);
        SiteIdType tv1 = static_cast<SiteIdType>(e1[te0].node_id[1]);
        SiteIdType tv2 = static_cast<SiteIdType>(e1[te1].node_id[0]);
        t1[ctid].node_id[0] = tv0;
        t1[ctid].node_id[1] = tv1;
        t1[ctid].node_id[2] = tv2;
        t1[ctid].n_spin[0] = e1[te0].n_spin[0];
        t1[ctid].n_spin[1] = e1[te0].n_spin[1];
        mCubeID[ctid] = mcid;
        SiteIdType newNode0 = tv2;
        cnumT++;
        ctid++;
        do
        {
          if((cnumT % 2) != 0)
          {
            front = front + 1;
            SiteIdType ce = burntLoop[front];
            tv0 = static_cast<SiteIdType>(e1[ce].node_id[0]);
            tv1 = static_cast<SiteIdType>(e1[ce].node_id[1]);
            tv2 = newNode0;
            t1[ctid].node_id[0] = tv0;
            t1[ctid].node_id[1] = tv1;
            t1[ctid].node_id[2] = tv2;
            t1[ctid].n_spin[0] = e1[ce].n_spin[0];
            t1[ctid].n_spin[1] = e1[ce].n_spin[1];
            mCubeID[ctid] = mcid;
            newNode0 = tv1;
            cnumT++;
            ctid++;
          }
          else
          {
            back = back - 1;
            SiteIdType ce = burntLoop[back];
            tv0 = static_cast<SiteIdType>(e1[ce].node_id[0]);
            tv1 = static_cast<SiteIdType>(e1[ce].node_id[1]);
            tv2 = newNode0;
            t1[ctid].node_id[0] = tv0;
            t1[ctid].node_id[1] = tv1;
            t1[ctid].node_id[2] = tv2;
            t1[ctid].n_spin[0] = e1[ce].n_spin[0];
            t1[ctid].n_spin[1] = e1[ce].n_spin[1];
            mCubeID[ctid] = mcid;
            newNode0 = tv0;
            cnumT++;
            ctid++;
          }
        } while(cnumT < numT);
      }
    }
  }
  *tout = ctid;
}

/**
 * @brief Generates triangles for a cube with three or more face centers.
 * @param t1 Receives triangle records.
 * @param mCubeID Receives the source cube for each triangle.
 * @param afe Provides cube face-edge indexes.
 * @param v1 Is retained by the legacy call shape and is unused.
 * @param e1 Provides mutable oriented face-edge records.
 * @param nfedge Specifies cube face-edge count.
 * @param afc Provides face-center node indexes.
 * @param nfctr Specifies face-center count.
 * @param tin Specifies the first output triangle index.
 * @param tout Receives the next unused output triangle index.
 * @param ccn Specifies the body-center candidate node.
 * @param tcrd1 Is retained by the legacy call shape and is unused.
 * @param tcrd2 Is retained by the legacy call shape and is unused.
 * @param mcid Specifies the source cube index.
 *
 * Open loops use a fan from the body-center node.
 */
void GetCaseMTriangles(Triangle* t1, SiteIdType* mCubeID, const SiteIdType* afe, const NodeCoords& /*v1*/, Segment* e1, int32 nfedge, const std::array<SiteIdType, 6>& afc, int32 nfctr, int64 tin,
                       int64* tout, SiteIdType ccn, const std::array<float64, 3>& /*tcrd1*/, const std::array<float64, 3>& /*tcrd2*/, SiteIdType mcid)
{

  const FaceEdgeLoops loops = BurnFaceEdgeLoops(afe, e1, nfedge);
  const std::vector<SiteIdType>& burntList = loops.burnt_list;
  const std::vector<int32>& count = loops.count;
  const int32 loopID = loops.loop_id;

  int32 to = 0;
  int32 from = 0;
  int64 ctid = tin;

  for(int32 j1 = 1; j1 < loopID; j1++)
  {
    int32 openL = 0;
    int32 flip = 0;
    SiteIdType startEdge = -1;
    int32 numN = count[j1];
    to = to + numN;
    from = to - numN;
    std::vector<SiteIdType> burntLoop(static_cast<usize>(numN) + 2, 0);

    for(int32 i1 = from; i1 < to; i1++)
    {
      SiteIdType cedge = burntList[i1];
      SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
      SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
      for(int32 n1 = 0; n1 < nfctr; n1++)
      {
        SiteIdType start = afc[n1];
        if(start == cnode1)
        {
          openL = 1;
          startEdge = cedge;
          flip = 0;
        }
        else if(start == cnode2)
        {
          openL = 1;
          startEdge = cedge;
          flip = 1;
        }
      }
    }

    if(openL == 1)
    {
      if(flip == 1)
      {
        SiteIdType tnode = static_cast<SiteIdType>(e1[startEdge].node_id[0]);
        int32 tspin = e1[startEdge].n_spin[0];
        e1[startEdge].node_id[0] = e1[startEdge].node_id[1];
        e1[startEdge].node_id[1] = tnode;
        e1[startEdge].n_spin[0] = e1[startEdge].n_spin[1];
        e1[startEdge].n_spin[1] = tspin;
      }
      burntLoop[0] = startEdge;
      int32 index = 1;
      SiteIdType endNode = static_cast<SiteIdType>(e1[startEdge].node_id[1]);
      SiteIdType chaser = startEdge;
      do
      {
        const int32 passStart = index; // chase-loop guard: detect a pass that fails to extend the chain
        for(int32 n = from; n < to; n++)
        {
          SiteIdType cedge = burntList[n];
          SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
          SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
          if((cedge != chaser) && (endNode == cnode1))
          {
            burntLoop[index] = cedge;
            index++;
          }
          else if((cedge != chaser) && (endNode == cnode2))
          {
            burntLoop[index] = cedge;
            index++;
            SiteIdType tnode = static_cast<SiteIdType>(e1[cedge].node_id[0]);
            int32 tspin = e1[cedge].n_spin[0];
            e1[cedge].node_id[0] = e1[cedge].node_id[1];
            e1[cedge].node_id[1] = tnode;
            e1[cedge].n_spin[0] = e1[cedge].n_spin[1];
            e1[cedge].n_spin[1] = tspin;
          }
          if(index >= numN)
          {
            break; // chain complete; also caps degenerate multi-match passes so burnt_loop cannot overrun
          }
        }
        if(index == passStart)
        {
          break; // degenerate input: the pass matched no edge, so the chain can never close
        }
        chaser = burntLoop[index - 1];
        endNode = static_cast<SiteIdType>(e1[chaser].node_id[1]);
      } while(index < numN);

      // Open loops use a fan from the body-center node.
      for(int32 iii = 0; iii < numN; iii++)
      {
        SiteIdType ce = burntLoop[iii];
        SiteIdType tn0 = static_cast<SiteIdType>(e1[ce].node_id[0]);
        SiteIdType tn1 = static_cast<SiteIdType>(e1[ce].node_id[1]);
        int32 ts0 = e1[ce].n_spin[0];
        int32 ts1 = e1[ce].n_spin[1];
        t1[ctid].node_id[0] = ccn;
        t1[ctid].node_id[1] = tn0;
        t1[ctid].node_id[2] = tn1;
        t1[ctid].n_spin[0] = ts0;
        t1[ctid].n_spin[1] = ts1;
        mCubeID[ctid] = mcid;
        ctid++;
      }
    }
    else
    {
      SiteIdType startEdge2 = burntList[from];
      burntLoop[0] = startEdge2;
      int32 index = 1;
      SiteIdType endNode = static_cast<SiteIdType>(e1[startEdge2].node_id[1]);
      SiteIdType chaser = startEdge2;
      do
      {
        const int32 passStart = index; // chase-loop guard: detect a pass that fails to extend the chain
        for(int32 n = from; n < to; n++)
        {
          SiteIdType cedge = burntList[n];
          SiteIdType cnode1 = static_cast<SiteIdType>(e1[cedge].node_id[0]);
          SiteIdType cnode2 = static_cast<SiteIdType>(e1[cedge].node_id[1]);
          if((cedge != chaser) && (endNode == cnode1))
          {
            burntLoop[index] = cedge;
            index++;
          }
          else if((cedge != chaser) && (endNode == cnode2))
          {
            burntLoop[index] = cedge;
            index++;
            SiteIdType tnode = static_cast<SiteIdType>(e1[cedge].node_id[0]);
            int32 tspin = e1[cedge].n_spin[0];
            e1[cedge].node_id[0] = e1[cedge].node_id[1];
            e1[cedge].node_id[1] = tnode;
            e1[cedge].n_spin[0] = e1[cedge].n_spin[1];
            e1[cedge].n_spin[1] = tspin;
          }
          if(index >= numN)
          {
            break; // chain complete; also caps degenerate multi-match passes so burnt_loop cannot overrun
          }
        }
        if(index == passStart)
        {
          break; // degenerate input: the pass matched no edge, so the chain can never close
        }
        chaser = burntLoop[index - 1];
        endNode = static_cast<SiteIdType>(e1[chaser].node_id[1]);
      } while(index < numN);

      if(numN == 3)
      {
        SiteIdType te0 = burntLoop[0];
        SiteIdType te1 = burntLoop[1];
        SiteIdType te2 = burntLoop[2];
        SiteIdType tv0 = static_cast<SiteIdType>(e1[te0].node_id[0]);
        SiteIdType tv1 = static_cast<SiteIdType>(e1[te1].node_id[0]);
        SiteIdType tv2 = static_cast<SiteIdType>(e1[te2].node_id[0]);
        t1[ctid].node_id[0] = tv0;
        t1[ctid].node_id[1] = tv1;
        t1[ctid].node_id[2] = tv2;
        t1[ctid].n_spin[0] = e1[te0].n_spin[0];
        t1[ctid].n_spin[1] = e1[te0].n_spin[1];
        mCubeID[ctid] = mcid;
        ctid++;
      }
      else if(numN > 3)
      {
        int32 numT = numN - 2;
        int32 cnumT = 0;
        int32 front = 0;
        int32 back = numN - 1;
        SiteIdType te0 = burntLoop[front];
        SiteIdType te1 = burntLoop[back];
        SiteIdType tv0 = static_cast<SiteIdType>(e1[te0].node_id[0]);
        SiteIdType tv1 = static_cast<SiteIdType>(e1[te0].node_id[1]);
        SiteIdType tv2 = static_cast<SiteIdType>(e1[te1].node_id[0]);
        t1[ctid].node_id[0] = tv0;
        t1[ctid].node_id[1] = tv1;
        t1[ctid].node_id[2] = tv2;
        t1[ctid].n_spin[0] = e1[te0].n_spin[0];
        t1[ctid].n_spin[1] = e1[te0].n_spin[1];
        mCubeID[ctid] = mcid;
        SiteIdType newNode0 = tv2;
        cnumT++;
        ctid++;
        do
        {
          if((cnumT % 2) != 0)
          {
            front = front + 1;
            SiteIdType ce = burntLoop[front];
            tv0 = static_cast<SiteIdType>(e1[ce].node_id[0]);
            tv1 = static_cast<SiteIdType>(e1[ce].node_id[1]);
            tv2 = newNode0;
            t1[ctid].node_id[0] = tv0;
            t1[ctid].node_id[1] = tv1;
            t1[ctid].node_id[2] = tv2;
            t1[ctid].n_spin[0] = e1[ce].n_spin[0];
            t1[ctid].n_spin[1] = e1[ce].n_spin[1];
            mCubeID[ctid] = mcid;
            newNode0 = tv1;
            cnumT++;
            ctid++;
          }
          else
          {
            back = back - 1;
            SiteIdType ce = burntLoop[back];
            tv0 = static_cast<SiteIdType>(e1[ce].node_id[0]);
            tv1 = static_cast<SiteIdType>(e1[ce].node_id[1]);
            tv2 = newNode0;
            t1[ctid].node_id[0] = tv0;
            t1[ctid].node_id[1] = tv1;
            t1[ctid].node_id[2] = tv2;
            t1[ctid].n_spin[0] = e1[ce].n_spin[0];
            t1[ctid].n_spin[1] = e1[ce].n_spin[1];
            mCubeID[ctid] = mcid;
            newNode0 = tv0;
            cnumT++;
            ctid++;
          }
        } while(cnumT < numT);
      }
    }
  }
  *tout = ctid;
}

// -----------------------------------------------------------------------------
// Fill the pre-sized triangle array cube-by-cube. Transcribed from
// M3CEntireVolume::get_triangles.
// -----------------------------------------------------------------------------
// Sharp Bounding Box Edges support.
//
// M3C's candidate nodes sit on a half-cell lattice: an edge-midpoint node has cell-centre coordinates on
// two axes and a cell-face coordinate on the third, a face-centre node has one cell-centre coordinate and
// a body centre none. Along a bounding-box edge the marching square straddling it has one real corner and
// three ghost corners, and the case table joins its two edge midpoints with a diagonal: a 45 degree
// chamfer half a cell deep on both walls. The chamfer vertices are exactly the OUTERMOST row of wall
// nodes, because on a wall the only nodes within half a cell of a neighbouring wall are those whose
// cell-centre coordinate lies in the first or last cell along that axis. Snapping that row onto the
// neighbouring wall plane extends both walls to the edge line, where the two rows coincide and are
// merged; the chamfer triangles then reference a repeated node and are dropped.
//
// Everything is decided on the integer half-cell lattice, never on floating-point coordinates, so the pass is
// exact and independent of spacing and origin.
struct HalfCellLattice
{
  const NodeCoords& node_coords;

  // Position of candidate node `id` in half-cell units from the volume origin, i.e. the node's coordinate
  // is origin + u * spacing / 2. The bounding planes are u == 0 and u == 2 * dims; the outermost rows of
  // cell-centre nodes are u == 1 and u == 2 * dims - 1.
  std::array<int64, 3> operator()(SiteIdType id) const
  {
    const SiteCoords& sites = node_coords.sites;
    const usize linear = static_cast<usize>(id / 7);
    const int32 kind = static_cast<int32>(id % 7);
    // Same padded-index decomposition as SiteCoords::operator[] (real cell (0,0,0) is padded (1,1,1)).
    const int64 i = static_cast<int64>(linear % sites.file_dim0) - 1;
    const int64 j = static_cast<int64>((linear / sites.file_dim0) % sites.file_dim1) - 1;
    const int64 k = static_cast<int64>(linear / sites.file_nsp) - 1;
    // Which axes carry the +half-spacing offset for this node kind (see NodeCoords::operator[]).
    const bool offX = (kind == 0 || kind == 3 || kind == 4 || kind == 6);
    const bool offY = (kind == 1 || kind == 3 || kind == 5 || kind == 6);
    const bool offZ = (kind == 2 || kind == 4 || kind == 5 || kind == 6);
    return {2 * i + 1 + (offX ? 1 : 0), 2 * j + 1 + (offY ? 1 : 0), 2 * k + 1 + (offZ ? 1 : 0)};
  }
};

// Result of the sharp-edge pass: coordinate overrides for the nodes it moved (every other node keeps
// nodeCoords[id]) and the number of chamfer triangles it removed.
struct SharpEdgeResult
{
  std::unordered_map<SiteIdType, Node> snapped_coords;
  std::unordered_map<SiteIdType, SiteIdType> merged_into;
  std::unordered_set<SiteIdType> touched;
  int64 num_faces_removed = 0;
};

/**
 * @brief Remaps one triangle and rejects faces collapsed by the sharp-edge pass.
 * @param triangle Receives representative candidate IDs.
 * @param result Supplies node merges and coordinate overrides.
 * @param nodeCoords Supplies coordinates for unchanged candidates.
 * @return True if the remapped triangle survives.
 */
bool RemapSharpEdgeTriangle(Triangle& triangle, const SharpEdgeResult& result, const NodeCoords& nodeCoords)
{
  const auto finalCoord = [&result, &nodeCoords](SiteIdType id) -> Node {
    const auto it = result.snapped_coords.find(id);
    return (it != result.snapped_coords.end()) ? it->second : nodeCoords[id];
  };
  int32 numTouched = 0;
  for(int64& corner : triangle.node_id)
  {
    const auto it = result.merged_into.find(corner);
    if(it != result.merged_into.end())
    {
      corner = it->second;
    }
    if(result.touched.contains(corner))
    {
      numTouched++;
    }
  }
  if(triangle.node_id[0] == triangle.node_id[1] || triangle.node_id[1] == triangle.node_id[2] || triangle.node_id[0] == triangle.node_id[2])
  {
    return false;
  }
  if(numTouched == 3)
  {
    const Node a = finalCoord(triangle.node_id[0]);
    const Node b = finalCoord(triangle.node_id[1]);
    const Node c = finalCoord(triangle.node_id[2]);
    const float64 abx = static_cast<float64>(b.coord[0]) - a.coord[0];
    const float64 aby = static_cast<float64>(b.coord[1]) - a.coord[1];
    const float64 abz = static_cast<float64>(b.coord[2]) - a.coord[2];
    const float64 acx = static_cast<float64>(c.coord[0]) - a.coord[0];
    const float64 acy = static_cast<float64>(c.coord[1]) - a.coord[1];
    const float64 acz = static_cast<float64>(c.coord[2]) - a.coord[2];
    const float64 crossX = aby * acz - abz * acy;
    const float64 crossY = abz * acx - abx * acz;
    const float64 crossZ = abx * acy - aby * acx;
    if(crossX == 0.0 && crossY == 0.0 && crossZ == 0.0)
    {
      return false;
    }
  }
  return true;
}

/**
 * @brief Snaps boundary nodes and removes triangles collapsed along box edges.
 * @tparam NodeTypes Specifies dense or sparse mutable node-type storage.
 * @param triangles Contains surviving triangles and receives the compacted faces.
 * @param mCubeID Contains matching source cubes and receives the compacted cube IDs.
 * @param nodeType Contains exterior-promoted types and receives retired-node markers.
 * @param numCandidateNodes Specifies the dense candidate count when candidateIds is empty.
 * @param nodeCoords Supplies the original node coordinates and half-cell lattice.
 * @param dims Specifies the three image dimensions in cells.
 * @param candidateIds Selects sparse candidates in ascending order, or leaves the dense range selected.
 * @return Coordinate overrides and merge records for output generation.
 * @pre Exterior node promotion is complete, and node compaction has not started.
 */
template <typename NodeTypes>
SharpEdgeResult SharpenBoundingBoxEdges(std::vector<Triangle>& triangles, std::vector<SiteIdType>& mCubeID, NodeTypes& nodeType, SiteIdType numCandidateNodes, const NodeCoords& nodeCoords,
                                        const std::array<usize, 3>& dims, nonstd::span<const SiteIdType> candidateIds = {})
{
  SharpEdgeResult result;
  const HalfCellLattice lattice{nodeCoords};
  const SiteCoords& sites = nodeCoords.sites;
  const std::array<int64, 3> wallHi = {2 * static_cast<int64>(dims[0]), 2 * static_cast<int64>(dims[1]), 2 * static_cast<int64>(dims[2])};
  // Lattice positions packed into one integer for hashing.
  const auto packLattice = [&wallHi](const std::array<int64, 3>& u) -> uint64 { return static_cast<uint64>((u[2] * (wallHi[1] + 1) + u[1]) * (wallHi[0] + 1) + u[0]); };

  // Pass 1: for every boundary node decide its snapped lattice position; nodes landing on the same
  // position are merged into the first (lowest id) one to get there, which keeps the pass deterministic.
  std::unordered_map<uint64, SiteIdType> representativeByPosition;
  auto& mergedInto = result.merged_into;
  const SiteIdType count = candidateIds.empty() ? numCandidateNodes : static_cast<SiteIdType>(candidateIds.size());
  for(SiteIdType index = 0; index < count; index++)
  {
    const SiteIdType id = candidateIds.empty() ? index : candidateIds[static_cast<usize>(index)];
    if(nodeType[static_cast<usize>(id)] < 10)
    {
      continue; // interior node, or unused candidate
    }
    std::array<int64, 3> u = lattice(id);
    bool onWall = false;
    for(usize ax = 0; ax < 3; ax++)
    {
      onWall = onWall || u[ax] == 0 || u[ax] == wallHi[ax];
    }
    if(!onWall)
    {
      continue; // cannot happen for a promoted node; guards the lattice arithmetic
    }
    std::array<bool, 3> snappedAxis = {false, false, false};
    for(usize ax = 0; ax < 3; ax++)
    {
      // A one-cell-thick axis has a single cell-centre row that is half a cell from BOTH of its bounding
      // planes; there is no unambiguous edge to snap it to, so that axis is left chamfered.
      if(dims[ax] < 2)
      {
        continue;
      }
      if(u[ax] == 1)
      {
        u[ax] = 0;
        snappedAxis[ax] = true;
      }
      else if(u[ax] == wallHi[ax] - 1)
      {
        u[ax] = wallHi[ax];
        snappedAxis[ax] = true;
      }
    }
    const auto [it, inserted] = representativeByPosition.try_emplace(packLattice(u), id);
    if(inserted)
    {
      if(snappedAxis[0] || snappedAxis[1] || snappedAxis[2])
      {
        // Keep the node's own floating-point coordinates on the axes that did not move, and put it EXACTLY on the
        // plane value the rest of simplnx derives for the volume bounds on the axes that did.
        Node node = nodeCoords[id];
        for(usize ax = 0; ax < 3; ax++)
        {
          if(snappedAxis[ax])
          {
            node.coord[ax] = (u[ax] == 0) ? sites.origin[ax] : sites.origin[ax] + static_cast<float32>(dims[ax]) * sites.res[ax];
          }
        }
        result.snapped_coords.emplace(id, node);
      }
    }
    else
    {
      const SiteIdType representative = it->second;
      mergedInto.emplace(id, representative);
      nodeType[static_cast<usize>(representative)] = std::max(nodeType[static_cast<usize>(representative)], nodeType[static_cast<usize>(id)]);
      nodeType[static_cast<usize>(id)] = m3_c_node_type::k_Unused;
    }
  }

  if(mergedInto.empty())
  {
    return result;
  }

  // Every node the pass touched (moved or merged into). Used to find the degenerate triangles left on the
  // edge lines, and afterwards to clear any of these nodes no surviving triangle references.
  auto& touched = result.touched;
  for(const auto& [id, node] : result.snapped_coords)
  {
    touched.insert(id);
  }
  for(const auto& [id, representative] : mergedInto)
  {
    touched.insert(representative);
  }

  // Pass 2: remap the triangles' node ids and drop the ones the merge collapsed. A chamfer triangle has
  // two vertices on the same cell of the edge line, so after the merge it repeats a node id. The only
  // other way a triangle can lose its area here is for all three vertices to end up on one edge line
  // (exactly collinear, so the cross product is exactly zero); that is checked only for triangles made
  // entirely of touched nodes, which is the sole place it can arise.
  const int64 nTriangle = static_cast<int64>(triangles.size());
  int64 survivingCount = 0;
  for(int64 i = 0; i < nTriangle; i++)
  {
    Triangle triangle = triangles[static_cast<usize>(i)];
    if(!RemapSharpEdgeTriangle(triangle, result, nodeCoords))
    {
      continue;
    }
    triangles[static_cast<usize>(survivingCount)] = triangle;
    mCubeID[static_cast<usize>(survivingCount)] = mCubeID[static_cast<usize>(i)];
    survivingCount++;
  }
  triangles.resize(static_cast<usize>(survivingCount));
  mCubeID.resize(static_cast<usize>(survivingCount));
  result.num_faces_removed = nTriangle - survivingCount;

  // Pass 3: a touched node is normally still referenced by the wall triangles on either side of the
  // edge, but if every triangle that used it was a chamfer (possible once the Bounding Box Skin prune
  // has removed the walls around it) it is now an orphan and must not be emitted.
  auto orphanCandidates = touched;
  for(const Triangle& triangle : triangles)
  {
    for(const SiteIdType nodeId : triangle.node_id)
    {
      orphanCandidates.erase(nodeId);
    }
  }
  for(const SiteIdType orphan : orphanCandidates)
  {
    nodeType[static_cast<usize>(orphan)] = m3_c_node_type::k_Unused;
    // Coordinate overrides also classify collapsed faces during streamed regeneration.
  }
  return result;
}

// -----------------------------------------------------------------------------
/**
 * @brief Fills pre-sized triangle arrays in cube order.
 * @param p Calculates padded-site coordinates.
 * @param t Receives triangle records.
 * @param mCubeID Receives the source cube for each triangle.
 * @param sq Provides marching-square records.
 * @param v Calculates candidate-node coordinates.
 * @param e Provides mutable oriented face-edge records.
 * @param ns Specifies padded site count.
 * @param nsp Specifies padded sites per Z plane.
 * @param xDim Specifies padded X dimension.
 * @param shouldCancel Stops before later cubes when true.
 */
void GetTriangles(const SiteCoords& p, Triangle* t, SiteIdType* mCubeID, Face* sq, const NodeCoords& v, Segment* e, SiteIdType ns, SiteIdType nsp, int32 xDim, const std::atomic_bool& shouldCancel)
{
  int64 tidIn = 0;
  int64 tidOut = 0;

  for(SiteIdType i = 1; i <= (ns - nsp); i++)
  {
    if(shouldCancel)
    {
      return;
    }
    int32 cubeFlag = 0;
    SiteIdType sqID[6];
    sqID[0] = 3 * (i - 1);
    sqID[1] = 3 * (i - 1) + 1;
    sqID[2] = 3 * (i - 1) + 2;
    sqID[3] = 3 * i + 2;
    sqID[4] = 3 * (i + xDim - 1) + 1;
    sqID[5] = 3 * (i + nsp - 1);
    int32 nFC = 0;
    int32 nFE = 0;
    int32 eff = 0;
    SiteIdType bodyCtr = 7 * (i - 1) + 6;
    std::array<SiteIdType, 6> arrayFC{};
    for(SiteIdType& ii : arrayFC)
    {
      ii = -1;
    }
    int32 fcid = 0;
    for(const SiteIdType tsq : sqID)
    {
      SiteIdType tFCnode = sq[tsq].f_cnode;
      if(tFCnode != -1)
      {
        arrayFC[fcid] = tFCnode;
        fcid++;
      }
      nFE = nFE + sq[tsq].n_edge;
      eff = eff + sq[tsq].effect;
    }
    nFC = fcid;
    if(eff > 0)
    {
      cubeFlag = 1;
    }

    if(cubeFlag == 1 && nFE > 2)
    {
      std::array<float64, 3> coord1{};
      std::array<float64, 3> coord2{};
      for(int32 k = 0; k < 3; k++)
      {
        coord1[k] = p[i].coord[k];
        coord2[k] = p[i + 1 + xDim + nsp].coord[k];
      }
      std::vector<SiteIdType> arrayFE(nFE);
      int32 tindex = 0;
      for(const SiteIdType tsq : sqID)
      {
        int32 tnfe = sq[tsq].n_edge;
        for(int32 i2 = 0; i2 < tnfe; i2++)
        {
          arrayFE[tindex] = sq[tsq].edge_id[i2];
          tindex++;
        }
      }

      if(nFC == 0)
      {
        GetCase0Triangles(t, mCubeID, arrayFE.data(), v, e, nFE, tidIn, &tidOut, coord1, coord2, i);
        tidIn = tidOut;
      }
      else if(nFC == 2)
      {
        GetCase2Triangles(t, mCubeID, arrayFE.data(), v, e, nFE, arrayFC, nFC, tidIn, &tidOut, coord1, coord2, i);
        tidIn = tidOut;
      }
      else if(nFC > 2 && nFC <= 6)
      {
        GetCaseMTriangles(t, mCubeID, arrayFE.data(), v, e, nFE, arrayFC, nFC, tidIn, &tidOut, bodyCtr, coord1, coord2, i);
        tidIn = tidOut;
      }
    }
  }
}

/**
 * @brief Converts a padded site to an original cell index.
 * @param site Specifies the one-based padded site.
 * @param fileDim Specifies padded grid dimensions.
 * @param dims Specifies original grid dimensions.
 * @return Original zero-based cell index, or SIZE_MAX for a ghost site.
 */
usize PaddedSiteToOriginalCell(int64 site, const std::array<usize, 3>& fileDim, const std::array<usize, 3>& dims)
{
  const usize linear = static_cast<usize>(site - 1);
  const usize px = linear % fileDim[0];
  const usize py = (linear / fileDim[0]) % fileDim[1];
  const usize pz = linear / (fileDim[0] * fileDim[1]);
  if(px >= 1 && px <= dims[0] && py >= 1 && py <= dims[1] && pz >= 1 && pz <= dims[2])
  {
    return (pz - 1) * dims[0] * dims[1] + (py - 1) * dims[0] + (px - 1);
  }
  return std::numeric_limits<usize>::max();
}

/**
 * @brief Finds a non-ghost source cell for one working label.
 * @param workLabel Specifies the renumbered Feature Id.
 * @param cubeSite Specifies the cube origin site.
 * @param n Provides cube neighbors.
 * @param point Provides padded Feature Id values.
 * @param fileDim Specifies padded grid dimensions.
 * @param dims Specifies original grid dimensions.
 * @return Original cell index, or SIZE_MAX when the label is exterior.
 */
usize FindSourceCell(int32 workLabel, int64 cubeSite, const NeighborAccessor& n, const int32* point, const std::array<usize, 3>& fileDim, const std::array<usize, 3>& dims)
{
  const Neighbor nb = n[cubeSite]; // cache: 7 neighbors of the cube site read below
  const int64 cornerSites[8] = {cubeSite, nb.neigh_id[1], nb.neigh_id[7], nb.neigh_id[8], nb.neigh_id[18], nb.neigh_id[19], nb.neigh_id[25], nb.neigh_id[26]};
  for(int64 site : cornerSites)
  {
    if(point[site] == workLabel)
    {
      const usize original = PaddedSiteToOriginalCell(site, fileDim, dims);
      if(original != std::numeric_limits<usize>::max())
      {
        return original;
      }
    }
  }
  return std::numeric_limits<usize>::max();
}

/**
 * @brief Finalizes mesh topology, transfers arrays, and repairs winding.
 * @param dataStructure Provides input and output objects.
 * @param inputValues Specifies output paths and options.
 * @param messageHandler Receives progress messages.
 * @param shouldCancel Stops later finalization stages when true.
 * @param triangles Provides generated triangle records.
 * @param mCubeID Provides triangle cube indexes.
 * @param fedges Provides face-edge scratch records.
 * @param nodeType Provides candidate node types.
 * @param point Provides padded Feature Id values.
 * @param nodeCoords Calculates node coordinates.
 * @param neighbors Provides padded-grid neighbors.
 * @param numSites Specifies padded-grid site count.
 * @param fileDim Specifies padded grid dimensions.
 * @param dims Specifies original grid dimensions.
 * @param maxGrainId Specifies the reserved zero-label value.
 * @return Error during output or transfer, or success after cancellation.
 */
Result<> FinalizeMesh(DataStructure& dataStructure, const M3CSurfaceMeshingInputValues* inputValues, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel,
                      std::vector<Triangle>& triangles, std::vector<SiteIdType>& mCubeID, std::vector<Segment>& fedges, std::vector<int8>& nodeType, std::vector<int32>& point,
                      const NodeCoords& nodeCoords, const NeighborAccessor& neighbors, SiteIdType numSites, const std::array<usize, 3>& fileDim, const std::array<usize, 3>& dims, int32 maxGrainId)
{
  const int64 nTriangle = static_cast<int64>(triangles.size());

  // Faces suppressed by the prune below. Stays 0 when the mode is Off, or when the mode is on but
  // nothing matched. Read after the winding-repair pass to decide which (if either) of the two
  // Bounding Box Skin warnings to emit.
  int64 numFacesPruned = 0;

  // Bounding Box Skin option, 'Background-Backed Walls Only' mode: drop faces whose output Face Labels would be {-1, 0}. In the
  // internal representation that is one negative ghost label paired with maxGrainId, which
  // is the renumbered zero-feature (see toFaceLabel below). Pruning the scratch vectors here
  // means the output TriangleGeom is sized from the surviving count and never over-allocated.
  if(inputValues->bounding_box_skin_mode == bounding_box_skin_mode::k_BackgroundBackedWallsOnly)
  {
    messageHandler.sendInfoMessage("Omitting bounding box skin faces...");

    // True when this triangle is a bounding-box wall face backed by background (i.e. its output
    // Face Labels would be {-1, 0}). M3C's single sequential pass over `triangles` (below) is the
    // only place this predicate is evaluated, so -- unlike QuickSurfaceMesh's SkipWallFace and
    // SurfaceNets' SkipPaddingQuad -- there is no second pass it must stay in agreement with.
    const auto skipBackgroundSkinFace = [maxGrainId](const Triangle& triangle) -> bool {
      const int32 spinA = triangle.n_spin[0];
      const int32 spinB = triangle.n_spin[1];
      return (spinA < 0 && spinB == maxGrainId) || (spinB < 0 && spinA == maxGrainId);
    };

    // Count how many triangles will be dropped before allocating droppedNodeIds: pushing onto an
    // unreserved vector here causes dozens of reallocations (and a transient ~1.5x peak) on a
    // representative dataset. This adds a second pass over `triangles`, but it only evaluates the
    // same boolean predicate the compaction loop below already does -- no allocation -- so it is
    // negligible next to the reallocations it avoids.
    int64 numToDrop = 0;
    for(int64 i = 0; i < nTriangle; i++)
    {
      if(skipBackgroundSkinFace(triangles[static_cast<usize>(i)]))
      {
        numToDrop++;
      }
    }

    int64 survivingCount = 0;
    // node_id values touched by a DROPPED triangle, recorded before the in-place compaction below
    // overwrites them. Used to narrow the nodeType clear (see below) to exactly the nodes the prune
    // itself orphaned, at a cost of O(3 * droppedCount) instead of a second full 7*numSites mask.
    std::vector<SiteIdType> droppedNodeIds;
    droppedNodeIds.reserve(static_cast<usize>(3 * numToDrop));
    for(int64 i = 0; i < nTriangle; i++)
    {
      const Triangle& triangle = triangles[static_cast<usize>(i)];
      if(skipBackgroundSkinFace(triangle))
      {
        droppedNodeIds.push_back(triangle.node_id[0]);
        droppedNodeIds.push_back(triangle.node_id[1]);
        droppedNodeIds.push_back(triangle.node_id[2]);
      }
      else
      {
        triangles[static_cast<usize>(survivingCount)] = triangle;
        mCubeID[static_cast<usize>(survivingCount)] = mCubeID[static_cast<usize>(i)];
        survivingCount++;
      }
    }
    triangles.resize(static_cast<usize>(survivingCount));
    mCubeID.resize(static_cast<usize>(survivingCount));
    numFacesPruned = nTriangle - survivingCount;

    // Clear nodeType only for nodes the prune itself orphaned: referenced by a DROPPED triangle and
    // by no SURVIVING triangle. Nodes referenced only by survivors are left untouched, and
    // "pre-existing" candidates that no triangle -- dropped or surviving -- ever referenced are left
    // exactly as they were; the option no longer sweeps up orphan candidates it had no hand in creating.
    if(!droppedNodeIds.empty())
    {
      std::ranges::sort(droppedNodeIds);
      const auto duplicates = std::ranges::unique(droppedNodeIds);
      droppedNodeIds.erase(duplicates.begin(), duplicates.end());

      std::vector<bool> referencedBySurvivor(droppedNodeIds.size(), false);
      for(const auto& triangle : triangles)
      {
        for(const SiteIdType nodeId : triangle.node_id)
        {
          const auto it = std::ranges::lower_bound(droppedNodeIds, nodeId);
          if(it != droppedNodeIds.end() && *it == nodeId)
          {
            referencedBySurvivor[static_cast<usize>(it - droppedNodeIds.begin())] = true;
          }
        }
      }
      for(usize i = 0; i < droppedNodeIds.size(); i++)
      {
        if(!referencedBySurvivor[i])
        {
          nodeType[static_cast<usize>(droppedNodeIds[i])] = m3_c_node_type::k_Unused;
        }
      }
    }
  }

  // Promote surface nodes to their exterior variant (+10). A triangle that borders the outside of the
  // volume has exactly one negative feature label (nSpin[0]*nSpin[1] < 0), so each of its nodes lies on
  // the volume boundary. This is the only output-relevant effect of the legacy triangle-side/inner-edge
  // connectivity pass: the per-triangle edge ids, edgePlace flags, and unique inner-edge list it also
  // built never appear in the output (Triangle Geometry + Face Labels + Node Types), so that machinery
  // has been removed.
  for(auto& triangle : triangles)
  {
    if(triangle.n_spin[0] * triangle.n_spin[1] < 0)
    {
      for(const SiteIdType tn : triangle.node_id)
      {
        if(nodeType[tn] < 10)
        {
          nodeType[tn] = static_cast<int8>(nodeType[tn] + 10);
        }
      }
    }
  }

  // Sharp Bounding Box Edges: snap the outermost wall rows onto the box edges and drop the chamfer
  // triangles (see sharpenBoundingBoxEdges). Runs on the scratch vectors, so the output TriangleGeom is
  // sized from the surviving count exactly as for the skin prune above.
  SharpEdgeResult sharpEdges;
  if(inputValues->sharp_bounding_box_edges)
  {
    messageHandler.sendInfoMessage("Sharpening bounding box edges...");
    sharpEdges = SharpenBoundingBoxEdges(triangles, mCubeID, nodeType, 7 * numSites, nodeCoords, dims);
    messageHandler.sendInfoMessage(fmt::format("Sharpened bounding box edges: removed {} chamfer triangles", sharpEdges.num_faces_removed));
  }

  const int64 nTriangleFinal = static_cast<int64>(triangles.size());

  // The face-edge segments are no longer needed; release before the memory-heavy output + winding stages.
  std::vector<Segment>().swap(fedges);

  if(shouldCancel)
  {
    return {};
  }

  messageHandler.sendInfoMessage("Writing surface mesh...");
  // Node-id compaction without a dense 7*numSites candidate->id map. A candidate's compacted id is simply
  // the number of real nodes (nodeType > 0) that precede it; we answer that from a coarse per-block
  // prefix over nodeType plus a small in-block scan (saves ~3.8 GB at 512^3 vs a uint32 map). This is
  // valid because the prefix is built here, after the skin prune and the sharp-edge pass have cleared
  // the nodes they retire and the surface-node promotion has added +10 to the rest.
  const SiteIdType numCandidateNodes = 7 * numSites;
  constexpr SiteIdType k_NodeBlock = 128;
  const SiteIdType numNodeBlocks = 1 + (numCandidateNodes - 1) / k_NodeBlock;
  std::vector<uint32> nodeBlockBase(static_cast<usize>(numNodeBlocks));
  int64 realNodeRunning = 0;
  for(SiteIdType b = 0; b < numNodeBlocks; b++)
  {
    nodeBlockBase[static_cast<usize>(b)] = static_cast<uint32>(realNodeRunning);
    const SiteIdType lo = b * k_NodeBlock;
    const SiteIdType hi = lo + std::min(k_NodeBlock, numCandidateNodes - lo);
    for(SiteIdType c = lo; c < hi; c++)
    {
      if(nodeType[c] > 0)
      {
        realNodeRunning++;
      }
    }
  }
  const int64 nNodes = realNodeRunning;
  const auto compactedNodeId = [&](SiteIdType c) -> int64 {
    int64 r = nodeBlockBase[static_cast<usize>(c / k_NodeBlock)];
    for(SiteIdType cc = (c / k_NodeBlock) * k_NodeBlock; cc < c; cc++)
    {
      if(nodeType[cc] > 0)
      {
        r++;
      }
    }
    return r;
  };

  auto& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(inputValues->triangle_geometry_path);
  Result<> resizeResult = triangleGeom.resizeVertexList(static_cast<usize>(nNodes));
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = triangleGeom.resizeFaceList(static_cast<usize>(nTriangleFinal));
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = triangleGeom.getVertexAttributeMatrix()->resizeTuples({static_cast<usize>(nNodes)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = triangleGeom.getFaceAttributeMatrix()->resizeTuples({static_cast<usize>(nTriangleFinal)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  auto& vertexStore = triangleGeom.getVertices()->getDataStoreRef();
  auto& triStore = triangleGeom.getFaces()->getDataStoreRef();
  auto& faceLabels = dataStructure.getDataRefAs<Int32ArrayType>(inputValues->face_labels_data_path).getDataStoreRef();
  auto& nodeTypesOut = dataStructure.getDataRefAs<Int8ArrayType>(inputValues->node_types_data_path).getDataStoreRef();
  resizeResult = faceLabels.resizeTuples({static_cast<usize>(nTriangleFinal)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = nodeTypesOut.resizeTuples({static_cast<usize>(nNodes)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  // Emit real candidates in ascending order. This order preserves the legacy
  // compact node numbering without a candidate-to-node map.
  int64 vtxRunning = 0;
  for(SiteIdType i = 0; i < numCandidateNodes; i++)
  {
    if(nodeType[i] > 0)
    {
      const auto snappedIt = sharpEdges.snapped_coords.find(i);
      const Node nodeCoord = (snappedIt != sharpEdges.snapped_coords.end()) ? snappedIt->second : nodeCoords[i];
      vertexStore[static_cast<usize>(vtxRunning) * 3 + 0] = nodeCoord.coord[0];
      vertexStore[static_cast<usize>(vtxRunning) * 3 + 1] = nodeCoord.coord[1];
      vertexStore[static_cast<usize>(vtxRunning) * 3 + 2] = nodeCoord.coord[2];
      nodeTypesOut[static_cast<usize>(vtxRunning)] = nodeType[i];
      vtxRunning++;
    }
  }

  // Triangles: remap to compacted node ids and write the ordered FaceLabels. The smaller label is first
  // because downstream filters require this order. Winding repair uses the same order.
  for(int64 i = 0; i < nTriangleFinal; i++)
  {
    triStore[static_cast<usize>(i) * 3 + 0] = static_cast<IGeometry::MeshIndexType>(compactedNodeId(triangles[i].node_id[0]));
    triStore[static_cast<usize>(i) * 3 + 1] = static_cast<IGeometry::MeshIndexType>(compactedNodeId(triangles[i].node_id[1]));
    triStore[static_cast<usize>(i) * 3 + 2] = static_cast<IGeometry::MeshIndexType>(compactedNodeId(triangles[i].node_id[2]));

    const int32 labelA = ToFaceLabel(triangles[i].n_spin[0], maxGrainId);
    const int32 labelB = ToFaceLabel(triangles[i].n_spin[1], maxGrainId);
    faceLabels[static_cast<usize>(i) * 2 + 0] = (labelA <= labelB) ? labelA : labelB;
    faceLabels[static_cast<usize>(i) * 2 + 1] = (labelA <= labelB) ? labelB : labelA;
  }

  // Transfer selected arrays to both face sides. Each side uses a source cell
  // whose working label matches that side. TupleTransfer skips exterior sides.
  if(!inputValues->selected_cell_data_array_paths.empty() || !inputValues->selected_feature_data_array_paths.empty())
  {
    messageHandler.sendInfoMessage("Transferring attribute arrays to the mesh faces...");
    std::vector<std::shared_ptr<AbstractTupleTransfer>> transfers;
    for(usize i = 0; i < inputValues->selected_cell_data_array_paths.size(); i++)
    {
      AddTupleTransferInstance(dataStructure, inputValues->selected_cell_data_array_paths[i], inputValues->created_data_array_paths[i], transfers);
    }
    const usize numCellArrays = inputValues->selected_cell_data_array_paths.size();
    for(usize i = 0; i < inputValues->selected_feature_data_array_paths.size(); i++)
    {
      AddFeatureTupleTransferInstance(dataStructure, inputValues->selected_feature_data_array_paths[i], inputValues->created_data_array_paths[numCellArrays + i], inputValues->feature_ids_array_path,
                                      transfers);
    }

    for(int64 i = 0; i < nTriangleFinal; i++)
    {
      // Use the FaceLabels order so each transferred component aligns with its label.
      const int32 labelA = ToFaceLabel(triangles[i].n_spin[0], maxGrainId);
      const int32 labelB = ToFaceLabel(triangles[i].n_spin[1], maxGrainId);
      const bool side0IsComp0 = (labelA <= labelB);
      const int32 nSpinComp0 = side0IsComp0 ? triangles[i].n_spin[0] : triangles[i].n_spin[1];
      const int32 nSpinComp1 = side0IsComp0 ? triangles[i].n_spin[1] : triangles[i].n_spin[0];
      const usize cell0 = FindSourceCell(nSpinComp0, mCubeID[i], neighbors, point.data(), fileDim, dims);
      const usize cell1 = FindSourceCell(nSpinComp1, mCubeID[i], neighbors, point.data(), fileDim, dims);
      for(const auto& transfer : transfers)
      {
        transfer->quickSurfaceTransfer(static_cast<usize>(i), cell0, cell1, faceLabels);
      }
    }
  }

  // Winding repair reads only the output geometry and FaceLabels. Release working
  // buffers before adjacency allocation to reduce peak memory.
  std::vector<Triangle>().swap(triangles);
  std::vector<SiteIdType>().swap(mCubeID);
  std::vector<int8>().swap(nodeType);
  std::vector<int32>().swap(point);
  std::vector<uint32>().swap(nodeBlockBase);

  // M3C does not guarantee globally consistent normals. Optional repair uses
  // triangle connectivity to make winding consistent with FaceLabels.
  if(inputValues->repair_triangle_winding)
  {
    messageHandler.sendInfoMessage("Generating connectivity and triangle neighbors...");
    triangleGeom.findElementNeighbors(true);
    const auto optionalId = triangleGeom.getElementNeighborsId();
    if(optionalId.has_value())
    {
      const auto& connectivity = dataStructure.getDataRefAs<IGeometry::ElementDynamicListType>(optionalId.value());
      messageHandler.sendInfoMessage("Repairing windings...");
      Result<> windingResult = meshing_utilities::RepairTriangleWinding(triangleGeom.getFaces()->getDataStoreRef(), connectivity,
                                                                        dataStructure.getDataAs<Int32ArrayType>(inputValues->face_labels_data_path)->getDataStoreRef(), shouldCancel, messageHandler);
      if(const std::optional<DataObject::IdType> containingVertId = triangleGeom.getElementContainingVertId(); containingVertId.has_value())
      {
        dataStructure.removeData(*containingVertId);
      }
      dataStructure.removeData(*optionalId);
      if(windingResult.invalid())
      {
        return windingResult;
      }
    }
  }

  if(inputValues->bounding_box_skin_mode == bounding_box_skin_mode::k_BackgroundBackedWallsOnly)
  {
    // An entirely-background volume has nothing but {-1, 0} faces, so omitting the skin
    // legitimately produces an empty mesh. Report it rather than returning silently. nNodes is
    // expected to be zero here as well (every node was orphaned by the prune and cleared); it is
    // passed through so the warning stays honest if that ever changes.
    if(nTriangleFinal == 0)
    {
      return meshing_utilities::MakeEmptyMeshWarning(
          inputValues->triangle_geometry_path, RequireTupleCount(dataStructure.getDataRefAs<Int32ArrayType>(inputValues->feature_ids_array_path).getNumberOfTuples()), static_cast<usize>(nNodes));
    }
    // A fully-indexed volume (no Feature Id 0) makes the option a no-op: nothing was pruned, and
    // the user otherwise gets byte-identical output with no feedback that the option had no effect.
    if(numFacesPruned == 0)
    {
      return meshing_utilities::MakeNoFacesPrunedWarning(inputValues->triangle_geometry_path);
    }
  }

  return {};
}
} // namespace

namespace nx::core
{
#if SIMPLNX_BUILD_TESTS
std::array<int64, 4> m3c_detail::TriangulateForTesting(const std::array<int64, 4>& nodes)
{
  // Use the same four nodes for a closed loop and an open chain between two face centers.
  std::array<Segment, 4> edges{};
  for(usize i = 0; i < edges.size(); ++i)
  {
    edges[i] = Segment{.node_id = {nodes[i], nodes[(i + 1) % nodes.size()]}, .n_spin = {1, 2}};
  }
  constexpr std::array<SiteIdType, 4> k_EdgeIds = {0, 1, 2, 3};
  // The triangle helpers take the six-entry face-center array of a cube; they read only the first nfctr entries.
  constexpr std::array<SiteIdType, 6> k_Centers = {10, 11, 12, -1, -1, -1};
  const std::array<SiteIdType, 6> endpoints = {nodes.front(), nodes.back(), -1, -1, -1, -1};
  constexpr std::array<float64, 3> k_UnusedCoord = {0.0, 0.0, 0.0};
  const NodeCoords coords{};
  std::array<Triangle, 4> triangles{};
  std::array<SiteIdType, 4> cubes{};
  std::array<SiteIdType, 4> result{};
  int64 end = 0;
  GetCase0Triangles(triangles.data(), cubes.data(), k_EdgeIds.data(), coords, edges.data(), 4, 0, &end, k_UnusedCoord, k_UnusedCoord, 1);
  result[0] = end == 2 ? triangles[1].node_id[2] : -1;
  GetCase2Triangles(triangles.data(), cubes.data(), k_EdgeIds.data(), coords, edges.data(), 3, endpoints, 2, 0, &end, k_UnusedCoord, k_UnusedCoord, 1);
  result[1] = end == 2 ? triangles[1].node_id[2] : -1;
  GetCase2Triangles(triangles.data(), cubes.data(), k_EdgeIds.data(), coords, edges.data(), 4, k_Centers, 2, 0, &end, k_UnusedCoord, k_UnusedCoord, 1);
  result[2] = end == 2 ? triangles[1].node_id[2] : -1;
  GetCaseMTriangles(triangles.data(), cubes.data(), k_EdgeIds.data(), coords, edges.data(), 4, k_Centers, 3, 0, &end, 13, k_UnusedCoord, k_UnusedCoord, 1);
  result[3] = end == 2 ? triangles[1].node_id[2] : -1;
  return result;
}
#endif

M3CSurfaceMeshing::M3CSurfaceMeshing(DataStructure& dataStructure, M3CSurfaceMeshingInputValues* inputValues, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& mesgHandler)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> M3CSurfaceMeshing::operator()()
{
  // Every dynamic cell and mesh array selects the residency path. A selected
  // input or created output can be disk-backed while Feature Ids remain resident.
  std::vector<const IArray*> dispatchTargets;
  const auto appendArray = [this, &dispatchTargets](const DataPath& path) {
    if(const auto* arrayPtr = m_DataStructure.getDataAs<IDataArray>(path); arrayPtr != nullptr)
    {
      dispatchTargets.push_back(arrayPtr);
    }
  };
  appendArray(m_InputValues->feature_ids_array_path);
  appendArray(m_InputValues->node_types_data_path);
  appendArray(m_InputValues->face_labels_data_path);
  for(const auto& path : m_InputValues->selected_cell_data_array_paths)
  {
    appendArray(path);
  }
  for(const auto& path : m_InputValues->created_data_array_paths)
  {
    appendArray(path);
  }
  const auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry_path);
  dispatchTargets.push_back(triangleGeom.getVertices());
  dispatchTargets.push_back(triangleGeom.getFaces());

  const bool usesOutOfCoreStore = AnyOutOfCore(AlgorithmArrayTargets(dispatchTargets));
  const bool useOutOfCorePath = !ForceInCoreAlgorithm() && (usesOutOfCoreStore || ForceOocAlgorithm());
  RecordAlgorithmPathExecution(useOutOfCorePath ? AlgorithmPath::OutOfCore : AlgorithmPath::InCore, usesOutOfCoreStore);

  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto& featureIdsStore = featureIds.getDataStoreRef();
  Result<> sentinelCheck = meshing_utilities::ValidateFeatureIdsAgainstSentinels(featureIdsStore, m_InputValues->feature_ids_array_path, true, m_ShouldCancel, m_MessageHandler);
  if(sentinelCheck.invalid())
  {
    return sentinelCheck;
  }

  // The face transfer reads each selected feature DataArray at a cell's Feature Id. Check the ids against the
  // shortest selected array before either algorithm path changes the mesh.
  const auto& featureArrayPaths = m_InputValues->selected_feature_data_array_paths;
  if(!featureArrayPaths.empty())
  {
    const auto shortestIter = std::ranges::min_element(featureArrayPaths, [this](const DataPath& lhs, const DataPath& rhs) {
      return RequireTupleCount(m_DataStructure.getDataRefAs<IArray>(lhs).getNumberOfTuples()) < RequireTupleCount(m_DataStructure.getDataRefAs<IArray>(rhs).getNumberOfTuples());
    });
    Result<> featureRangeCheck = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, *shortestIter, featureIds, false, m_MessageHandler, &m_ShouldCancel);
    if(featureRangeCheck.invalid())
    {
      for(auto& error : featureRangeCheck.errors())
      {
        if(error.code == k_FeatureIdUpperBound)
        {
          error.code = k_FeatureTransferOutOfRange;
          error.message += ". The number of tuples must be greater than the largest Feature Id.";
        }
      }
      return featureRangeCheck;
    }
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  if(useOutOfCorePath)
  {
    return runOutOfCore(dispatchTargets, usesOutOfCoreStore);
  }

  // Default: the multithreaded sliding-window sweep (runWindowed(parallel=true)). Peak per-site scratch
  // is O(sliceArea) instead of O(volume), and the per-cube work runs across all cores. It is watertight
  // and correct, with byte-identical vertices, FaceLabels, and NodeTypes to the serial path, but a
  // slightly different (still valid) triangulation of the same interfaces -- the legacy per-cube loop
  // triangulation depends on cross-cube edge-flip propagation, which is inherently serial. The parallel
  // output is deterministic (each cube depends only on its own inputs, independent of thread scheduling).
  //
  // Two serial reference paths are kept for validation/debugging, selected via environment variables:
  //   M3C_SERIAL=1        -> runWindowed(false): serial sliding window (same tessellation as legacy)
  //   M3C_WHOLE_VOLUME=1  -> runEntireVolume():  serial whole-volume (O(volume) memory)
  // Both serial paths are byte-identical to each other.

  if(const char* wholeVolPtr = std::getenv("M3C_WHOLE_VOLUME"); wholeVolPtr != nullptr && std::string_view(wholeVolPtr) == "1")
  {
    return runEntireVolume();
  }
  if(const char* serialPtr = std::getenv("M3C_SERIAL"); serialPtr != nullptr && std::string_view(serialPtr) == "1")
  {
    return runWindowed(false);
  }
  return runWindowed(true);
}

Result<> M3CSurfaceMeshing::runOutOfCore(const std::vector<const IArray*>& dispatchTargets, bool usesOutOfCoreStore)
{
  if(dispatchTargets.empty())
  {
    return MakeErrorResult(-90544, "M3C out-of-core dispatch did not receive any dynamic storage targets.");
  }

  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->grid_geom_data_path);
  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto& featureIdsStore = featureIds.getDataStoreRef();
  const SizeVec3Type gridDims = imageGeom.getDimensions();
  const std::array<usize, 3> dims = {gridDims[0], gridDims[1], gridDims[2]};
  if(dims[0] == 0 || dims[1] == 0 || dims[2] == 0)
  {
    return MakeErrorResult(-90546, "M3C out-of-core input dimensions must be positive.");
  }
  const usize cellCount = dims[0] * dims[1] * dims[2];
  // First bounded pass preserves initialize_micro's zero-feature renumbering
  // without retaining a second copy of the cell data. Large bounded batches
  // are heap-backed so this path remains within the default Windows stack.
  constexpr usize k_FeatureIdBulkValues = 65536;
  std::vector<int32> maxScanBuffer(k_FeatureIdBulkValues);
  int32 maxGrainId = 0;
  for(usize offset = 0; offset < cellCount;)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    const usize count = std::min(k_FeatureIdBulkValues, cellCount - offset);
    auto readResult = featureIdsStore.copyIntoBuffer(offset, nonstd::span<int32>(maxScanBuffer.data(), count));
    if(readResult.invalid())
    {
      return readResult;
    }
    for(usize index = 0; index < count; index++)
    {
      maxGrainId = std::max(maxGrainId, maxScanBuffer[index]);
    }
    offset += count;
  }
  if(maxGrainId == std::numeric_limits<int32>::max())
  {
    return MakeErrorResult(-90548, "M3C out-of-core FeatureIds maximum cannot be incremented to reserve the zero feature.");
  }
  maxGrainId++;

  const std::array<usize, 3> fileDim = {dims[0] + 2, dims[1] + 2, dims[2] + 2};
  const SiteIdType numSites = static_cast<SiteIdType>(fileDim[0] * fileDim[1] * fileDim[2]);
  const SiteIdType numSitesPerPlane = static_cast<SiteIdType>(fileDim[0] * fileDim[1]);

  // Four LRU Z slices cover local cube and slice-plane anomaly lookups while keeping the
  // padded ghost shell implicit. The cache also handles the NeighborAccessor's
  // toroidal border indices without materializing a padded volume.
  const usize sourceSliceSize = dims[0] * dims[1];
  std::array<std::vector<int32>, 4> sourceSlices;
  std::array<int64, 4> sourceSliceZ = {-1, -1, -1, -1};
  std::array<uint64, 4> sourceSliceUse{};
  uint64 sourceUseCounter = 0;
  const auto sourceValue = [&](SiteIdType site) -> Result<int32> {
    const usize linear = static_cast<usize>(site - 1);
    const usize x = linear % fileDim[0];
    const usize y = (linear / fileDim[0]) % fileDim[1];
    const usize z = linear / (fileDim[0] * fileDim[1]);
    if(z == 0 || z + 1 == fileDim[2] || y == 0 || y + 1 == fileDim[1] || x == 0 || x + 1 == fileDim[0])
    {
      return {k_GhostLabel};
    }
    const int64 sourceZ = static_cast<int64>(z - 1);
    usize slot = 0;
    while(slot < sourceSlices.size() && sourceSliceZ[slot] != sourceZ)
    {
      slot++;
    }
    if(slot == sourceSlices.size())
    {
      slot = static_cast<usize>(std::ranges::min_element(sourceSliceUse) - sourceSliceUse.begin());
      try
      {
        sourceSlices[slot].resize(sourceSliceSize);
      } catch(const std::bad_alloc&)
      {
        return MakeErrorResult<int32>(-90560, "M3C out-of-core rolling FeatureIds slice allocation failed.");
      }
      const usize sourceOffset = static_cast<usize>(sourceZ) * sourceSliceSize;
      auto readResult = featureIdsStore.copyIntoBuffer(sourceOffset, nonstd::span<int32>(sourceSlices[slot].data(), sourceSliceSize));
      if(readResult.invalid())
      {
        return ConvertInvalidResult<int32>(std::move(readResult));
      }
      sourceSliceZ[slot] = sourceZ;
    }
    sourceSliceUse[slot] = ++sourceUseCounter;
    const int32 value = sourceSlices[slot][(y - 1) * dims[0] + (x - 1)];
    return {value == 0 ? maxGrainId : value};
  };

  const NeighborAccessor neighbors{.ns = numSites, .nsp = numSitesPerPlane, .x_dim = static_cast<int32>(fileDim[0])};
  const FloatVec3Type spacing = imageGeom.getSpacing();
  const FloatVec3Type origin = imageGeom.getOrigin();
  const SiteCoords siteCoords{
      .file_dim0 = fileDim[0], .file_dim1 = fileDim[1], .file_nsp = fileDim[0] * fileDim[1], .res = {spacing[0], spacing[1], spacing[2]}, .origin = {origin[0], origin[1], origin[2]}};
  const NodeCoords nodeCoords{siteCoords};
  const uint64 candidateCount = static_cast<uint64>(7 * numSites);
  const SiteIdType lastCube = numSites - numSitesPerPlane;
  if(lastCube < 0 || static_cast<uint64>(lastCube) == std::numeric_limits<uint64>::max())
  {
    return MakeErrorResult(-90552, "M3C out-of-core cube-count record range overflows.");
  }
  const uint64 cubeRecordCount = static_cast<uint64>(lastCube) + 1;
  auto candidateResult = TemporaryRecordVector<M3CCandidateNodeRecord>::Create(candidateCount, usesOutOfCoreStore, m_ShouldCancel);
  if(candidateResult.invalid())
  {
    return ConvertResult(std::move(candidateResult));
  }
  auto triangleCountResult = TemporaryRecordVector<int64>::Create(cubeRecordCount, usesOutOfCoreStore, m_ShouldCancel);
  if(triangleCountResult.invalid())
  {
    return ConvertResult(std::move(triangleCountResult));
  }
  auto candidateNodes = std::move(candidateResult.value());
  auto triangleCounts = std::move(triangleCountResult.value());
  const M3CCandidateNodeRecord unusedNode{};
  auto fillNodesResult = candidateNodes.store().fill(0, candidateCount, nonstd::span<const std::byte>(reinterpret_cast<const std::byte*>(&unusedNode), sizeof(unusedNode)), m_ShouldCancel);
  if(fillNodesResult.invalid())
  {
    return fillNodesResult;
  }
  const int64 zeroTriangleCount = 0;
  auto fillCountsResult =
      triangleCounts.store().fill(0, cubeRecordCount, nonstd::span<const std::byte>(reinterpret_cast<const std::byte*>(&zeroTriangleCount), sizeof(zeroTriangleCount)), m_ShouldCancel);
  if(fillCountsResult.invalid())
  {
    return fillCountsResult;
  }

  const auto setNodeType = [&](SiteIdType nodeId, int8 type) -> Result<> {
    auto nodeResult = candidateNodes.cache().read(static_cast<uint64>(nodeId), m_ShouldCancel);
    if(nodeResult.invalid())
    {
      return ConvertResult(std::move(nodeResult));
    }
    auto node = nodeResult.value();
    node.type = type;
    return candidateNodes.cache().write(static_cast<uint64>(nodeId), node, m_ShouldCancel);
  };

  // Reconstruct one marching square in fixed local storage. The edge ids are
  // local to the caller; only the candidate-node classification survives pass
  // one and it lives in the external record vector.
  const auto buildSquare = [&](SiteIdType squareId, Face& square, std::array<Segment, 64>& segments, int32& segmentCount, bool writeNodeTypes) -> Result<> {
    square = {};
    for(auto& edge : square.edge_id)
    {
      edge = k_UnusedNodeId;
    }
    square.f_cnode = -1;
    const SiteIdType cubeOrigin = squareId / 3 + 1;
    const int32 squareOrder = static_cast<int32>(squareId % 3);
    const auto corners = SquareCorners(squareId, neighbors);
    std::array<int32, 4> spins{};
    int32 ghostCorners = 0;
    for(int32 index = 0; index < 4; index++)
    {
      auto spinResult = sourceValue(corners[index]);
      if(spinResult.invalid())
      {
        return ConvertResult(std::move(spinResult));
      }
      spins[index] = spinResult.value();
      ghostCorners += spins[index] < 0 ? 1 : 0;
    }
    if(ghostCorners != 4)
    {
      square.effect = 1;
    }
    if(ghostCorners == 4)
    {
      return {};
    }
    int32 squareIndex = GetSquareIndex(spins);
    if(squareIndex == 15)
    {
      int32 neighborCounts[4] = {0, 0, 0, 0};
      for(int32 corner = 0; corner < 4; corner++)
      {
        const Neighbor cornerNeighbors = neighbors[corners[corner]];
        // Match the eight slice-plane neighbors used by treat_anomaly().
        for(int32 neighborIndex = 1; neighborIndex <= 8; neighborIndex++)
        {
          auto neighborSpin = sourceValue(cornerNeighbors.neigh_id[neighborIndex]);
          if(neighborSpin.invalid())
          {
            return ConvertResult(std::move(neighborSpin));
          }
          neighborCounts[corner] += spins[corner] == neighborSpin.value() && neighborSpin.value() > 0 ? 1 : 0;
        }
      }
      int32 minimum = 1000;
      int32 minimumIndex = -1;
      for(int32 corner = 0; corner < 4; corner++)
      {
        if(neighborCounts[corner] < minimum)
        {
          minimum = neighborCounts[corner];
          minimumIndex = corner;
        }
      }
      squareIndex += minimumIndex == 0 || minimumIndex == 2 ? 1 : 0;
    }
    if(squareIndex == 0)
    {
      return {};
    }
    for(int32 edgeIndex = 0; edgeIndex < 8; edgeIndex += 2)
    {
      if(k_EdgeTable2d[squareIndex][edgeIndex] == -1)
      {
        continue;
      }
      const std::array<int32, 2> nodeIndex = {k_EdgeTable2d[squareIndex][edgeIndex], k_EdgeTable2d[squareIndex][edgeIndex + 1]};
      const int32 pixelIndex[2] = {k_NsTable2d[squareIndex][edgeIndex], k_NsTable2d[squareIndex][edgeIndex + 1]};
      std::array<SiteIdType, 2> nodeIds{};
      GetNodes(cubeOrigin, squareOrder, nodeIndex, nodeIds, numSitesPerPlane, static_cast<int32>(fileDim[0]));
      const int32 pixelSpins[2] = {spins[pixelIndex[0]], spins[pixelIndex[1]]};
      if(pixelSpins[0] > 0 || pixelSpins[1] > 0)
      {
        if(segmentCount >= static_cast<int32>(segments.size()))
        {
          return MakeErrorResult(-90561, "M3C out-of-core local square edge buffer overflowed.");
        }
        segments[static_cast<usize>(segmentCount)] = Segment{.node_id = {nodeIds[0], nodeIds[1]}, .n_spin = {pixelSpins[0], pixelSpins[1]}};
        square.edge_id[square.n_edge++] = static_cast<uint32>(segmentCount++);
      }
      else if(writeNodeTypes)
      {
        auto firstResult = setNodeType(nodeIds[0], m3_c_node_type::k_Unused);
        if(firstResult.invalid())
        {
          return firstResult;
        }
        auto secondResult = setNodeType(nodeIds[1], m3_c_node_type::k_Unused);
        if(secondResult.invalid())
        {
          return secondResult;
        }
      }
      for(int32 node = 0; node < 2; node++)
      {
        if(nodeIndex[node] == 4 && (squareIndex == 7 || squareIndex == 11 || squareIndex == 13 || squareIndex == 14 || squareIndex == 19))
        {
          square.f_cnode = nodeIds[node];
        }
        if(writeNodeTypes)
        {
          int8 type = m3_c_node_type::k_Default;
          if(nodeIndex[node] == 4)
          {
            if(squareIndex == 19)
            {
              type = m3_c_node_type::k_QuadPoint;
            }
            else if(squareIndex == 7 || squareIndex == 11 || squareIndex == 13 || squareIndex == 14)
            {
              type = m3_c_node_type::k_TriplePoint;
            }
            else
            {
              continue;
            }
          }
          auto typeResult = setNodeType(nodeIds[node], type);
          if(typeResult.invalid())
          {
            return typeResult;
          }
        }
      }
    }
    return {};
  };

  // Match the legacy edge-stage visitation order when classifying
  // candidate nodes. No resident square/edge vector survives this pass.
  for(SiteIdType squareId = 0; squareId < 3 * numSites; squareId++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    Face square{};
    std::array<Segment, 64> segments{};
    int32 segmentCount = 0;
    auto squareResult = buildSquare(squareId, square, segments, segmentCount, true);
    if(squareResult.invalid())
    {
      return squareResult;
    }
  }

  // A cube references only six squares and at most 24 face edges, so its
  // count is rebuilt locally. Count records preserve the default parallel
  // path's cube indexing/order for the later prefix + generation pass.
  uint64 numFacesPruned = 0;
  uint64 maximumTrianglesPerCube = 0;
  const auto skipBackgroundSkinFace = [maxGrainId](const Triangle& triangle) {
    const int32 spinA = triangle.n_spin[0];
    const int32 spinB = triangle.n_spin[1];
    return (spinA < 0 && spinB == maxGrainId) || (spinB < 0 && spinA == maxGrainId);
  };
  std::vector<Triangle> edgeTriangles;
  std::vector<SiteIdType> edgeCubes;
  const HalfCellLattice lattice{nodeCoords};
  const auto cubeTouchesBoxEdge = [&](SiteIdType cube) {
    const usize linear = static_cast<usize>(cube - 1);
    const std::array<usize, 3> position = {linear % fileDim[0], (linear / fileDim[0]) % fileDim[1], linear / (fileDim[0] * fileDim[1])};
    int32 wallAxes = 0;
    int32 nearWallAxes = 0;
    for(usize axis = 0; axis < 3; axis++)
    {
      wallAxes += (position[axis] == 0 || position[axis] == dims[axis]) ? 1 : 0;
      nearWallAxes += (position[axis] <= 1 || position[axis] >= dims[axis] - 1) ? 1 : 0;
    }
    return wallAxes > 0 && nearWallAxes >= 2;
  };
  const auto touchesBoxEdge = [&](const Triangle& triangle) {
    for(const SiteIdType nodeId : triangle.node_id)
    {
      const auto position = lattice(nodeId);
      int32 wallAxes = 0;
      int32 nearWallAxes = 0;
      for(usize axis = 0; axis < 3; axis++)
      {
        const int64 upper = 2 * static_cast<int64>(dims[axis]);
        const bool onWall = position[axis] == 0 || position[axis] == upper;
        wallAxes += onWall ? 1 : 0;
        nearWallAxes += (onWall || (dims[axis] >= 2 && (position[axis] == 1 || position[axis] == upper - 1))) ? 1 : 0;
      }
      if(wallAxes > 0 && nearWallAxes >= 2)
      {
        return true;
      }
    }
    return false;
  };
  for(SiteIdType cube = 1; cube <= lastCube; cube++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    const SiteIdType squareIds[6] = {3 * (cube - 1), 3 * (cube - 1) + 1, 3 * (cube - 1) + 2, 3 * cube + 2, 3 * (cube + static_cast<SiteIdType>(fileDim[0]) - 1) + 1, 3 * (cube + numSitesPerPlane - 1)};
    std::array<Face, 6> squares{};
    std::array<Segment, 64> segments{};
    int32 segmentCount = 0;
    std::array<SiteIdType, 6> faceCenters = {-1, -1, -1, -1, -1, -1};
    int32 faceCenterCount = 0;
    int32 edgeCount = 0;
    int32 effectiveCount = 0;
    for(int32 square = 0; square < 6; square++)
    {
      auto squareResult = buildSquare(squareIds[square], squares[square], segments, segmentCount, false);
      if(squareResult.invalid())
      {
        return squareResult;
      }
      if(squares[square].f_cnode != -1)
      {
        faceCenters[faceCenterCount++] = squares[square].f_cnode;
      }
      edgeCount += squares[square].n_edge;
      effectiveCount += squares[square].effect;
    }
    if(faceCenterCount >= 3)
    {
      const auto firstCorners = SquareCorners(squareIds[0], neighbors);
      const auto lastCorners = SquareCorners(squareIds[5], neighbors);
      int32 uniqueSpins = 0;
      int32 cubeSpins[8];
      for(int32 index = 0; index < 4; index++)
      {
        auto firstSpin = sourceValue(firstCorners[index]);
        auto lastSpin = sourceValue(lastCorners[index]);
        if(firstSpin.invalid() || lastSpin.invalid())
        {
          return firstSpin.invalid() ? ConvertResult(std::move(firstSpin)) : ConvertResult(std::move(lastSpin));
        }
        cubeSpins[index] = firstSpin.value();
        cubeSpins[index + 4] = lastSpin.value();
      }
      for(int32& cubeSpin : cubeSpins)
      {
        const int32 spin = cubeSpin;
        if(spin != -1)
        {
          uniqueSpins++;
          cubeSpin = -1;
          for(int32& other : cubeSpins)
          {
            if(other == spin)
            {
              other = -1;
            }
          }
        }
      }
      auto bodyResult = setNodeType(7 * (cube - 1) + 6, static_cast<int8>(std::min(uniqueSpins, static_cast<int32>(m3_c_node_type::k_QuadPoint))));
      if(bodyResult.invalid())
      {
        return bodyResult;
      }
    }
    int64 count = 0;
    if(effectiveCount > 0 && edgeCount > 2)
    {
      std::array<SiteIdType, 64> edgeIds{};
      int32 edgeIndex = 0;
      for(const auto& square : squares)
      {
        for(int32 index = 0; index < square.n_edge; index++)
        {
          edgeIds[edgeIndex++] = square.edge_id[index];
        }
      }
      if(faceCenterCount == 0)
      {
        count = GetNumberCase0Triangles(edgeIds.data(), segments.data(), edgeCount);
      }
      else if(faceCenterCount == 2)
      {
        count = GetNumberCase2Triangles(edgeIds.data(), segments.data(), edgeCount, faceCenters, faceCenterCount);
      }
      else if(faceCenterCount > 2 && faceCenterCount <= 6)
      {
        count = GetNumberCaseMTriangles(edgeIds.data(), segments.data(), edgeCount, faceCenters, faceCenterCount);
      }
      maximumTrianglesPerCube = std::max(maximumTrianglesPerCube, static_cast<uint64>(count));

      if((m_InputValues->bounding_box_skin_mode == bounding_box_skin_mode::k_BackgroundBackedWallsOnly || (m_InputValues->sharp_bounding_box_edges && cubeTouchesBoxEdge(cube))) && count > 0)
      {
        std::vector<Triangle> countTriangles(static_cast<usize>(count));
        std::vector<SiteIdType> countCubes(static_cast<usize>(count));
        std::array<float64, 3> c1{};
        std::array<float64, 3> c2{};
        for(int32 component = 0; component < 3; component++)
        {
          c1[component] = siteCoords[cube].coord[component];
          c2[component] = siteCoords[cube + 1 + static_cast<SiteIdType>(fileDim[0]) + numSitesPerPlane].coord[component];
        }
        int64 generatedCount = 0;
        if(faceCenterCount == 0)
        {
          GetCase0Triangles(countTriangles.data(), countCubes.data(), edgeIds.data(), nodeCoords, segments.data(), edgeCount, 0, &generatedCount, c1, c2, cube);
        }
        else if(faceCenterCount == 2)
        {
          GetCase2Triangles(countTriangles.data(), countCubes.data(), edgeIds.data(), nodeCoords, segments.data(), edgeCount, faceCenters, faceCenterCount, 0, &generatedCount, c1, c2, cube);
        }
        else
        {
          GetCaseMTriangles(countTriangles.data(), countCubes.data(), edgeIds.data(), nodeCoords, segments.data(), edgeCount, faceCenters, faceCenterCount, 0, &generatedCount, 7 * (cube - 1) + 6, c1,
                            c2, cube);
        }
        if(generatedCount != count)
        {
          return MakeErrorResult(-90559, "M3C out-of-core pruning generation disagrees with its counted triangle range.");
        }

        int64 survivingCount = 0;
        for(const Triangle& triangle : countTriangles)
        {
          const bool dropTriangle = m_InputValues->bounding_box_skin_mode == bounding_box_skin_mode::k_BackgroundBackedWallsOnly && skipBackgroundSkinFace(triangle);
          const uint8 referenceFlag = dropTriangle ? uint8{1} : uint8{2};
          for(const SiteIdType nodeId : triangle.node_id)
          {
            auto nodeResult = candidateNodes.cache().read(static_cast<uint64>(nodeId), m_ShouldCancel);
            if(nodeResult.invalid())
            {
              return ConvertResult(std::move(nodeResult));
            }
            auto node = nodeResult.value();
            node.prune_references = static_cast<uint8>(node.prune_references | referenceFlag);
            auto writeResult = candidateNodes.cache().write(static_cast<uint64>(nodeId), node, m_ShouldCancel);
            if(writeResult.invalid())
            {
              return writeResult;
            }
          }
          if(dropTriangle)
          {
            numFacesPruned++;
          }
          else
          {
            survivingCount++;
            if(m_InputValues->sharp_bounding_box_edges && touchesBoxEdge(triangle))
            {
              edgeTriangles.push_back(triangle);
              edgeCubes.push_back(cube);
            }
          }
        }
        count = survivingCount;
      }
    }
    auto writeResult = triangleCounts.cache().write(static_cast<uint64>(cube), count, m_ShouldCancel);
    if(writeResult.invalid())
    {
      return writeResult;
    }
  }
  SharpEdgeResult sharpEdges;
  if(m_InputValues->sharp_bounding_box_edges && !edgeTriangles.empty())
  {
    // Only edge-adjacent triangles remain resident. Their count grows with the sum of the three dimensions, not the volume.
    std::unordered_map<SiteIdType, int8> edgeNodeTypes;
    std::unordered_map<SiteIdType, int64> cubeCountChanges;
    for(usize face = 0; face < edgeTriangles.size(); face++)
    {
      const auto& triangle = edgeTriangles[face];
      cubeCountChanges[edgeCubes[face]]--;
      for(const SiteIdType nodeId : triangle.node_id)
      {
        auto [entry, inserted] = edgeNodeTypes.try_emplace(nodeId, 0);
        if(inserted)
        {
          auto node = candidateNodes.cache().read(static_cast<uint64>(nodeId), m_ShouldCancel);
          if(node.invalid())
          {
            return ConvertResult(std::move(node));
          }
          entry->second = node.value().type;
        }
        if((triangle.n_spin[0] < 0) != (triangle.n_spin[1] < 0) && entry->second < 10)
        {
          entry->second = static_cast<int8>(entry->second + 10);
        }
      }
    }
    std::vector<SiteIdType> edgeNodeIds;
    edgeNodeIds.reserve(edgeNodeTypes.size());
    for(const auto& [nodeId, type] : edgeNodeTypes)
    {
      edgeNodeIds.push_back(nodeId);
    }
    // Ascending candidate order preserves the in-core representative and vertex ordering.
    std::ranges::sort(edgeNodeIds);
    sharpEdges = SharpenBoundingBoxEdges(edgeTriangles, edgeCubes, edgeNodeTypes, 0, nodeCoords, dims, nonstd::span<const SiteIdType>(edgeNodeIds));
    for(const SiteIdType cube : edgeCubes)
    {
      cubeCountChanges[cube]++;
    }
    for(const auto& [cube, change] : cubeCountChanges)
    {
      auto count = triangleCounts.cache().read(static_cast<uint64>(cube), m_ShouldCancel);
      if(count.invalid())
      {
        return ConvertResult(std::move(count));
      }
      auto write = triangleCounts.cache().write(static_cast<uint64>(cube), count.value() + change, m_ShouldCancel);
      if(write.invalid())
      {
        return write;
      }
    }
    for(const auto& [nodeId, type] : edgeNodeTypes)
    {
      auto node = candidateNodes.cache().read(static_cast<uint64>(nodeId), m_ShouldCancel);
      if(node.invalid())
      {
        return ConvertResult(std::move(node));
      }
      auto record = node.value();
      record.type = type;
      auto write = candidateNodes.cache().write(static_cast<uint64>(nodeId), record, m_ShouldCancel);
      if(write.invalid())
      {
        return write;
      }
    }
  }
  std::vector<Triangle>().swap(edgeTriangles);
  std::vector<SiteIdType>().swap(edgeCubes);
  auto flushNodesResult = candidateNodes.flush(m_ShouldCancel);
  if(flushNodesResult.invalid())
  {
    return flushNodesResult;
  }
  auto flushCountsResult = triangleCounts.flush(m_ShouldCancel);
  if(flushCountsResult.invalid())
  {
    return flushCountsResult;
  }

  // Convert counts in place to the 1-based deterministic cube offsets used by
  // the parallel path. The values remain in external storage for pass 2.
  uint64 triangleTotal = 0;
  for(SiteIdType cube = 1; cube <= lastCube; cube++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    auto countResult = triangleCounts.cache().read(static_cast<uint64>(cube), m_ShouldCancel);
    if(countResult.invalid())
    {
      return ConvertResult(std::move(countResult));
    }
    const int64 count = countResult.value();
    if(count < 0 || static_cast<uint64>(count) > static_cast<uint64>(std::numeric_limits<int64>::max()) - triangleTotal ||
       triangleTotal > static_cast<uint64>(std::numeric_limits<usize>::max()) - static_cast<uint64>(count))
    {
      return MakeErrorResult(-90553, "M3C out-of-core triangle count or offset overflows its output range.");
    }
    auto offsetResult = triangleCounts.cache().write(static_cast<uint64>(cube), static_cast<int64>(triangleTotal), m_ShouldCancel);
    if(offsetResult.invalid())
    {
      return offsetResult;
    }
    triangleTotal += static_cast<uint64>(count);
  }
  auto offsetFlushResult = triangleCounts.flush(m_ShouldCancel);
  if(offsetFlushResult.invalid())
  {
    return offsetFlushResult;
  }

  // Candidate IDs compact in ascending candidate order, exactly matching the
  // original assign_new_nodeID traversal. Vertex/NodeTypes output waits until
  // generation has marked exterior nodes.
  uint64 nodeTotal = 0;
  for(uint64 candidate = 0; candidate < candidateCount; candidate++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    auto nodeResult = candidateNodes.cache().read(candidate, m_ShouldCancel);
    if(nodeResult.invalid())
    {
      return ConvertResult(std::move(nodeResult));
    }
    auto node = nodeResult.value();
    bool nodeChanged = false;
    if(m_InputValues->bounding_box_skin_mode == bounding_box_skin_mode::k_BackgroundBackedWallsOnly && node.prune_references == uint8{1} && node.type > 0)
    {
      node.type = m3_c_node_type::k_Unused;
      nodeChanged = true;
    }
    if(node.type > 0)
    {
      if(nodeTotal >= static_cast<uint64>(std::numeric_limits<usize>::max()))
      {
        return MakeErrorResult(-90554, "M3C out-of-core compacted node count overflows its output range.");
      }
      node.compact_id = nodeTotal++;
      nodeChanged = true;
    }
    if(nodeChanged)
    {
      auto writeResult = candidateNodes.cache().write(candidate, node, m_ShouldCancel);
      if(writeResult.invalid())
      {
        return writeResult;
      }
    }
  }
  auto compactFlushResult = candidateNodes.flush(m_ShouldCancel);
  if(compactFlushResult.invalid())
  {
    return compactFlushResult;
  }

  auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry_path);
  Result<> resizeResult = triangleGeom.resizeVertexList(static_cast<usize>(nodeTotal));
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = triangleGeom.resizeFaceList(static_cast<usize>(triangleTotal));
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = triangleGeom.getVertexAttributeMatrix()->resizeTuples({static_cast<usize>(nodeTotal)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = triangleGeom.getFaceAttributeMatrix()->resizeTuples({static_cast<usize>(triangleTotal)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  auto& faceStore = triangleGeom.getFaces()->getDataStoreRef();
  auto& faceLabelsStore = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->face_labels_data_path).getDataStoreRef();
  auto& nodeTypesStore = m_DataStructure.getDataRefAs<Int8ArrayType>(m_InputValues->node_types_data_path).getDataStoreRef();
  resizeResult = faceLabelsStore.resizeTuples({static_cast<usize>(triangleTotal)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = nodeTypesStore.resizeTuples({static_cast<usize>(nodeTotal)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  std::vector<std::shared_ptr<AbstractTupleTransfer>> transfers;
  for(usize index = 0; index < m_InputValues->selected_cell_data_array_paths.size(); index++)
  {
    AddTupleTransferInstance(m_DataStructure, m_InputValues->selected_cell_data_array_paths[index], m_InputValues->created_data_array_paths[index], transfers);
  }
  const usize cellArrayCount = m_InputValues->selected_cell_data_array_paths.size();
  for(usize index = 0; index < m_InputValues->selected_feature_data_array_paths.size(); index++)
  {
    AddFeatureTupleTransferInstance(m_DataStructure, m_InputValues->selected_feature_data_array_paths[index], m_InputValues->created_data_array_paths[cellArrayCount + index],
                                    m_InputValues->feature_ids_array_path, transfers);
  }
  const auto sourceCell = [&](int32 label, SiteIdType cube) -> Result<usize> {
    const Neighbor n = neighbors[cube];
    const SiteIdType corners[8] = {cube, n.neigh_id[1], n.neigh_id[7], n.neigh_id[8], n.neigh_id[18], n.neigh_id[19], n.neigh_id[25], n.neigh_id[26]};
    for(SiteIdType site : corners)
    {
      auto value = sourceValue(site);
      if(value.invalid())
      {
        return ConvertInvalidResult<usize>(std::move(value));
      }
      if(value.value() == label)
      {
        const usize linear = static_cast<usize>(site - 1);
        const usize x = linear % fileDim[0];
        const usize y = (linear / fileDim[0]) % fileDim[1];
        const usize z = linear / (fileDim[0] * fileDim[1]);
        if(x >= 1 && x <= dims[0] && y >= 1 && y <= dims[1] && z >= 1 && z <= dims[2])
        {
          return {(z - 1) * sourceSliceSize + (y - 1) * dims[0] + (x - 1)};
        }
      }
    }
    return {std::numeric_limits<usize>::max()};
  };

  constexpr usize k_FaceBatch = 16384;
  std::vector<IGeometry::MeshIndexType> faceValues(k_FaceBatch * 3);
  std::vector<int32> labelValues(k_FaceBatch * 2);
  std::vector<QuickSurfaceTransferData> transferValues(k_FaceBatch);
  const usize localCapacity = std::max<usize>(1, static_cast<usize>(maximumTrianglesPerCube));
  std::vector<Triangle> localTriangles(localCapacity);
  std::vector<SiteIdType> localCubes(localCapacity);
  for(SiteIdType cube = 1; cube <= lastCube; cube++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    auto offset = triangleCounts.cache().read(static_cast<uint64>(cube), m_ShouldCancel);
    if(offset.invalid())
    {
      return ConvertResult(std::move(offset));
    }
    const usize destination = static_cast<usize>(offset.value());
    const SiteIdType squareIds[6] = {3 * (cube - 1), 3 * (cube - 1) + 1, 3 * (cube - 1) + 2, 3 * cube + 2, 3 * (cube + static_cast<SiteIdType>(fileDim[0]) - 1) + 1, 3 * (cube + numSitesPerPlane - 1)};
    std::array<Face, 6> squares{};
    std::array<Segment, 64> segments{};
    std::array<SiteIdType, 64> edgeIds{};
    std::array<SiteIdType, 6> centers = {-1, -1, -1, -1, -1, -1};
    int32 segmentCount = 0;
    int32 edgeCount = 0;
    int32 centerCount = 0;
    int32 effectiveCount = 0;
    for(int32 square = 0; square < 6; square++)
    {
      auto result = buildSquare(squareIds[square], squares[square], segments, segmentCount, false);
      if(result.invalid())
      {
        return result;
      }
      if(squares[square].f_cnode != -1)
      {
        centers[centerCount++] = squares[square].f_cnode;
      }
      effectiveCount += squares[square].effect;
      for(int32 edge = 0; edge < squares[square].n_edge; edge++)
      {
        edgeIds[edgeCount++] = squares[square].edge_id[edge];
      }
    }
    usize generated = 0;
    if(effectiveCount > 0 && edgeCount > 2)
    {
      std::array<float64, 3> c1{};
      std::array<float64, 3> c2{};
      for(int32 component = 0; component < 3; component++)
      {
        c1[component] = siteCoords[cube].coord[component];
        c2[component] = siteCoords[cube + 1 + static_cast<SiteIdType>(fileDim[0]) + numSitesPerPlane].coord[component];
      }
      int64 end = 0;
      if(centerCount == 0)
      {
        GetCase0Triangles(localTriangles.data(), localCubes.data(), edgeIds.data(), nodeCoords, segments.data(), edgeCount, 0, &end, c1, c2, cube);
      }
      else if(centerCount == 2)
      {
        GetCase2Triangles(localTriangles.data(), localCubes.data(), edgeIds.data(), nodeCoords, segments.data(), edgeCount, centers, centerCount, 0, &end, c1, c2, cube);
      }
      else if(centerCount > 2)
      {
        GetCaseMTriangles(localTriangles.data(), localCubes.data(), edgeIds.data(), nodeCoords, segments.data(), edgeCount, centers, centerCount, 0, &end, 7 * (cube - 1) + 6, c1, c2, cube);
      }
      generated = static_cast<usize>(end);
    }
    if(m_InputValues->bounding_box_skin_mode == bounding_box_skin_mode::k_BackgroundBackedWallsOnly)
    {
      usize survivingCount = 0;
      for(usize index = 0; index < generated; index++)
      {
        if(!skipBackgroundSkinFace(localTriangles[index]))
        {
          localTriangles[survivingCount] = localTriangles[index];
          localCubes[survivingCount] = localCubes[index];
          survivingCount++;
        }
      }
      generated = survivingCount;
    }
    if(m_InputValues->sharp_bounding_box_edges)
    {
      usize survivingCount = 0;
      for(usize index = 0; index < generated; index++)
      {
        Triangle triangle = localTriangles[index];
        if(RemapSharpEdgeTriangle(triangle, sharpEdges, nodeCoords))
        {
          localTriangles[survivingCount] = triangle;
          localCubes[survivingCount] = localCubes[index];
          survivingCount++;
        }
      }
      generated = survivingCount;
    }
    uint64 expectedEnd = triangleTotal;
    if(cube != lastCube)
    {
      auto nextOffset = triangleCounts.cache().read(static_cast<uint64>(cube + 1), m_ShouldCancel);
      if(nextOffset.invalid() || nextOffset.value() < 0)
      {
        return nextOffset.invalid() ? ConvertResult(std::move(nextOffset)) : MakeErrorResult(-90558, "M3C out-of-core triangle offset is negative.");
      }
      expectedEnd = static_cast<uint64>(nextOffset.value());
    }
    if(generated > localCapacity || expectedEnd < static_cast<uint64>(destination) || generated != expectedEnd - static_cast<uint64>(destination))
    {
      return MakeErrorResult(-90555, "M3C out-of-core generation disagrees with its counted triangle range.");
    }
    for(usize start = 0; start < generated; start += k_FaceBatch)
    {
      const usize count = std::min(k_FaceBatch, generated - start);
      for(usize local = 0; local < count; local++)
      {
        const Triangle& triangle = localTriangles[start + local];
        for(int32 vertex = 0; vertex < 3; vertex++)
        {
          auto nodeResult = candidateNodes.cache().read(static_cast<uint64>(triangle.node_id[vertex]), m_ShouldCancel);
          if(nodeResult.invalid() || nodeResult.value().type <= 0)
          {
            return nodeResult.invalid() ? ConvertResult(std::move(nodeResult)) : MakeErrorResult(-90556, "M3C out-of-core triangle references an unused candidate node.");
          }
          auto node = nodeResult.value();
          if((triangle.n_spin[0] < 0) != (triangle.n_spin[1] < 0) && node.type < 10)
          {
            node.type = static_cast<int8>(node.type + 10);
            auto write = candidateNodes.cache().write(static_cast<uint64>(triangle.node_id[vertex]), node, m_ShouldCancel);
            if(write.invalid())
            {
              return write;
            }
          }
          faceValues[local * 3 + vertex] = static_cast<IGeometry::MeshIndexType>(node.compact_id);
        }
        const int32 a = ToFaceLabel(triangle.n_spin[0], maxGrainId);
        const int32 b = ToFaceLabel(triangle.n_spin[1], maxGrainId);
        const bool aFirst = a <= b;
        labelValues[local * 2] = aFirst ? a : b;
        labelValues[local * 2 + 1] = aFirst ? b : a;
        auto first = sourceCell(aFirst ? triangle.n_spin[0] : triangle.n_spin[1], cube);
        auto second = sourceCell(aFirst ? triangle.n_spin[1] : triangle.n_spin[0], cube);
        if(first.invalid() || second.invalid())
        {
          return first.invalid() ? ConvertResult(std::move(first)) : ConvertResult(std::move(second));
        }
        transferValues[local] = {.face_index = destination + start + local,
                                 .firstc_index = first.value(),
                                 .secondc_index = second.value(),
                                 .face_label0 = labelValues[local * 2],
                                 .face_label1 = labelValues[local * 2 + 1]};
      }
      auto faceWrite = faceStore.copyFromBuffer((destination + start) * 3, nonstd::span<const IGeometry::MeshIndexType>(faceValues.data(), count * 3));
      auto labelWrite = faceLabelsStore.copyFromBuffer((destination + start) * 2, nonstd::span<const int32>(labelValues.data(), count * 2));
      if(faceWrite.invalid() || labelWrite.invalid())
      {
        return faceWrite.invalid() ? faceWrite : labelWrite;
      }
      for(const auto& transfer : transfers)
      {
        auto result = transfer->quickSurfaceTransferBatch(nonstd::span<const QuickSurfaceTransferData>(transferValues.data(), count));
        if(result.invalid())
        {
          return result;
        }
      }
    }
  }
  auto promotionFlush = candidateNodes.flush(m_ShouldCancel);
  if(promotionFlush.invalid())
  {
    return promotionFlush;
  }

  auto& vertexStore = triangleGeom.getVertices()->getDataStoreRef();
  constexpr usize k_VertexBatch = 16384;
  std::vector<float32> vertexValues(k_VertexBatch * 3);
  std::vector<int8> typeValues(k_VertexBatch);
  for(uint64 candidate = 0; candidate < candidateCount;)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    const uint64 end = std::min(candidateCount, candidate + static_cast<uint64>(k_VertexBatch));
    usize count = 0;
    uint64 firstCompact = 0;
    for(uint64 current = candidate; current < end; current++)
    {
      auto nodeResult = candidateNodes.cache().read(current, m_ShouldCancel);
      if(nodeResult.invalid())
      {
        return ConvertResult(std::move(nodeResult));
      }
      const auto& node = nodeResult.value();
      if(node.type > 0)
      {
        if(count == 0)
        {
          firstCompact = node.compact_id;
        }
        const auto snapped = sharpEdges.snapped_coords.find(static_cast<SiteIdType>(current));
        const Node coordinate = snapped == sharpEdges.snapped_coords.end() ? nodeCoords[static_cast<SiteIdType>(current)] : snapped->second;
        vertexValues[count * 3] = coordinate.coord[0];
        vertexValues[count * 3 + 1] = coordinate.coord[1];
        vertexValues[count * 3 + 2] = coordinate.coord[2];
        typeValues[count++] = node.type;
      }
    }
    if(count > 0)
    {
      auto vertexWrite = vertexStore.copyFromBuffer(firstCompact * 3, nonstd::span<const float32>(vertexValues.data(), count * 3));
      auto typeWrite = nodeTypesStore.copyFromBuffer(firstCompact, nonstd::span<const int8>(typeValues.data(), count));
      if(vertexWrite.invalid() || typeWrite.invalid())
      {
        return vertexWrite.invalid() ? vertexWrite : typeWrite;
      }
    }
    candidate = end;
  }
  if(m_InputValues->repair_triangle_winding)
  {
    auto& ioCollection = data_store_utilities::GetIOCollection();
    if(ioCollection.hasExternalSortCapability() && ioCollection.hasTemporaryRecordStoreCapability())
    {
      auto result = meshing_utilities::RepairTriangleWindingExternal(faceStore, faceLabelsStore, m_ShouldCancel, m_MessageHandler);
      if(result.invalid())
      {
        return result;
      }
    }
    else if(usesOutOfCoreStore)
    {
      return MakeErrorResult(-90557, "M3C out-of-core winding repair requires external-sort and temporary-record-store providers.");
    }
    else
    {
      triangleGeom.findElementNeighbors(true);
      const auto optionalId = triangleGeom.getElementNeighborsId();
      if(optionalId.has_value())
      {
        const auto& connectivity = m_DataStructure.getDataRefAs<IGeometry::ElementDynamicListType>(optionalId.value());
        auto result = meshing_utilities::RepairTriangleWinding(faceStore, connectivity, faceLabelsStore, m_ShouldCancel, m_MessageHandler);
        m_DataStructure.removeData(triangleGeom.getElementContainingVertId().value());
        m_DataStructure.removeData(triangleGeom.getElementNeighborsId().value());
        if(result.invalid())
        {
          return result;
        }
      }
    }
  }
  if(m_InputValues->bounding_box_skin_mode == bounding_box_skin_mode::k_BackgroundBackedWallsOnly)
  {
    if(triangleTotal == 0)
    {
      return meshing_utilities::MakeEmptyMeshWarning(m_InputValues->triangle_geometry_path, RequireTupleCount(featureIds.getNumberOfTuples()), static_cast<usize>(nodeTotal));
    }
    if(numFacesPruned == 0)
    {
      return meshing_utilities::MakeNoFacesPrunedWarning(m_InputValues->triangle_geometry_path);
    }
  }
  return {};
}

Result<> M3CSurfaceMeshing::runEntireVolume()
{
  // M3C node coordinates require the uniform spacing of ImageGeom.
  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->grid_geom_data_path);
  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto& featureIdsStore = featureIds.getDataStoreRef();

  SizeVec3Type gridDims = imageGeom.getDimensions();
  std::array<usize, 3> dims = {gridDims[0], gridDims[1], gridDims[2]};
  const FloatVec3Type spacing = imageGeom.getSpacing();
  const FloatVec3Type imgOrigin = imageGeom.getOrigin();
  const float32 res[3] = {spacing[0], spacing[1], spacing[2]};
  const float32 origin[3] = {imgOrigin[0], imgOrigin[1], imgOrigin[2]};

  // NX inputs do not include an exterior layer. Add one for surface closure.
  constexpr bool k_AddSurfaceLayer = true;
  std::array<usize, 3> fileDim = {dims[0] + 2, dims[1] + 2, dims[2] + 2};
  const usize totalPoints = fileDim[0] * fileDim[1] * fileDim[2];
  // SiteId supports grids with more than 2^31 voxels. The 32-bit edge and node
  // storage still limits mesh size to approximately 2^32 elements.
  const SiteIdType numSites = static_cast<SiteIdType>(totalPoints);
  const SiteIdType numSitesPerPlane = static_cast<SiteIdType>(fileDim[0] * fileDim[1]);

  // Read Feature Ids directly into the padded grid. Zero-label renumbering changes
  // only this working copy.
  m_MessageHandler.sendInfoMessage("Initializing working grid and ghost layer...");
  std::vector<int32> point(totalPoints + 1, 0);
  const int32 maxGrainId = InitializeMicro(k_AddSurfaceLayer, dims, fileDim, featureIdsStore, point.data());

  // Calculate coordinates and neighbors on demand to avoid three full-volume arrays.
  const SiteCoords siteCoords{.file_dim0 = fileDim[0], .file_dim1 = fileDim[1], .file_nsp = fileDim[0] * fileDim[1], .res = {res[0], res[1], res[2]}, .origin = {origin[0], origin[1], origin[2]}};
  const NodeCoords nodeCoords{siteCoords};
  const NeighborAccessor neighbors{.ns = numSites, .nsp = numSitesPerPlane, .x_dim = static_cast<int32>(fileDim[0])};

  // Each site owns top, back, and left squares. Seven candidate node types start unused.
  m_MessageHandler.sendInfoMessage("Initializing candidate nodes and squares...");
  std::vector<Face> squares(static_cast<usize>(3) * numSites);
  std::vector<int8> nodeType(static_cast<usize>(7) * numSites, 0);
  InitializeSquares(squares.data(), numSites);

  if(m_ShouldCancel)
  {
    return {};
  }

  // Count face edges before their exact allocation.
  m_MessageHandler.sendInfoMessage("Counting face edges...");
  const int64 nFEdge = GetNumberFEdges(squares.data(), point.data(), neighbors, numSites, m_ShouldCancel);

  m_MessageHandler.sendInfoMessage("Finding nodes and edges on each square...");
  std::vector<Segment> fedges(static_cast<usize>(nFEdge < 0 ? 0 : nFEdge));
  GetNodesFEdges(squares.data(), point.data(), neighbors, nodeType.data(), fedges.data(), numSites, numSitesPerPlane, static_cast<int32>(fileDim[0]), m_ShouldCancel);

  if(m_ShouldCancel)
  {
    return {};
  }

  // Count triangles before their exact allocation.
  m_MessageHandler.sendInfoMessage("Counting triangles...");
  const int64 nTriangle = GetNumberTriangles(point.data(), squares.data(), neighbors, nodeType.data(), fedges.data(), numSites, numSitesPerPlane, static_cast<int32>(fileDim[0]), m_ShouldCancel);

  m_MessageHandler.sendInfoMessage("Generating triangles...");
  std::vector<Triangle> triangles(static_cast<usize>(nTriangle < 0 ? 0 : nTriangle));
  std::vector<SiteIdType> mCubeID(static_cast<usize>(nTriangle < 0 ? 0 : nTriangle), 0);
  GetTriangles(siteCoords, triangles.data(), mCubeID.data(), squares.data(), nodeCoords, fedges.data(), numSites, numSitesPerPlane, static_cast<int32>(fileDim[0]), m_ShouldCancel);

  if(m_ShouldCancel)
  {
    return {};
  }

  return FinalizeMesh(m_DataStructure, m_InputValues, m_MessageHandler, m_ShouldCancel, triangles, mCubeID, fedges, nodeType, point, nodeCoords, neighbors, numSites, fileDim, dims, maxGrainId);
}

Result<> M3CSurfaceMeshing::runWindowed(bool parallel)
{
  // The sliding window keeps marching-square scratch to two Z slices. Serial
  // execution matches runEntireVolume. Parallel execution can change triangulation.
  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->grid_geom_data_path);
  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto& featureIdsStore = featureIds.getDataStoreRef();

  SizeVec3Type gridDims = imageGeom.getDimensions();
  std::array<usize, 3> dims = {gridDims[0], gridDims[1], gridDims[2]};
  const FloatVec3Type spacing = imageGeom.getSpacing();
  const FloatVec3Type imgOrigin = imageGeom.getOrigin();
  const float32 res[3] = {spacing[0], spacing[1], spacing[2]};
  const float32 origin[3] = {imgOrigin[0], imgOrigin[1], imgOrigin[2]};

  constexpr bool k_AddSurfaceLayer = true;
  std::array<usize, 3> fileDim = {dims[0] + 2, dims[1] + 2, dims[2] + 2};
  const usize totalPoints = fileDim[0] * fileDim[1] * fileDim[2];
  const SiteIdType numSites = static_cast<SiteIdType>(totalPoints);
  const SiteIdType numSitesPerPlane = static_cast<SiteIdType>(fileDim[0] * fileDim[1]);
  const int32 xDim = static_cast<int32>(fileDim[0]);

  m_MessageHandler.sendInfoMessage("Initializing working grid and ghost layer...");
  std::vector<int32> point(totalPoints + 1, 0);
  const int32 maxGrainId = InitializeMicro(k_AddSurfaceLayer, dims, fileDim, featureIdsStore, point.data());

  const SiteCoords siteCoords{.file_dim0 = fileDim[0], .file_dim1 = fileDim[1], .file_nsp = fileDim[0] * fileDim[1], .res = {res[0], res[1], res[2]}, .origin = {origin[0], origin[1], origin[2]}};
  const NodeCoords nodeCoords{siteCoords};
  const NeighborAccessor neighbors{.ns = numSites, .nsp = numSitesPerPlane, .x_dim = xDim};

  // Mesh-scale vectors grow with output size. Only per-site squares are windowed.
  // Face edges reserve once from an early rate estimate. Triangles and cube IDs
  // resize once after the first pass counts their exact size.
  std::vector<int8> nodeType(static_cast<usize>(7) * numSites, 0);
  std::vector<Segment> fedges;
  std::vector<Triangle> triangles;
  std::vector<SiteIdType> mCubeID;

  // The square window holds two Z slices. It slides one slice as the cube sweep
  // advances and keeps absolute square IDs mapped to local slots.
  const SiteIdType sliceSquares = 3 * numSitesPerPlane; // squares per z-slice
  std::vector<Face> window(static_cast<usize>(2) * sliceSquares);
  SiteIdType winBaseSite = 1;
  auto winIndex = [&winBaseSite](SiteIdType squareId) -> usize { return static_cast<usize>(squareId - 3 * (winBaseSite - 1)); };

  // Build square edges and node types in ascending square order. This preserves
  // global face-edge IDs and the legacy effect flag.
  auto computeSquares = [&](SiteIdType kLo, SiteIdType kHi, bool appendEdges, int64& eid) {
    for(SiteIdType k = kLo; k < kHi; k++)
    {
      Face& sqk = window[winIndex(k)];
      for(uint32& j : sqk.edge_id)
      {
        j = k_UnusedNodeId;
      }
      sqk.n_edge = 0;
      sqk.f_cnode = -1;
      sqk.effect = 0;

      const SiteIdType cubeOrigin = k / 3 + 1;
      const int32 sqOrder = static_cast<int32>(k % 3);
      const std::array<SiteIdType, 4> tnsite = SquareCorners(k, neighbors);
      std::array<int32, 4> tnspin{};
      int32 numGhostCorners = 0;
      for(int32 m = 0; m < 4; m++)
      {
        tnspin[m] = point[tnsite[m]];
        if(tnspin[m] < 0)
        {
          numGhostCorners++;
        }
      }
      if(numGhostCorners != 4)
      {
        sqk.effect = 1;
      }

      int32 edgeCount = 0;
      if(numGhostCorners != 4)
      {
        int32 sqIndex = GetSquareIndex(tnspin);
        if(sqIndex == 15)
        {
          sqIndex = sqIndex + TreatAnomaly(tnsite, point.data(), neighbors, k);
        }
        if(sqIndex != 0)
        {
          for(int32 j = 0; j < 8; j = j + 2)
          {
            if(k_EdgeTable2d[sqIndex][j] != -1)
            {
              std::array<int32, 2> nodeIndex = {k_EdgeTable2d[sqIndex][j], k_EdgeTable2d[sqIndex][j + 1]};
              std::array<int32, 2> pixIndex = {k_NsTable2d[sqIndex][j], k_NsTable2d[sqIndex][j + 1]};
              std::array<SiteIdType, 2> nodeID{};
              std::array<int32, 2> pixSpin{};
              GetNodes(cubeOrigin, sqOrder, nodeIndex, nodeID, numSitesPerPlane, xDim);
              GetSpins(point.data(), cubeOrigin, sqOrder, pixIndex, pixSpin, numSitesPerPlane, xDim);

              if(pixSpin[0] > 0 || pixSpin[1] > 0)
              {
                Segment seg{};
                seg.node_id[0] = nodeID[0];
                seg.node_id[1] = nodeID[1];
                seg.n_spin[0] = pixSpin[0];
                seg.n_spin[1] = pixSpin[1];
                sqk.edge_id[edgeCount] = static_cast<uint32>(eid);
                if(appendEdges)
                {
                  fedges.push_back(seg);
                }
                eid++;
                edgeCount++;
              }
              else
              {
                nodeType[nodeID[0]] = m3_c_node_type::k_Unused;
                nodeType[nodeID[1]] = m3_c_node_type::k_Unused;
              }

              for(int32 ii = 0; ii < 2; ii++)
              {
                if(nodeIndex[ii] == 4)
                {
                  if(sqIndex == 7 || sqIndex == 11 || sqIndex == 13 || sqIndex == 14)
                  {
                    SiteIdType tnode = nodeID[ii];
                    sqk.f_cnode = tnode;
                    nodeType[tnode] = m3_c_node_type::k_TriplePoint;
                  }
                  else if(sqIndex == 19)
                  {
                    SiteIdType tnode = nodeID[ii];
                    sqk.f_cnode = tnode;
                    nodeType[tnode] = m3_c_node_type::k_QuadPoint;
                  }
                }
                else
                {
                  // Interior edge endpoints must remain real nodes after compaction.
                  SiteIdType tnode = nodeID[ii];
                  nodeType[tnode] = m3_c_node_type::k_Default;
                }
              }
            }
          }
        }
      }
      sqk.n_edge = edgeCount;
    }
  };

  // Case functions flip shared face edges while tracing loops. Count every cube
  // before generating any triangle to preserve the serial ordering.
  int64 nTriangle = 0;

  const int64 totalSlices = (numSitesPerPlane > 0) ? (numSites / numSitesPerPlane) : 1;
  const int64 progressStep = std::max<int64>(1, totalSlices / 20); // ~20 progress updates per sweep

  // Estimate face-edge capacity after early slices. One reservation avoids repeated
  // multi-gigabyte reallocations and transient memory spikes.
  bool fedgesReserved = false;
  const int64 reserveAfterSlices = std::max<int64>(4, totalSlices / 16);
  auto maybeReserveFedges = [&](int64 eid) {
    const int64 sliceIdx = winBaseSite / numSitesPerPlane;
    if(fedgesReserved || sliceIdx < reserveAfterSlices || sliceIdx >= totalSlices)
    {
      return;
    }
    fedgesReserved = true;
    // The window has computed two slices beyond the slide counter.
    const int64 slicesComputed = sliceIdx + 2;
    const auto projected = static_cast<usize>(static_cast<float64>(eid) / static_cast<float64>(slicesComputed) * static_cast<float64>(totalSlices) * 1.05);
    if(projected > fedges.capacity())
    {
      fedges.reserve(projected);
    }
  };

  auto sweep = [&](bool appendEdges, bool generate) {
    const std::string progressLabel = fmt::format("Sweeping Z-Slices ({})", generate ? "Pass 2, Generating Triangles" : "Pass 1, Counting");
    const usize sliceTotal = static_cast<usize>(totalSlices);
    ProgressEstimator progressEstimator;
    progressEstimator.restart();
    m_MessageHandler.sendProgressCount(progressLabel, 0, sliceTotal);
    winBaseSite = 1;
    int64 eid = 0;
    int64 tidRun = 0;
    computeSquares(0, std::min<SiteIdType>(2 * sliceSquares, 3 * numSites), appendEdges, eid);

    for(SiteIdType i = 1; i <= (numSites - numSitesPerPlane); i++)
    {
      if(m_ShouldCancel)
      {
        return;
      }

      // Slide the window to cover the current and next site planes.
      while(i >= winBaseSite + numSitesPerPlane)
      {
        std::memmove(window.data(), window.data() + sliceSquares, static_cast<usize>(sliceSquares) * sizeof(Face));
        winBaseSite += numSitesPerPlane;
        const int64 sliceIdx = winBaseSite / numSitesPerPlane;
        if(sliceIdx % progressStep == 0)
        {
          // The previous slice is complete; the new window slice has not been processed yet.
          const usize completedSlices = static_cast<usize>(sliceIdx);
          m_MessageHandler.sendProgressCount(progressLabel, completedSlices, sliceTotal, progressEstimator.estimate(completedSlices, sliceTotal));
        }
        const SiteIdType newLoSquare = 3 * (winBaseSite + numSitesPerPlane - 1);
        const SiteIdType newHiSquare = std::min<SiteIdType>(3 * (winBaseSite + 2 * numSitesPerPlane - 1), 3 * numSites);
        if(newLoSquare < newHiSquare)
        {
          computeSquares(newLoSquare, newHiSquare, appendEdges, eid);
        }
        if(appendEdges)
        {
          maybeReserveFedges(eid);
        }
      }

      SiteIdType sqID[6];
      sqID[0] = 3 * (i - 1);
      sqID[1] = 3 * (i - 1) + 1;
      sqID[2] = 3 * (i - 1) + 2;
      sqID[3] = 3 * i + 2;
      sqID[4] = 3 * (i + xDim - 1) + 1;
      sqID[5] = 3 * (i + numSitesPerPlane - 1);

      std::array<SiteIdType, 6> arrayFC{};
      for(SiteIdType& ii : arrayFC)
      {
        ii = -1;
      }
      int32 fcid = 0;
      int32 nFE = 0;
      int32 eff = 0;
      for(SiteIdType ii : sqID)
      {
        const Face& sqf = window[winIndex(ii)];
        if(sqf.f_cnode != -1)
        {
          arrayFC[fcid] = sqf.f_cnode;
          fcid++;
        }
        nFE = nFE + sqf.n_edge;
        eff = eff + sqf.effect;
      }
      const int32 nFC = fcid;
      const int32 cubeFlag = (eff > 0) ? 1 : 0;
      const SiteIdType bCnode = 7 * (i - 1) + 6;

      // The count pass assigns the body-center type when three or more face
      // centers meet. This timing matches the whole-volume path.
      if(!generate && nFC >= 3)
      {
        const std::array<SiteIdType, 4> corners1 = SquareCorners(sqID[0], neighbors);
        const std::array<SiteIdType, 4> corners2 = SquareCorners(sqID[5], neighbors);
        int32 arraySpin[8];
        for(int32 j = 0; j < 4; j++)
        {
          arraySpin[j] = point[corners1[j]];
          arraySpin[j + 4] = point[corners2[j]];
        }
        int32 nds = 0;
        for(int32& k : arraySpin)
        {
          int32 cspin = k;
          if(cspin != -1)
          {
            nds++;
            k = -1;
            for(int32& kk : arraySpin)
            {
              if(cspin == kk)
              {
                kk = -1;
              }
            }
          }
        }
        // NodeType uses k_QuadPoint for four or more labels.
        nodeType[bCnode] = static_cast<int8>(std::min(nds, static_cast<int32>(m3_c_node_type::k_QuadPoint)));
      }

      if(cubeFlag != 1 || nFE <= 2)
      {
        continue;
      }

      std::vector<SiteIdType> arrayFE(nFE);
      int32 tindex = 0;
      for(SiteIdType i1 : sqID)
      {
        const Face& sqf = window[winIndex(i1)];
        int32 tnfe = sqf.n_edge;
        for(int32 i2 = 0; i2 < tnfe; i2++)
        {
          arrayFE[tindex] = sqf.edge_id[i2];
          tindex++;
        }
      }

      if(!generate)
      {
        // The first pass counts triangles and applies whole-volume edge flips.
        if(nFC == 0)
        {
          nTriangle += GetNumberCase0Triangles(arrayFE.data(), fedges.data(), nFE);
        }
        else if(nFC == 2)
        {
          nTriangle += GetNumberCase2Triangles(arrayFE.data(), fedges.data(), nFE, arrayFC, nFC);
        }
        else if(nFC > 2 && nFC <= 6)
        {
          nTriangle += GetNumberCaseMTriangles(arrayFE.data(), fedges.data(), nFE, arrayFC, nFC);
        }
        continue;
      }

      // The second pass writes triangles to the pre-sized arrays in cube order.
      std::array<float64, 3> coord1{};
      std::array<float64, 3> coord2{};
      for(int32 k = 0; k < 3; k++)
      {
        coord1[k] = siteCoords[i].coord[k];
        coord2[k] = siteCoords[i + 1 + xDim + numSitesPerPlane].coord[k];
      }
      int64 tin = tidRun;
      int64 tout = tin;
      if(nFC == 0)
      {
        GetCase0Triangles(triangles.data(), mCubeID.data(), arrayFE.data(), nodeCoords, fedges.data(), nFE, tin, &tout, coord1, coord2, i);
      }
      else if(nFC == 2)
      {
        GetCase2Triangles(triangles.data(), mCubeID.data(), arrayFE.data(), nodeCoords, fedges.data(), nFE, arrayFC, nFC, tin, &tout, coord1, coord2, i);
      }
      else
      {
        GetCaseMTriangles(triangles.data(), mCubeID.data(), arrayFE.data(), nodeCoords, fedges.data(), nFE, arrayFC, nFC, tin, &tout, bCnode, coord1, coord2, i);
      }
      tidRun = tout;
    }
    m_MessageHandler.sendProgressCount(progressLabel, sliceTotal, sliceTotal, progressEstimator.estimate(sliceTotal, sliceTotal));
  };

  if(!parallel)
  {
    m_MessageHandler.sendInfoMessage("Sweeping z-slices (pass 1: face edges + triangle count)...");
    sweep(true, false);
    if(m_ShouldCancel)
    {
      return {};
    }
    triangles.resize(static_cast<usize>(nTriangle < 0 ? 0 : nTriangle));
    mCubeID.resize(static_cast<usize>(nTriangle < 0 ? 0 : nTriangle), 0);

    m_MessageHandler.sendInfoMessage("Sweeping z-slices (pass 2: generating triangles)...");
    sweep(false, true);
  }
  else
  {
    // The serial edge stage preserves vertices, labels, and node types. Parallel
    // cubes read shared squares and flip private edge copies. This avoids shared
    // mutation. Cross-cube flips are omitted, so triangulation can differ while
    // interfaces remain valid and watertight.
    const SiteIdType lastCube = numSites - numSitesPerPlane;
    const usize numCubes = (lastCube >= 1) ? static_cast<usize>(lastCube) : 0; // cubes are 1..lastCube

    // Each cube uses private edges. Counting sets body-center node types. Generation
    // writes triangles at the precomputed offset.
    auto perCube = [&](SiteIdType i, bool doGenerate, int64 triOffset) -> int64 {
      SiteIdType sqID[6];
      sqID[0] = 3 * (i - 1);
      sqID[1] = 3 * (i - 1) + 1;
      sqID[2] = 3 * (i - 1) + 2;
      sqID[3] = 3 * i + 2;
      sqID[4] = 3 * (i + xDim - 1) + 1;
      sqID[5] = 3 * (i + numSitesPerPlane - 1);
      std::array<SiteIdType, 6> arrayFC{};
      for(SiteIdType& ii : arrayFC)
      {
        ii = -1;
      }
      int32 fcid = 0;
      int32 nFE = 0;
      int32 eff = 0;
      for(SiteIdType ii : sqID)
      {
        const Face& sqf = window[winIndex(ii)];
        if(sqf.f_cnode != -1)
        {
          arrayFC[fcid] = sqf.f_cnode;
          fcid++;
        }
        nFE = nFE + sqf.n_edge;
        eff = eff + sqf.effect;
      }
      const int32 nFC = fcid;
      const SiteIdType bCnode = 7 * (i - 1) + 6;
      if(!doGenerate && nFC >= 3)
      {
        const std::array<SiteIdType, 4> corners1 = SquareCorners(sqID[0], neighbors);
        const std::array<SiteIdType, 4> corners2 = SquareCorners(sqID[5], neighbors);
        int32 arraySpin[8];
        for(int32 j = 0; j < 4; j++)
        {
          arraySpin[j] = point[corners1[j]];
          arraySpin[j + 4] = point[corners2[j]];
        }
        int32 nds = 0;
        for(int32& k : arraySpin)
        {
          int32 cspin = k;
          if(cspin != -1)
          {
            nds++;
            k = -1;
            for(int32& kk : arraySpin)
            {
              if(cspin == kk)
              {
                kk = -1;
              }
            }
          }
        }
        // NodeType uses k_QuadPoint for four or more labels.
        nodeType[bCnode] = static_cast<int8>(std::min(nds, static_cast<int32>(m3_c_node_type::k_QuadPoint)));
      }
      if(eff <= 0 || nFE <= 2)
      {
        return 0;
      }
      // Private face-edge indexes start at zero. A cube has at most 24 edges,
      // and the fixed local buffer holds 64.
      std::array<SiteIdType, 64> localAFE{};
      std::array<Segment, 64> localEdges{};
      int32 tindex = 0;
      for(SiteIdType i1 : sqID)
      {
        const Face& sqf = window[winIndex(i1)];
        int32 tnfe = sqf.n_edge;
        for(int32 i2 = 0; i2 < tnfe; i2++)
        {
          localEdges[static_cast<usize>(tindex)] = fedges[sqf.edge_id[i2]];
          localAFE[static_cast<usize>(tindex)] = tindex;
          tindex++;
        }
      }
      if(!doGenerate)
      {
        if(nFC == 0)
        {
          return GetNumberCase0Triangles(localAFE.data(), localEdges.data(), nFE);
        }
        if(nFC == 2)
        {
          return GetNumberCase2Triangles(localAFE.data(), localEdges.data(), nFE, arrayFC, nFC);
        }
        if(nFC > 2 && nFC <= 6)
        {
          return GetNumberCaseMTriangles(localAFE.data(), localEdges.data(), nFE, arrayFC, nFC);
        }
        return 0;
      }
      std::array<float64, 3> coord1{};
      std::array<float64, 3> coord2{};
      for(int32 k = 0; k < 3; k++)
      {
        coord1[k] = siteCoords[i].coord[k];
        coord2[k] = siteCoords[i + 1 + xDim + numSitesPerPlane].coord[k];
      }
      int64 tin = triOffset;
      int64 tout = tin;
      if(nFC == 0)
      {
        GetCase0Triangles(triangles.data(), mCubeID.data(), localAFE.data(), nodeCoords, localEdges.data(), nFE, tin, &tout, coord1, coord2, i);
      }
      else if(nFC == 2)
      {
        GetCase2Triangles(triangles.data(), mCubeID.data(), localAFE.data(), nodeCoords, localEdges.data(), nFE, arrayFC, nFC, tin, &tout, coord1, coord2, i);
      }
      else
      {
        GetCaseMTriangles(triangles.data(), mCubeID.data(), localAFE.data(), nodeCoords, localEdges.data(), nFE, arrayFC, nFC, tin, &tout, bCnode, coord1, coord2, i);
      }
      return tout - triOffset;
    };

    // Slide the serial edge window until it covers the target and next site planes.
    auto advanceWindowTo = [&](SiteIdType targetBaseSite, bool appendEdges, int64& eid) {
      while(winBaseSite < targetBaseSite)
      {
        std::memmove(window.data(), window.data() + sliceSquares, static_cast<usize>(sliceSquares) * sizeof(Face));
        winBaseSite += numSitesPerPlane;
        const SiteIdType newLoSquare = 3 * (winBaseSite + numSitesPerPlane - 1);
        const SiteIdType newHiSquare = std::min<SiteIdType>(3 * (winBaseSite + 2 * numSitesPerPlane - 1), 3 * numSites);
        if(newLoSquare < newHiSquare)
        {
          computeSquares(newLoSquare, newHiSquare, appendEdges, eid);
        }
        if(appendEdges)
        {
          maybeReserveFedges(eid);
        }
      }
    };

    std::vector<int64> triOffset(numCubes + 1, 0); // 1-based per-cube; pass 1 fills counts, then prefix -> offsets

    m_MessageHandler.sendInfoMessage("Sweeping z-slices (parallel pass 1: counting)...");
    {
      winBaseSite = 1;
      int64 eid = 0;
      computeSquares(0, std::min<SiteIdType>(2 * sliceSquares, 3 * numSites), true, eid);
      for(SiteIdType sliceBase = 1; sliceBase <= lastCube; sliceBase += numSitesPerPlane)
      {
        if(m_ShouldCancel)
        {
          return {};
        }
        advanceWindowTo(sliceBase, true, eid);
        const SiteIdType cubeEnd = std::min<SiteIdType>(sliceBase + numSitesPerPlane, lastCube + 1);
        ParallelDataAlgorithm alg;
        alg.setRange(static_cast<usize>(sliceBase), static_cast<usize>(cubeEnd));
        alg.execute([&](const Range& range) {
          for(usize idx = range.min(); idx < range.max(); idx++)
          {
            triOffset[idx] = perCube(static_cast<SiteIdType>(idx), false, 0);
          }
        });
      }
    }

    int64 total = 0;
    for(usize i = 1; i <= numCubes; i++)
    {
      const int64 cnt = triOffset[i];
      triOffset[i] = total;
      total += cnt;
    }
    triangles.resize(static_cast<usize>(total));
    mCubeID.resize(static_cast<usize>(total), 0);

    m_MessageHandler.sendInfoMessage("Sweeping z-slices (parallel pass 2: generating triangles)...");
    {
      winBaseSite = 1;
      int64 eid = 0;
      computeSquares(0, std::min<SiteIdType>(2 * sliceSquares, 3 * numSites), false, eid);
      for(SiteIdType sliceBase = 1; sliceBase <= lastCube; sliceBase += numSitesPerPlane)
      {
        if(m_ShouldCancel)
        {
          return {};
        }
        advanceWindowTo(sliceBase, false, eid);
        const SiteIdType cubeEnd = std::min<SiteIdType>(sliceBase + numSitesPerPlane, lastCube + 1);
        ParallelDataAlgorithm alg;
        alg.setRange(static_cast<usize>(sliceBase), static_cast<usize>(cubeEnd));
        alg.execute([&](const Range& range) {
          for(usize idx = range.min(); idx < range.max(); idx++)
          {
            perCube(static_cast<SiteIdType>(idx), true, triOffset[idx]);
          }
        });
      }
    }
  }

  if(m_ShouldCancel)
  {
    return {};
  }

  return FinalizeMesh(m_DataStructure, m_InputValues, m_MessageHandler, m_ShouldCancel, triangles, mCubeID, fedges, nodeType, point, nodeCoords, neighbors, numSites, fileDim, dims, maxGrainId);
}
} // namespace nx::core
