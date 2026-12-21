#include "DBSCANDirect.hpp"

#include "DBSCAN.hpp"
#include "DBSCANCommon.hpp"

#include "simplnx/Common/Range.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/ClusteringUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>

using namespace nx::core;

/**
 * @file DBSCANDirect.cpp
 * @brief Implements the resident GDCF DBSCAN path.
 *
 * The implementation follows the grid-based DBSCAN method from Boonchoo et al.
 * (2019). Grid construction makes resident passes over coordinates. Cluster
 * merging makes random tuple reads. These accesses are efficient in memory but
 * can load and evict disk-backed chunks repeatedly. DBSCANScanline handles that
 * storage pattern with bounded sequential I/O.
 * @see https://yliu.site/pub/GDCF_PR2019.pdf
 */

namespace
{
/**
 * @class AllTrueMaskCompare
 * @brief Supplies an accepted mask when masking is disabled.
 *
 * The adapter avoids allocating one mask value for each coordinate tuple.
 */
class AllTrueMaskCompare final : public mask_compare_utilities::MaskCompare
{
public:
  /**
   * @brief Accepts both tuples.
   * @param firstTuple Ignored first tuple index.
   * @param secondTuple Ignored second tuple index.
   * @return True.
   */
  bool bothTrue(usize /*firstTuple*/, usize /*secondTuple*/) const override
  {
    return true;
  }

  /**
   * @brief Rejects no tuple pair.
   * @param firstTuple Ignored first tuple index.
   * @param secondTuple Ignored second tuple index.
   * @return False.
   */
  bool bothFalse(usize /*firstTuple*/, usize /*secondTuple*/) const override
  {
    return false;
  }

  /**
   * @brief Accepts a tuple.
   * @param tupleIndex Ignored tuple index.
   * @return True.
   */
  bool isTrue(usize /*tupleIndex*/) const override
  {
    return true;
  }

  /**
   * @brief Ignores a mask update.
   * @param tupleIndex Ignored tuple index.
   * @param value Ignored mask value.
   *
   * The synthetic mask has no writable storage.
   */
  void setValue(usize tupleIndex, bool value) override
  {
  }

  /**
   * @brief Returns no stored tuples.
   * @return Zero.
   *
   * DBSCAN gets tuple bounds from the coordinate array.
   */
  usize getNumberOfTuples() const override
  {
    return 0;
  }

  /**
   * @brief Returns the logical mask component count.
   * @return One.
   */
  usize getNumberOfComponents() const override
  {
    return 1;
  }

  /**
   * @brief Returns no stored true values.
   * @return Zero.
   *
   * DBSCAN does not query a count for the synthetic unbounded mask.
   */
  usize countTrueValues() const override
  {
    return 0;
  }
};

/**
 * @struct GridBitMap
 * @brief Stores occupied-grid incidence for one coordinate axis.
 */
struct GridBitMap
{
  std::vector<uint8> grid_table; // Bit-packed grid incidence rows.
  usize num_positions = 0;       // Number of positions on the indexed axis.
  usize row_length = 0;          // Bytes in one axis-position row.
};

/**
 * @struct GridBitMapFactory
 * @brief Creates zeroed axis-incidence tables.
 */
struct GridBitMapFactory
{
  /**
   * @brief Creates one packed axis-incidence table.
   * @param numGrids Number of occupied grids represented by table bits.
   * @param numPositons Number of positions on the indexed axis.
   * @return Zeroed table with one bit for each grid and position pair.
   */
  static GridBitMap CreateGridBitMap(usize numGrids, usize numPositons)
  {
    GridBitMap gridBitMap = {};

    usize bitPackSize = numGrids / 8;
    bitPackSize += static_cast<usize>((numGrids % 8 > 0));

    gridBitMap.num_positions = numPositons;
    gridBitMap.row_length = bitPackSize;
    gridBitMap.grid_table.resize(bitPackSize * numPositons);

    return gridBitMap;
  }
};

/**
 * @class HyperGridBitMap
 * @brief Stores resident point membership for occupied grids.
 */
class HyperGridBitMap
{
public:
  /**
   * @brief Returns the source tuple indices of each occupied grid.
   * @return One index list per occupied grid.
   */
  const std::vector<std::vector<usize>>& getGridVoxels() const
  {
    return m_GridVoxels;
  }

  /**
   * @brief Moves the constructor-time coordinate and grid-sizing result to the caller.
   * @return The coordinate or grid-sizing error, or success.
   *
   * A constructor cannot return Result, so RunAlgorithm retrieves this status explicitly.
   */
  Result<> takeInitializationResult()
  {
    return std::move(m_InitializationResult);
  }

protected:
  /**
   * @brief Creates empty resident grid membership.
   */
  HyperGridBitMap() = default;

  /**
   * @brief Returns the grid membership for a subclass constructor to fill.
   * @return One index list per occupied grid.
   */
  std::vector<std::vector<usize>>& getGridVoxelsRef()
  {
    return m_GridVoxels;
  }

  /**
   * @brief Stores the constructor-time status that takeInitializationResult() returns.
   * @param result Coordinate or grid-sizing error, or success.
   */
  void setInitializationResult(Result<> result)
  {
    m_InitializationResult = std::move(result);
  }

private:
  std::vector<std::vector<usize>> m_GridVoxels; // Maps each occupied grid to its source tuple indices.
  Result<> m_InitializationResult;
};

/**
 * @class HyperGridBitMap3D
 * @brief Builds the resident three-dimensional DBSCAN grid index.
 *
 * Axis incidence tables find neighboring occupied grids without scanning the
 * complete regular-grid bounding box.
 */
class HyperGridBitMap3D : public HyperGridBitMap
{
public:
  static constexpr float32 k_Dimensions = 3; // Number of coordinate components.

  GridBitMap x_table; // Occupied-grid incidence by X position.
  GridBitMap y_table; // Occupied-grid incidence by Y position.
  GridBitMap z_table; // Occupied-grid incidence by Z position.

  HyperGridBitMap3D() = delete;

  /**
   * @brief Builds grid membership and axis incidence tables from accepted 3D points.
   * @tparam T Coordinate value type.
   * @param shouldCancel Cancellation flag.
   * @param messageHandler Sends progress messages.
   * @param inputArray Resident coordinate store.
   * @param arrayPath Path of the clustering array, named in error messages.
   * @param epsilon DBSCAN neighborhood radius.
   * @param mask Selects coordinate tuples.
   *
   * The direct path makes per-tuple reads because its caller selects resident
   * storage. It stops construction when shouldCancel is set, or when an
   * unmasked coordinate is not finite or the grid is too large to index;
   * takeInitializationResult() returns that error.
   */
  template <typename T>
  HyperGridBitMap3D(const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, const AbstractDataStore<T>& inputArray, const DataPath& arrayPath, float32 epsilon,
                    const std::unique_ptr<mask_compare_utilities::MaskCompare>& mask)
  : HyperGridBitMap()
  {
    const usize numTuples = RequireTupleCount(inputArray.getNumberOfTuples());
    const usize numComps = inputArray.getNumberOfComponents();

    messageHandler.sendInfoMessage(" - Determining bounds...");
    // Resident tuple reads find the coordinate bounds without a bulk buffer.
    std::array<float32, 6> bounds = {std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::quiet_NaN(),
                                     std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::quiet_NaN()};
    for(usize tup = 0; tup < numTuples; tup++)
    {
      if(shouldCancel)
      {
        return;
      }

      if(!mask->isTrue(tup))
      {
        continue;
      }

      auto xVal = static_cast<float32>(inputArray[tup * numComps + 0]);
      auto yVal = static_cast<float32>(inputArray[tup * numComps + 1]);
      auto zVal = static_cast<float32>(inputArray[tup * numComps + 2]);
      Result<> finiteResult = dbscan_common::CheckFiniteCoordinates<3>(arrayPath, tup, {xVal, yVal, zVal});
      if(finiteResult.invalid())
      {
        setInitializationResult(std::move(finiteResult));
        return;
      }

      bounds[0] = std::isnan(bounds[0]) ? xVal : std::min(bounds[0], xVal);
      bounds[1] = std::isnan(bounds[1]) ? yVal : std::min(bounds[1], yVal);
      bounds[2] = std::isnan(bounds[2]) ? zVal : std::min(bounds[2], zVal);

      bounds[3] = std::isnan(bounds[3]) ? xVal : std::max(bounds[3], xVal);
      bounds[4] = std::isnan(bounds[4]) ? yVal : std::max(bounds[4], yVal);
      bounds[5] = std::isnan(bounds[5]) ? zVal : std::max(bounds[5], zVal);
    }

    if(std::isnan(bounds[0]))
    {
      messageHandler.sendInfoMessage(" - No active (unmasked) points were found in the input array; there is nothing to cluster.");
      return;
    }

    // Grid Info - DO NOT MODIFY - basis for algorithm
    // NOLINTNEXTLINE(modernize-use-std-numbers) The dimension count is a named constant of the grid type.
    float32 sideLength = epsilon / std::sqrt(k_Dimensions);
    std::array<float32, 3> spacing = {sideLength, sideLength, sideLength};

    float32 buffer = sideLength;
    std::array<float32, 3> origin = {};
    origin[0] = bounds[0] - buffer;
    origin[1] = bounds[1] - buffer;
    origin[2] = bounds[2] - buffer;

    Result<std::array<usize, 3>> dimsResult = dbscan_common::ComputeGridDimensions<3>(arrayPath, bounds, sideLength);
    if(dimsResult.invalid())
    {
      setInitializationResult(ConvertResult(std::move(dimsResult)));
      return;
    }
    const std::array<usize, 3> dims = dimsResult.value();

    messageHandler.sendInfoMessage(" - Binning values into a regular grid...");
    {
      std::vector<std::array<usize, 3>> positions = {};
      {
        std::vector<bool> grids(std::accumulate(dims.cbegin(), dims.cend(), static_cast<usize>(1), std::multiplies<>()), false);
        // The temporary regular-grid map identifies occupied cells for compression.
        for(usize tup = 0; tup < numTuples; tup++)
        {
          if(shouldCancel)
          {
            return;
          }

          if(!mask->isTrue(tup))
          {
            continue;
          }

          usize xPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 0]) - origin[0]) / spacing[0]);
          usize yPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 1]) - origin[1]) / spacing[1]);
          usize zPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 2]) - origin[2]) / spacing[2]);

          usize bin = (zPos * dims[1] * dims[0]) + (yPos * dims[0]) + xPos;
          grids[bin] = true;
        }

        messageHandler.sendInfoMessage(" - Compressing regular grid...");
        usize zSize = dims[1] * dims[0];
        usize ySize = dims[0];
        usize activeGridCount = 0;
        std::vector<usize> gridMap(grids.size());
        for(usize i = 0; i < grids.size(); i++)
        {
          if(grids[i])
          {
            gridMap[i] = activeGridCount;
            activeGridCount++;

            std::array<usize, 3> position = {};
            position[2] = i / zSize;
            usize zRemdr = i % zSize;
            position[1] = zRemdr / ySize;
            position[0] = zRemdr % ySize;
            positions.push_back(position);
          }
        }

        getGridVoxelsRef() = std::vector<std::vector<usize>>(activeGridCount, std::vector<usize>(0));
        for(usize tup = 0; tup < numTuples; tup++)
        {
          if(shouldCancel)
          {
            return;
          }

          if(!mask->isTrue(tup))
          {
            continue;
          }

          usize xPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 0]) - origin[0]) / spacing[0]);
          usize yPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 1]) - origin[1]) / spacing[1]);
          usize zPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 2]) - origin[2]) / spacing[2]);

          usize bin = (zPos * dims[1] * dims[0]) + (yPos * dims[0]) + xPos;
          getGridVoxelsRef()[gridMap[bin]].push_back(tup);
        }
      }

      // Release construction capacity before the clustering phase retains this index.
      for(auto& grid : getGridVoxelsRef())
      {
        grid.shrink_to_fit();
      }

      messageHandler.sendInfoMessage(" - Generating adjacency matrix for search...");
      std::set<usize> xSet = {};
      std::set<usize> ySet = {};
      std::set<usize> zSet = {};

      for(const auto& position : positions)
      {
        xSet.insert(position[0]);
        ySet.insert(position[1]);
        zSet.insert(position[2]);
      }

      if(shouldCancel)
      {
        return;
      }

      x_table = GridBitMapFactory::CreateGridBitMap(getGridVoxelsRef().size(), xSet.size());
      y_table = GridBitMapFactory::CreateGridBitMap(getGridVoxelsRef().size(), ySet.size());
      z_table = GridBitMapFactory::CreateGridBitMap(getGridVoxelsRef().size(), zSet.size());

      if(shouldCancel)
      {
        return;
      }

      for(usize gridId = 0; gridId < positions.size(); gridId++)
      {
        usize relativeGridBytePos = gridId / 8;
        uint8 bitGridOffset = gridId % 8;

        usize xPos = std::distance(xSet.begin(), xSet.find(positions[gridId][0])) * x_table.row_length;
        usize yPos = std::distance(ySet.begin(), ySet.find(positions[gridId][1])) * y_table.row_length;
        usize zPos = std::distance(zSet.begin(), zSet.find(positions[gridId][2])) * z_table.row_length;

        usize xBytePos = xPos + relativeGridBytePos;
        uint8 xMask = 1;
        xMask <<= bitGridOffset;
        x_table.grid_table[xBytePos] = xMask | x_table.grid_table[xBytePos];

        usize yBytePos = yPos + relativeGridBytePos;
        uint8 yMask = 1;
        yMask <<= bitGridOffset;
        y_table.grid_table[yBytePos] = yMask | y_table.grid_table[yBytePos];

        usize zBytePos = zPos + relativeGridBytePos;
        uint8 zMask = 1;
        zMask <<= bitGridOffset;
        z_table.grid_table[zBytePos] = zMask | z_table.grid_table[zBytePos];
      }
    }
  }
};

/**
 * @class HyperGridBitMap2D
 * @brief Builds the resident two-dimensional DBSCAN grid index.
 */
class HyperGridBitMap2D : public HyperGridBitMap
{
public:
  static constexpr float32 k_Dimensions = 2; // Number of coordinate components.

  GridBitMap x_table; // Occupied-grid incidence by X position.
  GridBitMap y_table; // Occupied-grid incidence by Y position.

  HyperGridBitMap2D() = delete;

  /**
   * @brief Builds grid membership and axis incidence tables from accepted 2D points.
   * @tparam T Coordinate value type.
   * @param shouldCancel Cancellation flag.
   * @param messageHandler Sends progress messages.
   * @param inputArray Resident coordinate store.
   * @param arrayPath Path of the clustering array, named in error messages.
   * @param epsilon DBSCAN neighborhood radius.
   * @param mask Selects coordinate tuples.
   *
   * The direct path makes per-tuple reads because its caller selects resident
   * storage. It stops construction when shouldCancel is set, or when an
   * unmasked coordinate is not finite or the grid is too large to index;
   * takeInitializationResult() returns that error.
   */
  template <typename T>
  HyperGridBitMap2D(const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, const AbstractDataStore<T>& inputArray, const DataPath& arrayPath, float32 epsilon,
                    const std::unique_ptr<mask_compare_utilities::MaskCompare>& mask)
  : HyperGridBitMap()
  {
    const usize numTuples = RequireTupleCount(inputArray.getNumberOfTuples());
    const usize numComps = inputArray.getNumberOfComponents();

    messageHandler.sendInfoMessage(" - Determining bounds...");
    // Load array bounds using direct per-element access
    std::array<float32, 4> bounds = {std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::quiet_NaN(),
                                     std::numeric_limits<float32>::quiet_NaN()};
    for(usize tup = 0; tup < numTuples; tup++)
    {
      if(shouldCancel)
      {
        return;
      }

      if(!mask->isTrue(tup))
      {
        continue;
      }

      auto xVal = static_cast<float32>(inputArray[tup * numComps + 0]);
      auto yVal = static_cast<float32>(inputArray[tup * numComps + 1]);
      Result<> finiteResult = dbscan_common::CheckFiniteCoordinates<2>(arrayPath, tup, {xVal, yVal});
      if(finiteResult.invalid())
      {
        setInitializationResult(std::move(finiteResult));
        return;
      }

      bounds[0] = std::isnan(bounds[0]) ? xVal : std::min(bounds[0], xVal);
      bounds[1] = std::isnan(bounds[1]) ? yVal : std::min(bounds[1], yVal);

      bounds[2] = std::isnan(bounds[2]) ? xVal : std::max(bounds[2], xVal);
      bounds[3] = std::isnan(bounds[3]) ? yVal : std::max(bounds[3], yVal);
    }

    if(std::isnan(bounds[0]))
    {
      messageHandler.sendInfoMessage(" - No active (unmasked) points were found in the input array; there is nothing to cluster.");
      return;
    }

    // Grid Info - DO NOT MODIFY - basis for algorithm
    // NOLINTNEXTLINE(modernize-use-std-numbers) The dimension count is a named constant of the grid type.
    float32 sideLength = epsilon / std::sqrt(k_Dimensions);
    std::array<float32, 2> spacing = {sideLength, sideLength};

    float32 buffer = sideLength;
    std::array<float32, 2> origin = {};
    origin[0] = bounds[0] - buffer;
    origin[1] = bounds[1] - buffer;

    Result<std::array<usize, 2>> dimsResult = dbscan_common::ComputeGridDimensions<2>(arrayPath, bounds, sideLength);
    if(dimsResult.invalid())
    {
      setInitializationResult(ConvertResult(std::move(dimsResult)));
      return;
    }
    const std::array<usize, 2> dims = dimsResult.value();

    messageHandler.sendInfoMessage(" - Binning values into a regular grid...");
    {
      std::vector<std::array<usize, 2>> positions = {};
      {
        std::vector<bool> grids(std::accumulate(dims.cbegin(), dims.cend(), static_cast<usize>(1), std::multiplies<>()), false);
        // The temporary regular-grid map identifies occupied cells for compression.
        for(usize tup = 0; tup < numTuples; tup++)
        {
          if(shouldCancel)
          {
            return;
          }

          if(!mask->isTrue(tup))
          {
            continue;
          }

          usize xPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 0]) - origin[0]) / spacing[0]);
          usize yPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 1]) - origin[1]) / spacing[1]);

          usize bin = (yPos * dims[0]) + xPos;
          grids[bin] = true;
        }

        messageHandler.sendInfoMessage(" - Compressing regular grid...");

        usize ySize = dims[0];
        usize activeGridCount = 0;
        std::vector<usize> gridMap(grids.size());
        for(usize i = 0; i < grids.size(); i++)
        {
          if(grids[i])
          {
            gridMap[i] = activeGridCount;
            activeGridCount++;

            std::array<usize, 2> position = {};
            position[1] = i / ySize;
            position[0] = i % ySize;
            positions.push_back(position);
          }
        }

        getGridVoxelsRef() = std::vector<std::vector<usize>>(activeGridCount, std::vector<usize>(0));
        for(usize tup = 0; tup < numTuples; tup++)
        {
          if(shouldCancel)
          {
            return;
          }

          if(!mask->isTrue(tup))
          {
            continue;
          }

          usize xPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 0]) - origin[0]) / spacing[0]);
          usize yPos = std::floor((static_cast<float32>(inputArray[tup * numComps + 1]) - origin[1]) / spacing[1]);

          usize bin = (yPos * dims[0]) + xPos;
          getGridVoxelsRef()[gridMap[bin]].push_back(tup);
        }
      }

      // Release construction capacity before the clustering phase retains this index.
      for(auto& grid : getGridVoxelsRef())
      {
        grid.shrink_to_fit();
      }

      messageHandler.sendInfoMessage(" - Generating adjacency matrix for search...");
      std::set<usize> xSet = {};
      std::set<usize> ySet = {};

      for(const auto& position : positions)
      {
        xSet.insert(position[0]);
        ySet.insert(position[1]);
      }

      if(shouldCancel)
      {
        return;
      }

      x_table = GridBitMapFactory::CreateGridBitMap(getGridVoxelsRef().size(), xSet.size());
      y_table = GridBitMapFactory::CreateGridBitMap(getGridVoxelsRef().size(), ySet.size());

      if(shouldCancel)
      {
        return;
      }

      for(usize gridId = 0; gridId < positions.size(); gridId++)
      {
        usize relativeGridBytePos = gridId / 8;
        uint8 bitGridOffset = gridId % 8;

        usize xPos = std::distance(xSet.begin(), xSet.find(positions[gridId][0])) * x_table.row_length;
        usize yPos = std::distance(ySet.begin(), ySet.find(positions[gridId][1])) * y_table.row_length;

        usize xBytePos = xPos + relativeGridBytePos;
        uint8 xMask = 1;
        xMask <<= bitGridOffset;
        x_table.grid_table[xBytePos] = xMask | x_table.grid_table[xBytePos];

        usize yBytePos = yPos + relativeGridBytePos;
        uint8 yMask = 1;
        yMask <<= bitGridOffset;
        y_table.grid_table[yBytePos] = yMask | y_table.grid_table[yBytePos];
      }
    }
  }
};

/**
 * @brief Intersects a candidate mask with occupied grids near one axis position.
 * @param outputGridMask Candidate grid bits updated in place.
 * @param searchSpace Axis positions to inspect on each side.
 * @param targetPosition Center axis position.
 * @param selectedTable Axis-incidence table.
 */
void SearchTablePositions(std::vector<uint8>& outputGridMask, usize searchSpace, usize targetPosition, const GridBitMap& selectedTable)
{
  std::vector<uint8> tempGridMask(selectedTable.row_length, 0);

  usize xStart = (targetPosition < searchSpace) ? 0 : targetPosition - searchSpace;
  usize xEnd = (targetPosition + searchSpace < selectedTable.num_positions) ? targetPosition + searchSpace + 1 : selectedTable.num_positions;

  for(usize pos = xStart; pos < xEnd; pos++)
  {
    for(usize i = 0; i < selectedTable.row_length; i++)
    {
      tempGridMask[i] = tempGridMask[i] | selectedTable.grid_table[(pos * selectedTable.row_length) + i];
    }
  }

  for(usize i = 0; i < selectedTable.row_length; i++)
  {
    outputGridMask[i] = tempGridMask[i] & outputGridMask[i];
  }
}

/**
 * @concept IsHGBP
 * @brief Constrains a resident two- or three-dimensional grid index.
 * @tparam HGBMT Candidate grid-index type.
 */
template <class HGBMT>
concept IsHGBP = std::is_base_of_v<HyperGridBitMap, HGBMT>;

/**
 * @brief Returns occupied grids within one DBSCAN search neighborhood.
 * @tparam HGBPT Resident grid-index type.
 * @param targetGridId Grid that defines the neighborhood.
 * @param hyperGridBitMap Resident axis-incidence tables.
 * @return Occupied neighboring grid identifiers.
 *
 * The bitwise intersection removes empty regular-grid positions before pairwise
 * distance checks.
 */
template <IsHGBP HGBPT>
std::vector<usize> NeighborGridQuery(usize targetGridId, const HGBPT& hyperGridBitMap)
{
  usize searchSpace = std::ceil(std::sqrt(HGBPT::k_Dimensions));

  std::vector<usize> neighborGridIds = {};

  std::vector<uint8> finalGridMask(hyperGridBitMap.x_table.row_length, std::numeric_limits<uint8>::max());

  usize relativeGridBytePos = targetGridId / 8;
  uint8 bitGridOffset = targetGridId % 8;

  usize xPos = 0;
  for(usize i = 0; i < hyperGridBitMap.x_table.num_positions; i++)
  {
    usize gridPos = (i * hyperGridBitMap.x_table.row_length) + relativeGridBytePos;
    uint8 mask = 1;
    mask <<= bitGridOffset;
    uint8 result = hyperGridBitMap.x_table.grid_table[gridPos] & mask;
    if(result > 0)
    {
      xPos = i;
      break;
    }
  }
  SearchTablePositions(finalGridMask, searchSpace, xPos, hyperGridBitMap.x_table);

  usize yPos = 0;
  for(usize i = 0; i < hyperGridBitMap.y_table.num_positions; i++)
  {
    usize gridPos = (i * hyperGridBitMap.y_table.row_length) + relativeGridBytePos;
    uint8 mask = 1;
    mask <<= bitGridOffset;
    uint8 result = hyperGridBitMap.y_table.grid_table[gridPos] & mask;
    if(result > 0)
    {
      yPos = i;
      break;
    }
  }
  SearchTablePositions(finalGridMask, searchSpace, yPos, hyperGridBitMap.y_table);

  if constexpr(HGBPT::k_Dimensions == 3)
  {
    usize zPos = 0;
    for(usize i = 0; i < hyperGridBitMap.z_table.num_positions; i++)
    {
      usize gridPos = (i * hyperGridBitMap.z_table.row_length) + relativeGridBytePos;
      uint8 mask = 1;
      mask <<= bitGridOffset;
      uint8 result = hyperGridBitMap.z_table.grid_table[gridPos] & mask;
      if(result > 0)
      {
        zPos = i;
        break;
      }
    }
    SearchTablePositions(finalGridMask, searchSpace, zPos, hyperGridBitMap.z_table);
  }

  for(usize i = 0; i < finalGridMask.size(); i++)
  {
    if(finalGridMask[i] > 0)
    {
      for(uint8 bit = 0; bit < 8; bit++)
      {
        if((finalGridMask[i] & (1 << bit)) != 0)
        {
          neighborGridIds.push_back((i * 8) + bit);
        }
      }
    }
  }

  return neighborGridIds;
}

/**
 * @struct ClusterNode
 * @brief Stores one grid's union parent and feature identifier.
 */
struct ClusterNode
{
  int32 cluster_id = 0; // Feature identifier for a root grid.
  usize parent = 0;     // Parent grid identifier in the union forest.
};

/**
 * @struct ClusterForest
 * @brief Merges density-connected resident grids.
 */
struct ClusterForest
{
  std::vector<ClusterNode> cluster_forest_nodes; // State for every occupied grid.

  /**
   * @brief Creates one singleton cluster node for each occupied grid.
   * @param numGrids Number of occupied grids.
   */
  void initialize(usize numGrids)
  {
    cluster_forest_nodes.resize(numGrids);

    for(usize i = 0; i < cluster_forest_nodes.size(); i++)
    {
      cluster_forest_nodes[i].parent = i;
      cluster_forest_nodes[i].cluster_id = static_cast<int32>(i + 1);
    }
  }

  /** @brief Finds the canonical cluster root without recursive stack growth. */
  usize findClusterRoot(usize gridId) const
  {
    while(cluster_forest_nodes[gridId].parent != gridId)
    {
      gridId = cluster_forest_nodes[gridId].parent;
    }
    return gridId;
  }

  /** @brief Returns whether two grids already resolve to the same cluster. */
  bool infer(usize pGridId, usize qGridId) const
  {
    return findClusterRoot(pGridId) == findClusterRoot(qGridId);
  }

  /**
   * @brief Merges grids under the root with the lowest feature identifier.
   * @param gridIds Grids to merge.
   *
   * The selected root keeps feature numbering deterministic across merge order.
   */
  void mergeLRC(const std::vector<usize>& gridIds)
  {
    if(gridIds.size() < 2)
    {
      return;
    }

    std::vector<usize> rootClusterIdx = {};

    usize lowestClusterIdx = findClusterRoot(gridIds[0]);
    rootClusterIdx.push_back(lowestClusterIdx);
    for(usize i = 1; i < gridIds.size(); i++)
    {
      usize clusterIndex = findClusterRoot(gridIds[i]);
      rootClusterIdx.push_back(clusterIndex);
      if(cluster_forest_nodes[clusterIndex].cluster_id < cluster_forest_nodes[lowestClusterIdx].cluster_id)
      {
        lowestClusterIdx = clusterIndex;
      }
    }

    for(const usize clusterIdx : rootClusterIdx)
    {
      if(lowestClusterIdx != clusterIdx)
      {
        cluster_forest_nodes[clusterIdx].parent = lowestClusterIdx;
      }
    }
  }
};

/**
 * @class GDCF
 * @brief Performs resident grid-based DBSCAN clustering.
 * @tparam HGBPT Resident grid-index type.
 * @tparam T Coordinate value type.
 *
 * Random tuple comparisons are efficient in resident storage. DBSCANScanline
 * replaces these reads with bounded tiles for disk-backed stores.
 */
template <IsHGBP HGBPT, typename T>
class GDCF
{
public:
  GDCF() = delete;

  /**
   * @brief Creates a resident GDCF clustering operation.
   * @param shouldCancel Cancellation flag.
   * @param messageHandler Sends progress messages.
   * @param inputArray Resident coordinate store.
   * @param arrayPath Path of the clustering array, named in error messages.
   * @param epsilon DBSCAN neighborhood radius.
   * @param mask Selects coordinate tuples.
   * @param distMetric Distance metric for pairwise tests.
   */
  GDCF(const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, const AbstractDataStore<T>& inputArray, const DataPath& arrayPath, float32 epsilon,
       const std::unique_ptr<mask_compare_utilities::MaskCompare>& mask, cluster_utilities::DistanceMetric distMetric)
  : m_HyperGridBitMap(HGBPT(shouldCancel, messageHandler, inputArray, arrayPath, epsilon, mask))
  , m_Epsilon(epsilon)
  , m_InputDataStore(inputArray)
  , m_DistMetric(distMetric)
  , m_ShouldCancel(shouldCancel)
  , m_MessageHandler(messageHandler)
  {
  }

  /**
   * @brief Moves the grid construction result to the caller.
   * @return The coordinate or grid-sizing error, or success.
   *
   * GDCF forwards the constructor status without exposing its grid implementation.
   */
  Result<> takeInitializationResult()
  {
    return m_HyperGridBitMap.takeInitializationResult();
  }

  /**
   * @brief Forms core clusters and assigns connected border grids.
   * @param minPoints Minimum points that make a grid core.
   * @param parseOrder Order for core-grid processing.
   * @param seed Random generator seed for random orders.
   * @return Warning when no grid is core, or success otherwise.
   *
   * The method checks cancellation between grid passes.
   * Lowest-root union makes core-grid merges independent of merge order. Parse order can still control border-grid attachment.
   */
  Result<> cluster(usize minPoints, DBSCAN::ParseOrder parseOrder, std::mt19937_64::result_type seed = std::mt19937_64::default_seed)
  {
    m_MessageHandler.sendInfoMessage(" - Identifying core grids...");
    std::vector<usize> coreGridIds = {};
    for(usize i = 0; i < m_HyperGridBitMap.getGridVoxels().size(); i++)
    {
      if(m_HyperGridBitMap.getGridVoxels()[i].size() >= minPoints)
      {
        coreGridIds.push_back(i);
      }
    }
    if(coreGridIds.empty())
    {
      return MakeWarningVoidResult(-85640, "No clusters detected - If a mask is applied, verify that some points are unmasked. Otherwise, consider reducing the number of required points (`Minimum "
                                           "Points`) or increasing the acceptable distance (`Epsilon`).");
    }

    if(m_ShouldCancel)
    {
      return {};
    }

    m_MessageHandler.sendInfoMessage(" - Sorting grids according to supplied parse order...");
    switch(parseOrder)
    {
    case DBSCAN::ParseOrder::LowDensityFirst: {
      quickSortGrids(coreGridIds, 0, coreGridIds.size() - 1);
      break;
    }
    case DBSCAN::ParseOrder::Random:
    case DBSCAN::ParseOrder::SeededRandom: {
      std::mt19937_64 gen(seed);
      std::shuffle(coreGridIds.begin(), coreGridIds.end(), gen);
      break;
    }
    default:
      return MakeErrorResult(-85642, fmt::format("Unrecognized ParseOrder value: {}.", to_underlying(parseOrder)));
    }

    if(m_ShouldCancel)
    {
      return {};
    }

    m_MessageHandler.sendInfoMessage("Identifying Qualifying Independent Clusters:");
    m_ClusterForest.initialize(m_HyperGridBitMap.getGridVoxels().size());
    for(usize& coreGridId : coreGridIds)
    {
      if(m_ShouldCancel)
      {
        return {};
      }

      std::vector<usize> neighborGrids = NeighborGridQuery(coreGridId, m_HyperGridBitMap);

      std::vector<usize> cluster = {};
      cluster.push_back(coreGridId);
      for(const usize gridId : neighborGrids)
      {
        if(m_ClusterForest.infer(coreGridId, gridId))
        {
          continue;
        }

        if(canMerge(coreGridId, gridId))
        {
          if(m_HyperGridBitMap.getGridVoxels()[gridId].size() < minPoints && m_ClusterForest.cluster_forest_nodes[gridId].parent == gridId)
          {
            m_ClusterForest.cluster_forest_nodes[gridId].parent = coreGridId;
          }
          else
          {
            cluster.push_back(gridId);
          }
        }
      }

      m_ClusterForest.mergeLRC(cluster);
    }

    // Non-core grids attach to connected clusters or remain labeled as noise.
    m_MessageHandler.sendInfoMessage("Expanding and Merging Applicable Clusters:");
    usize loop = 1;
    usize operations = 0;
    do
    {
      m_MessageHandler.sendInfoMessage(fmt::format(" - Beginning cluster expansion pass: {}...", loop++));
      operations = 0;
      for(usize i = 0; i < m_HyperGridBitMap.getGridVoxels().size(); i++)
      {
        if(m_ShouldCancel)
        {
          return {};
        }

        if(m_HyperGridBitMap.getGridVoxels()[i].size() < minPoints)
        {
          std::vector<usize> neighborGrids = NeighborGridQuery(i, m_HyperGridBitMap);

          for(const usize gridId : neighborGrids)
          {
            if(m_ClusterForest.infer(i, gridId))
            {
              continue;
            }

            if(canMerge(i, gridId))
            {
              usize activeParent = m_ClusterForest.findClusterRoot(i);
              usize neighborGridParent = m_ClusterForest.findClusterRoot(gridId);
              if(activeParent == i)
              {
                if(m_HyperGridBitMap.getGridVoxels()[gridId].size() < minPoints && neighborGridParent == gridId)
                {
                  continue;
                }
                m_ClusterForest.cluster_forest_nodes[i].parent = neighborGridParent;
              }
              else
              {
                if(m_HyperGridBitMap.getGridVoxels()[gridId].size() < minPoints && neighborGridParent == gridId)
                {
                  m_ClusterForest.cluster_forest_nodes[gridId].parent = activeParent;
                }
                else
                {
                  if(m_ClusterForest.cluster_forest_nodes[activeParent].cluster_id < m_ClusterForest.cluster_forest_nodes[neighborGridParent].cluster_id)
                  {
                    m_ClusterForest.cluster_forest_nodes[neighborGridParent].parent = activeParent;
                  }
                  else
                  {
                    m_ClusterForest.cluster_forest_nodes[activeParent].parent = neighborGridParent;
                  }
                }
              }
              operations++;
            }
          }
        }
      }
    } while(operations > 0);

    m_MessageHandler.sendInfoMessage(" - Cleaning up cluster identifiers...");
    std::vector<usize> clusters = {};
    for(usize i = 0; i < m_ClusterForest.cluster_forest_nodes.size(); i++)
    {
      if(m_ClusterForest.cluster_forest_nodes[i].parent == i)
      {
        if(m_HyperGridBitMap.getGridVoxels()[i].size() >= minPoints)
        {
          clusters.push_back(i);
        }
        else
        {
          m_ClusterForest.cluster_forest_nodes[i].cluster_id = 0;
        }
      }
    }

    for(usize i = 0; i < clusters.size(); i++)
    {
      m_ClusterForest.cluster_forest_nodes[clusters[i]].cluster_id = static_cast<int32>(i + 1);
    }

    return {};
  }

  /** @brief Returns true when clustering created resident forest state. */
  bool forestBuilt() const
  {
    return !m_ClusterForest.cluster_forest_nodes.empty();
  }

  /** @brief Writes each point's final cluster ID, leaving masked/outlier points at zero. */
  Result<> label(AbstractDataStore<int32>& fIdsDataStore)
  {
    if(m_ClusterForest.cluster_forest_nodes.empty())
    {
      return MakeWarningVoidResult(-85640, "No clusters detected - If a mask is applied, verify that some points are unmasked. Otherwise, consider reducing the number of required points (`Minimum "
                                           "Points`) or increasing the acceptable distance (`Epsilon`).");
    }

    fIdsDataStore.fill(0);
    for(usize gridIdx = 0; gridIdx < m_HyperGridBitMap.getGridVoxels().size(); gridIdx++)
    {
      if(m_ShouldCancel)
      {
        return {};
      }

      int32 featureId = m_ClusterForest.cluster_forest_nodes[m_ClusterForest.findClusterRoot(gridIdx)].cluster_id;
      for(usize pointIdx : m_HyperGridBitMap.getGridVoxels()[gridIdx])
      {
        fIdsDataStore.setValue(pointIdx, featureId);
      }
    }

    return {};
  }

private:
  HGBPT m_HyperGridBitMap;

  ClusterForest m_ClusterForest = {};

  float32 m_Epsilon = 0.0f;
  const AbstractDataStore<T>& m_InputDataStore;
  cluster_utilities::DistanceMetric m_DistMetric;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;

  /**
   * @brief Partitions one density-sort range with Hoare's method.
   * @param sorted Grid identifiers ordered in place.
   * @param begin First index in the partition.
   * @param end Last index in the partition.
   * @return Last index in the lower partition.
   *
   * Hoare partitioning sorts in place and avoids another core-grid buffer.
   */
  usize processSection(std::vector<usize>& sorted, usize begin, usize end) const
  {
    const usize threshold = m_HyperGridBitMap.getGridVoxels()[sorted[begin]].size();

    usize front = begin;
    usize back = end;

    while(true)
    {
      while(m_HyperGridBitMap.getGridVoxels()[sorted[front]].size() < threshold)
      {
        front++;
      }

      while(m_HyperGridBitMap.getGridVoxels()[sorted[back]].size() > threshold)
      {
        back--;
      }

      if(front >= back)
      {
        return back;
      }

      std::swap(sorted[front], sorted[back]);
      front++;
      back--;
    }
  }

  /**
   * @brief Sorts grid identifiers by population for LowDensityFirst traversal.
   * @param sorted Grid identifiers ordered in place.
   * @param begin First index in the sort range.
   * @param end Last index in the sort range.
   */
  void quickSortGrids(std::vector<usize>& sorted, usize begin, usize end) const
  {
    while(begin < end)
    {
      const usize next = processSection(sorted, begin, end);
      if((next - begin) < (end - (next + 1)))
      {
        quickSortGrids(sorted, begin, next);
        begin = next + 1;
      }
      else
      {
        quickSortGrids(sorted, next + 1, end);
        end = next;
      }
    }
  }

  // In-core path: direct random access via operator[] is fast.
  // For each pair of points (one from each grid cell), compute the distance
  // and return true as soon as any pair is within epsilon. With in-memory data,
  // operator[] is a pointer dereference, so random access to arbitrary tuple
  // indices is efficient. For OOC data, see DBSCANScanline's readGridCellCoords().
  /** @brief Tests whether any point pair across two candidate grids lies within epsilon. */
  bool canMerge(usize pGridId, usize qGridId) const
  {
    for(usize pPointId : m_HyperGridBitMap.getGridVoxels()[pGridId])
    {
      if(m_ShouldCancel)
      {
        return false;
      }
      for(usize qPointId : m_HyperGridBitMap.getGridVoxels()[qGridId])
      {
        float64 dist = cluster_utilities::GetDistance(m_InputDataStore, (HGBPT::k_Dimensions * pPointId), m_InputDataStore, (HGBPT::k_Dimensions * qPointId), HGBPT::k_Dimensions, m_DistMetric);
        if(dist < m_Epsilon)
        {
          return true;
        }
      }
    }
    return false;
  }
};

/**
 * @brief Runs one resident GDCF specialization through clustering and labeling.
 * @tparam AlgorithmT GDCF specialization type.
 * @tparam T Coordinate value type.
 * @param inputValues DBSCAN parameters.
 * @param inputArray Resident coordinate store.
 * @param mask Selects coordinate tuples.
 * @param featureIds Receives final feature identifiers.
 * @param messageHandler Sends progress messages.
 * @param shouldCancel Cancellation flag.
 * @return Warning, error, or success from grid construction, clustering, and labeling.
 */
template <class AlgorithmT, typename T>
Result<> RunAlgorithm(const DBSCANInputValues* inputValues, const AbstractDataStore<T>& inputArray, const std::unique_ptr<mask_compare_utilities::MaskCompare>& mask, Int32ArrayType& featureIds,
                      const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
{
  messageHandler.sendInfoMessage("Partitioning Input Data:");
  AlgorithmT algorithm = AlgorithmT(shouldCancel, messageHandler, inputArray, inputValues->clustering_array_path, inputValues->epsilon, mask, inputValues->distance_metric);

  Result<> initializationResult = algorithm.takeInitializationResult();
  if(initializationResult.invalid())
  {
    return initializationResult;
  }

  if(shouldCancel)
  {
    return {};
  }

  messageHandler.sendInfoMessage("Clustering:");
  Result<> result = algorithm.cluster(inputValues->min_points, static_cast<DBSCAN::ParseOrder>(inputValues->parse_order), inputValues->seed);
  if(result.invalid())
  {
    return result;
  }
  if(!algorithm.forestBuilt())
  {
    return result;
  }

  if(shouldCancel)
  {
    return {};
  }

  messageHandler.sendInfoMessage("Labeling:");
  return algorithm.label(featureIds.getDataStoreRef());
}

/**
 * @struct DBSCANDirectFunctor
 * @brief Dispatches resident DBSCAN by coordinate type and dimension.
 */
struct DBSCANDirectFunctor
{
  /**
   * @brief Selects a two- or three-dimensional GDCF specialization.
   * @tparam T Coordinate value type.
   * @param inputValues DBSCAN parameters.
   * @param clusterArray Coordinate array.
   * @param mask Selects coordinate tuples.
   * @param featureIds Receives final feature identifiers.
   * @param messageHandler Sends progress messages.
   * @param shouldCancel Cancellation flag.
   * @return Result from the selected specialization, or an error for another component count.
   */
  template <typename T>
  Result<> operator()(const DBSCANInputValues* inputValues, const IDataArray& clusterArray, const std::unique_ptr<mask_compare_utilities::MaskCompare>& mask, Int32ArrayType& featureIds,
                      const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
  {
    const auto& inputArray = dynamic_cast<const DataArray<T>&>(clusterArray).getDataStoreRef();
    if(inputArray.getNumberOfComponents() == 2)
    {
      return RunAlgorithm<GDCF<HyperGridBitMap2D, T>, T>(inputValues, inputArray, mask, featureIds, messageHandler, shouldCancel);
    }
    if(inputArray.getNumberOfComponents() == 3)
    {
      return RunAlgorithm<GDCF<HyperGridBitMap3D, T>, T>(inputValues, inputArray, mask, featureIds, messageHandler, shouldCancel);
    }

    return MakeErrorResult(-54060, fmt::format("Input array has {} components but only 2 or 3 are accepted.", inputArray.getNumberOfComponents()));
  }
};
} // namespace

DBSCANDirect::DBSCANDirect(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, const DBSCANInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> DBSCANDirect::operator()()
{
  const IFilter::MessageHandler& messageHandler = m_MessageHandler;

  auto& clusteringArray = m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->clustering_array_path);
  auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);

  std::unique_ptr<mask_compare_utilities::MaskCompare> maskCompare;
  if(m_InputValues->use_mask)
  {
    try
    {
      maskCompare = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_InputValues->mask_array_path);
    } catch(const std::out_of_range& exception)
    {
      std::string message = fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_InputValues->mask_array_path.toString());
      return MakeErrorResult(-54060, message);
    }
  }
  else
  {
    maskCompare = std::make_unique<AllTrueMaskCompare>();
  }

  Result<> result = ExecuteDataFunction(DBSCANDirectFunctor{}, clusteringArray.getDataType(), m_InputValues, clusteringArray, maskCompare, featureIds, messageHandler, m_ShouldCancel);
  if(result.invalid())
  {
    return result;
  }

  if(m_ShouldCancel)
  {
    return {};
  }

  messageHandler.sendInfoMessage("Resizing clustering Attribute Matrix:");
  auto& featureIdsDataStore = featureIds.getDataStoreRef();
  const int32 maxCluster = featureIdsDataStore.getSize() == 0 ? 0 : *std::ranges::max_element(featureIdsDataStore);
  auto& clusters = m_DataStructure.getDataRefAs<AttributeMatrix>(m_InputValues->feature_am);
  return MergeResults(std::move(result), clusters.resizeTuples({static_cast<usize>(maxCluster) + 1}));
}
