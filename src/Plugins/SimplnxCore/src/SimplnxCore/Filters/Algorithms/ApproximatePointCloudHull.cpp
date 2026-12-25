#include "ApproximatePointCloudHull.hpp"

#include <algorithm>
#include <array>

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <cmath>
#include <limits>

using namespace nx::core;

namespace
{
constexpr nx::core::int32 k_GridAxisTooLarge = -86133;
constexpr nx::core::int32 k_VoxelBoundsRepresentation = -86132;
constexpr nx::core::int32 k_GridBorderOutOfRange = -86236;
constexpr nx::core::int32 k_GridCellCountOverflow = -86238;
constexpr nx::core::int32 k_GridContainerTooLarge = -86239;
constexpr nx::core::int32 k_VertexVoxelOutOfRange = -86248;

bool ValidNeighbor(const SizeVec3Type& dims, const std::array<int64, 78>& neighborhood, usize index, int64 x, int64 y, int64 z)
{
  int64 modX = x + neighborhood[3 * index + 0];
  int64 modY = y + neighborhood[3 * index + 1];
  int64 modZ = z + neighborhood[3 * index + 2];

  return (modX >= 0 && modX < dims[0]) && (modY >= 0 && modY < dims[1]) && (modZ >= 0 && modZ < dims[2]);
}
} // namespace

// -----------------------------------------------------------------------------
ApproximatePointCloudHull::ApproximatePointCloudHull(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                     ApproximatePointCloudHullInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> ApproximatePointCloudHull::operator()()
{
  float inverseResolution[3] = {1.0f / m_InputValues->grid_resolution[0], 1.0f / m_InputValues->grid_resolution[1], 1.0f / m_InputValues->grid_resolution[2]};

  auto* sourcePtr = m_DataStructure.getDataAs<VertexGeom>(m_InputValues->input_vertex_geometry_path);
  auto* vertsPtr = sourcePtr->getVertices();

  DataStructure temp;
  auto* samplingGridPtr = ImageGeom::Create(temp, "Image Geometry");
  if(auto result = samplingGridPtr->setSpacing(m_InputValues->grid_resolution[0], m_InputValues->grid_resolution[1], m_InputValues->grid_resolution[2]); result.invalid())
  {
    return result;
  }

  auto count = ResolveTupleCount(vertsPtr->getNumberOfTuples(), vertsPtr->getName());
  if(count.invalid())
  {
    return ConvertResult(std::move(count));
  }
  const usize numVerts = count.value();
  auto& vertex = vertsPtr->getDataStoreRef();

  std::vector<float32> meshMaxExtents;
  std::vector<float32> meshMinExtents;

  for(usize i = 0; i < 3; i++)
  {
    meshMaxExtents.push_back(std::numeric_limits<float>::lowest());
    meshMinExtents.push_back(std::numeric_limits<float>::max());
  }

  // The current extent is the first argument, so a NaN coordinate never replaces it.
  for(int64 i = 0; i < numVerts; i++)
  {
    meshMaxExtents[0] = std::max<float>(meshMaxExtents[0], vertex[3 * i]);
    meshMaxExtents[1] = std::max<float>(meshMaxExtents[1], vertex[3 * i + 1]);
    meshMaxExtents[2] = std::max<float>(meshMaxExtents[2], vertex[3 * i + 2]);
    meshMinExtents[0] = std::min<float>(meshMinExtents[0], vertex[3 * i]);
    meshMinExtents[1] = std::min<float>(meshMinExtents[1], vertex[3 * i + 1]);
    meshMinExtents[2] = std::min<float>(meshMinExtents[2], vertex[3 * i + 2]);
  }

  std::array<float64, 3> minimumVoxelCoordinates = {};
  std::array<float64, 3> maximumVoxelCoordinates = {};
  for(usize axis = 0; axis < 3; ++axis)
  {
    minimumVoxelCoordinates[axis] = std::floor(meshMinExtents[axis] * inverseResolution[axis]);
    maximumVoxelCoordinates[axis] = std::floor(meshMaxExtents[axis] * inverseResolution[axis]);
  }
  // The returned dimensions include an empty one-voxel border on each side of the occupied grid.
  auto gridResult = ValidateGridRepresentation(minimumVoxelCoordinates, maximumVoxelCoordinates);
  if(gridResult.invalid())
  {
    return ConvertResult(std::move(gridResult));
  }
  std::array<int64, 3> bboxMin = {};

  // Validation guarantees each lower bound is an integer above the int64 minimum, so the border is subtracted exactly.
  for(usize axis = 0; axis < 3; ++axis)
  {
    bboxMin[axis] = static_cast<int64>(minimumVoxelCoordinates[axis]) - 1;
  }

  const SizeVec3Type dims = gridResult.value();
  samplingGridPtr->setDimensions(dims);

  int64 multiplier[3] = {1, static_cast<int64>(samplingGridPtr->getNumXCells()), static_cast<int64>(samplingGridPtr->getNumXCells() * samplingGridPtr->getNumYCells())};
  std::vector<std::vector<int64>> vertsInVoxels(samplingGridPtr->getNumberOfCells());

  ThrottledMessageHandler progressThrottle(m_MessageHandler);
  progressThrottle.reset(numVerts, "Mapping Vertices to Voxels");
  const std::string inputVertexGeometryPath = m_InputValues->input_vertex_geometry_path.toString();

  for(int64 v = 0; v < numVerts; v++)
  {
    if(v % 4096 == 0)
    {
      if(m_ShouldCancel)
      {
        return {};
      }
      if(v > 0)
      {
        progressThrottle.updatePercent(v);
      }
    }
    std::array<int64, 3> offset = {};
    for(usize axis = 0; axis < offset.size(); ++axis)
    {
      const float32 coordinate = (*vertsPtr)[3 * v + axis];
      const float64 voxel = std::floor(coordinate * inverseResolution[axis]);
      // The occupied bounds lie one cell inside the padded grid and fit int64.
      if(!std::isfinite(voxel) || voxel < minimumVoxelCoordinates[axis] || voxel > maximumVoxelCoordinates[axis])
      {
        return MakeErrorResult(k_VertexVoxelOutOfRange,
                               fmt::format("The {} coordinate ({}) of vertex {} in Vertex Geometry '{}' cannot map to a voxel. Check the coordinates or increase Grid Resolution.", "XYZ"[axis],
                                           coordinate, v, inputVertexGeometryPath));
      }
      offset[axis] = static_cast<int64>(voxel) - bboxMin[axis];
    }
    const int64 index = offset[0] * multiplier[0] + offset[1] * multiplier[1] + offset[2] * multiplier[2];
    vertsInVoxels[index].push_back(v);
  }

  progressThrottle.updatePercent(numVerts);

  std::vector<float> tmpVerts;
  std::array<int64, 78> neighborhood = {1,  0, 0,  -1, 0, 0, 0, 1, 0,  0, -1, 0, 0, 0,  1,  0, 0, -1, 1, 1, 0,  -1, 1,  0, 1, -1, 0,  -1, -1, 0, 1,  0, 1,  1,  0,  -1, -1, 0,  1,
                                        -1, 0, -1, 0,  1, 1, 0, 1, -1, 0, -1, 1, 0, -1, -1, 1, 1, 1,  1, 1, -1, 1,  -1, 1, 1, -1, -1, -1, 1,  1, -1, 1, -1, -1, -1, 1,  -1, -1, -1};

  progressThrottle.reset(dims[2], "Trimming Interior Voxels");
  int64 vertCounter = 0;
  float xAvg = 0.0f;
  float yAvg = 0.0f;
  float zAvg = 0.0f;

  for(int64 z = 0; z < dims[2]; z++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    for(int64 y = 0; y < dims[1]; y++)
    {
      for(int64 x = 0; x < dims[0]; x++)
      {
        usize index = (z * dims[1] * dims[0]) + (y * dims[0]) + x;
        if(vertsInVoxels[index].empty())
        {
          continue;
        }

        usize emtpyNeighbors = 0;

        for(usize n = 0; n < 26; n++)
        {
          if(ValidNeighbor(dims, neighborhood, n, x, y, z))
          {
            usize neighborIndex = ((z + neighborhood[3 * n + 2]) * dims[1] * dims[0]) + ((y + neighborhood[3 * n + 1]) * dims[0]) + (x + neighborhood[3 * n + 0]);
            if(vertsInVoxels[neighborIndex].empty())
            {
              emtpyNeighbors++;
            }
          }
        }

        if(emtpyNeighbors > m_InputValues->min_empty_neighbors)
        {
          for(auto vert : vertsInVoxels[index])
          {
            vertCounter++;
            xAvg += (*vertsPtr)[3 * vert + 0];
            yAvg += (*vertsPtr)[3 * vert + 1];
            zAvg += (*vertsPtr)[3 * vert + 2];
          }
          xAvg /= static_cast<float>(vertCounter);
          yAvg /= static_cast<float>(vertCounter);
          zAvg /= static_cast<float>(vertCounter);
          tmpVerts.push_back(xAvg);
          tmpVerts.push_back(yAvg);
          tmpVerts.push_back(zAvg);
          vertCounter = 0;
          xAvg = 0.0f;
          yAvg = 0.0f;
          zAvg = 0.0f;
        }
      }
    }
    progressThrottle.updateCount(z + 1);
  }

  auto* hullPtr = m_DataStructure.getDataAs<VertexGeom>(m_InputValues->output_vertex_geometry_path);
  Result<> resizeResult = hullPtr->resizeVertexList(tmpVerts.size() / 3);
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  if(hullPtr->getVertexAttributeMatrix() != nullptr)
  {
    resizeResult = hullPtr->getVertexAttributeMatrix()->resizeTuples({tmpVerts.size() / 3});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
  }
  auto* hullVertsPtr = hullPtr->getVertices();
  auto* tmpVertDataPtr = tmpVerts.data();
  for(usize i = 0; i < hullPtr->getNumberOfVertices() * 3; i++)
  {
    (*hullVertsPtr)[i] = tmpVertDataPtr[i];
  }

  return {};
}

// -----------------------------------------------------------------------------
Result<SizeVec3Type> ApproximatePointCloudHull::ValidateGridRepresentation(const std::array<float64, 3>& minimumVoxelCoordinates, const std::array<float64, 3>& maximumVoxelCoordinates)
{
  const float64 exclusiveBound = std::ldexp(1.0, 63);
  const uint64 signedLimit = static_cast<uint64>(std::numeric_limits<int64>::max());
  SizeVec3Type dimensions;
  usize product = 1;
  for(usize axis = 0; axis < 3; ++axis)
  {
    const float64 minimum = minimumVoxelCoordinates[axis];
    const float64 maximum = maximumVoxelCoordinates[axis];
    if(!std::isfinite(minimum) || !std::isfinite(maximum) || minimum < -exclusiveBound || maximum < -exclusiveBound || minimum >= exclusiveBound || maximum >= exclusiveBound ||
       std::floor(minimum) != minimum || std::floor(maximum) != maximum)
    {
      return MakeErrorResult<SizeVec3Type>(
          k_VoxelBoundsRepresentation,
          fmt::format("Grid Resolution gives invalid voxel bounds on the {} axis (minimum {}, maximum {}). Increase Grid Resolution or check the input coordinates.", "XYZ"[axis], minimum, maximum));
    }
    if(minimum == -exclusiveBound)
    {
      return MakeErrorResult<SizeVec3Type>(k_GridBorderOutOfRange,
                                           fmt::format("Grid Resolution leaves no room for the empty border below voxel {} on the {} axis. Increase Grid Resolution.", minimum, "XYZ"[axis]));
    }
    // The border is added in integer arithmetic so float rounding cannot remove it. The upper bound is below 2^63, so adding 1 cannot overflow.
    const int64 lower = static_cast<int64>(minimum) - 1;
    const int64 upper = static_cast<int64>(maximum) + 1;
    // Unsigned subtraction preserves the exact nonnegative difference across the signed zero boundary.
    const uint64 difference = static_cast<uint64>(upper) - static_cast<uint64>(lower);
    if(upper < lower || difference >= signedLimit || difference >= std::numeric_limits<usize>::max())
    {
      return MakeErrorResult<SizeVec3Type>(
          k_GridAxisTooLarge,
          fmt::format("Grid Resolution gives too many cells on the {} axis (voxel {} through {}). Increase Grid Resolution or use a smaller point cloud.", "XYZ"[axis], lower, upper));
    }
    dimensions[axis] = static_cast<usize>(difference + 1);
    if(dimensions[axis] > std::numeric_limits<usize>::max() / product)
    {
      return MakeErrorResult<SizeVec3Type>(
          k_GridCellCountOverflow,
          fmt::format("Grid Resolution gives a total cell count that is too large ({} cells on the {} axis and {} across the preceding axes). Increase Grid Resolution or use a "
                      "smaller point cloud.",
                      dimensions[axis], "XYZ"[axis], product));
    }
    product *= dimensions[axis];
  }
  if(product > std::numeric_limits<usize>::max() / sizeof(std::vector<int64>) || product > std::vector<std::vector<int64>>{}.max_size())
  {
    return MakeErrorResult<SizeVec3Type>(k_GridContainerTooLarge,
                                         fmt::format("Grid Resolution gives a grid with {} cells ({}), which is too large to store. Increase Grid Resolution or use a smaller point cloud.", product,
                                                     string_utilities::FormatDimensions3D(dimensions)));
  }
  return {dimensions};
}
