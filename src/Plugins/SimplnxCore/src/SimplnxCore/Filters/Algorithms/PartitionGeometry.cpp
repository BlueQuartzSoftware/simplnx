#include "PartitionGeometry.hpp"

#include "PartitionGeometryDirect.hpp"
#include "PartitionGeometryScanline.hpp"

#include "SimplnxCore/Filters/PartitionGeometryFilter.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

using namespace nx::core;

namespace
{
constexpr int32 k_PartitionIdRange = -86173;
constexpr int32 k_PartitionGridProductTooLarge = -86213;
constexpr int32 k_PartitionCountTooLarge = -86214;
constexpr int32 k_PartitionIndexConversion = -86215;

Result<> ValidateExistingPartitionGrid(const ImageGeom& grid, const DataPath& path, int32 startingFeatureId)
{
  const auto dimensions = grid.getDimensions();
  usize product = 1;
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(dimensions[axis] > std::numeric_limits<usize>::max() / product)
    {
      return MakeErrorResult(k_PartitionGridProductTooLarge, fmt::format("The total number of cells in partition grid '{}' is too large. The dimensions are {}. Use a smaller grid.", path.toString(),
                                                                         string_utilities::FormatDimensions3D(dimensions)));
    }
    product *= dimensions[axis];
  }
  auto result = detail::CheckPartitionIdRange(product, startingFeatureId);
  if(result.invalid())
  {
    result.errors().front().message = fmt::format("Partition grid '{}': {}", path.toString(), result.errors().front().message);
  }
  return result;
}

// Keep the same coordinate arithmetic as ImageGeom::getIndex().
bool IsOutsideAxis(float32 coordinate, usize dimension, float32 origin, float32 spacing)
{
  return coordinate < origin || coordinate > (static_cast<float32>(dimension) * spacing + origin);
}

std::optional<usize> TryConvertPartitionAxis(float32 coordinate, float32 origin, float32 spacing)
{
  const float32 coordinateIndex = std::floor((coordinate - origin) / spacing);
  const float64 exclusiveBound = std::ldexp(1.0, std::numeric_limits<usize>::digits);
  if(!std::isfinite(coordinateIndex) || coordinateIndex < 0 || static_cast<float64>(coordinateIndex) >= exclusiveBound)
  {
    return {};
  }
  return static_cast<usize>(coordinateIndex);
}
} // namespace

Result<std::optional<usize>> nx::core::ComputeCheckedPartitionIndex(const ImageGeom& grid, const FloatVec3Type& coordinate, const DataPath& inputPath, usize elementIndex)
{
  const auto dimensions = grid.getDimensions();
  const auto origin = grid.getOrigin();
  const auto spacing = grid.getSpacing();
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(IsOutsideAxis(coordinate[axis], dimensions[axis], origin[axis], spacing[axis]))
    {
      return {std::optional<usize>{}};
    }
  }
  std::array<usize, 3> indices = {};
  for(usize axis = 0; axis < 3; ++axis)
  {
    const auto index = TryConvertPartitionAxis(coordinate[axis], origin[axis], spacing[axis]);
    if(!index.has_value())
    {
      return MakeErrorResult<std::optional<usize>>(k_PartitionIndexConversion, fmt::format("Partition Geometry cannot map the {} coordinate at element index {} of input geometry '{}' to partition "
                                                                                           "grid '{}'. The value is {}. Check the coordinate and the partition grid origin and spacing.",
                                                                                           "XYZ"[axis], elementIndex, inputPath.toString(), grid.getName(), coordinate[axis]));
    }
    indices[axis] = *index;
    if(indices[axis] >= dimensions[axis])
    {
      return {std::optional<usize>{}};
    }
  }
  return {std::optional<usize>{dimensions[1] * dimensions[0] * indices[2] + dimensions[0] * indices[1] + indices[0]}};
}

Result<> nx::core::detail::CheckPartitionIdRange(usize partitionCount, int32 startingFeatureId)
{
  if(partitionCount == 0)
  {
    return {};
  }
  const usize maximumIndex = partitionCount - 1;
  const auto maximumId = std::numeric_limits<int32>::max();
  if(maximumIndex > static_cast<usize>(maximumId))
  {
    return MakeErrorResult(k_PartitionCountTooLarge, fmt::format("The partition count {} is too large. Use at most {} partitions.", partitionCount, static_cast<usize>(maximumId) + 1));
  }
  if(static_cast<int64>(startingFeatureId) + static_cast<int64>(maximumIndex) > maximumId)
  {
    return MakeErrorResult(k_PartitionIdRange, fmt::format("Starting Feature ID {} and partition count {} give a Feature ID above {}. Decrease Starting Feature ID or use fewer partitions.",
                                                           startingFeatureId, partitionCount, maximumId));
  }
  return {};
}

PartitionGeometry::PartitionGeometry(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, PartitionGeometryInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(messageHandler)
{
}

Result<> PartitionGeometry::operator()()
{
  const auto partitioningMode = static_cast<PartitionGeometryFilter::PartitioningMode>(m_InputValues->partitioning_mode);
  const bool existing = partitioningMode == PartitionGeometryFilter::PartitioningMode::ExistingPartitionGrid;
  const DataPath& gridPath = existing ? m_InputValues->existing_partition_grid_path : m_InputValues->partition_grid_geom_path;
  const auto& grid = m_DataStructure.getDataRefAs<ImageGeom>(gridPath);
  const auto dimensions = grid.getDimensions();
  const DataPath partitionIdsPath = m_InputValues->input_geom_cell_am_path.createChildPath(m_InputValues->partition_ids_array_name);
  auto& partitionIds = m_DataStructure.getDataRefAs<Int32ArrayType>(partitionIdsPath);
  if(existing && (dimensions[0] == 0 || dimensions[1] == 0 || dimensions[2] == 0))
  {
    // No input element can map to an empty grid. Fill the IDs without reading coordinates.
    auto& store = partitionIds.getDataStoreRef();
    std::array<int32, 4096> buffer = {};
    buffer.fill(m_InputValues->out_of_bounds_feature_id);
    for(usize offset = 0; offset < store.getSize() && !m_ShouldCancel;)
    {
      const usize count = std::min(buffer.size(), store.getSize() - offset);
      auto result = store.copyFromBuffer(offset, nonstd::span<const int32>(buffer.data(), count));
      if(result.invalid())
      {
        return result;
      }
      offset += count;
    }
    return {};
  }

  if(existing)
  {
    auto gridResult = ValidateExistingPartitionGrid(grid, gridPath, m_InputValues->starting_feature_id);
    if(gridResult.invalid())
    {
      return gridResult;
    }
  }

  const IDataArray* partitionGridFeatureIdsArrayPtr = nullptr;
  if(!existing)
  {
    const DataPath partitionGridFeatureIdsPath =
        m_InputValues->partition_grid_geom_path.createChildPath(m_InputValues->partition_grid_cell_am_name).createChildPath(m_InputValues->partition_grid_feature_i_ds_array_name);
    partitionGridFeatureIdsArrayPtr = m_DataStructure.getDataAs<Int32ArrayType>(partitionGridFeatureIdsPath);
  }

  const IDataArray* verticesArrayPtr = nullptr;
  const IGeometry& geometry = m_DataStructure.getDataRefAs<IGeometry>(m_InputValues->input_geometry_to_partition);
  switch(geometry.getGeomType())
  {
  case IGeometry::Type::Vertex:
  case IGeometry::Type::Edge:
  case IGeometry::Type::Triangle:
  case IGeometry::Type::Quad:
  case IGeometry::Type::Tetrahedral:
  case IGeometry::Type::Hexahedral: {
    const auto& nodeGeom = m_DataStructure.getDataRefAs<INodeGeometry0D>(m_InputValues->input_geometry_to_partition);
    verticesArrayPtr = nodeGeom.getVertices();
    break;
  }
  default:
    break;
  }

  const IDataArray* maskArrayPtr = m_InputValues->use_vertex_mask ? m_DataStructure.getDataAs<BoolArrayType>(m_InputValues->vertex_mask_path) : nullptr;
  return DispatchAlgorithm<PartitionGeometryDirect, PartitionGeometryScanline>({&partitionIds, partitionGridFeatureIdsArrayPtr, verticesArrayPtr, maskArrayPtr}, m_DataStructure, m_MessageHandler,
                                                                               m_ShouldCancel, m_InputValues);
}
