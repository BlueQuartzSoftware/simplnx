#include "SampleSurfaceMesh.hpp"

#include "simplnx/Common/BoundingBox.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/Math/GeometryMath.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <nonstd/span.hpp>

#include <chrono>
#include <limits>
#include <memory>
#include <utility>

using namespace nx::core;

namespace
{
/**
 * @struct FeatureBoundingVolume
 * @brief Stores one feature bounding box and its ray-test radius.
 *
 * Both values depend only on triangle geometry. Precomputation lets all sample
 * points reuse them.
 */
struct FeatureBoundingVolume
{
  BoundingBox3DfType box;
  float32 radius = 0.0f;
};

/**
 * @class SliceSampleSurfaceMeshImpl
 * @brief Assigns one slice of sample points to the first enclosing feature.
 * @tparam OutputT Specifies the output feature-ID type.
 * @tparam FaceIndexT Stores triangle indices independently of the face labels.
 *
 * Parallel ranges read immutable face lists and bounding data. They write
 * different slice-output positions. Triangle geometry reads use the concrete
 * store contract described by SampleSurfaceMesh.
 */
template <typename OutputT, typename FaceIndexT>
class SliceSampleSurfaceMeshImpl
{
public:
  SliceSampleSurfaceMeshImpl(const TriangleGeom& faces, const std::vector<std::vector<FaceIndexT>>& faceLists, const std::vector<BoundingBox3DfType>& faceBBs,
                             const std::vector<FeatureBoundingVolume>& featureBounds, const std::vector<FloatVec3Type>& slicePoints, nonstd::span<OutputT> sliceOutput,
                             const std::atomic_bool& shouldCancel)
  : m_Faces(faces)
  , m_FaceLists(faceLists)
  , m_FaceBBs(faceBBs)
  , m_FeatureBounds(featureBounds)
  , m_SlicePoints(slicePoints)
  , m_SliceOutput(sliceOutput)
  , m_ShouldCancel(shouldCancel)
  {
  }
  ~SliceSampleSurfaceMeshImpl() = default;

  SliceSampleSurfaceMeshImpl(const SliceSampleSurfaceMeshImpl&) = default;
  SliceSampleSurfaceMeshImpl(SliceSampleSurfaceMeshImpl&&) noexcept = default;
  SliceSampleSurfaceMeshImpl& operator=(const SliceSampleSurfaceMeshImpl&) = delete;
  SliceSampleSurfaceMeshImpl& operator=(SliceSampleSurfaceMeshImpl&&) = delete;

  /**
   * @brief Processes one disjoint sample-point range.
   * @param range Specifies the half-open local point range.
   */
  void operator()(const Range& range) const
  {
    const usize numFeatures = m_FeatureBounds.size();
    for(usize i = range.min(); i < range.max(); i++)
    {
      // One point can require a test against every feature. Check cancellation
      // per point to bound response latency during this expensive inner work.
      if(m_ShouldCancel)
      {
        return;
      }

      const FloatVec3Type point = m_SlicePoints[i];
      OutputT assignedFeature = 0;
      for(usize featureId = 0; featureId < numFeatures; featureId++)
      {
        const FeatureBoundingVolume& featureBounds = m_FeatureBounds[featureId];
        char code = geometry_math::IsPointInPolyhedron(m_Faces, m_FaceLists[featureId], m_FaceBBs, point, featureBounds.box, featureBounds.radius);
        if(code == 'i' || code == 'V' || code == 'E' || code == 'F')
        {
          assignedFeature = static_cast<OutputT>(featureId);
          break;
        }
      }
      m_SliceOutput[i] = assignedFeature;
    }
  }

private:
  const TriangleGeom& m_Faces;
  const std::vector<std::vector<FaceIndexT>>& m_FaceLists;
  const std::vector<BoundingBox3DfType>& m_FaceBBs;
  const std::vector<FeatureBoundingVolume>& m_FeatureBounds;
  const std::vector<FloatVec3Type>& m_SlicePoints;
  nonstd::span<OutputT> m_SliceOutput;
  const std::atomic_bool& m_ShouldCancel;
};

/**
 * @struct SampleSlicesFunctor
 * @brief Dispatches the bounded Z-slice loop for an output feature-ID type.
 */
struct SampleSlicesFunctor
{
  DataType face_label_type;

  /**
   * @brief Generates, tests, and writes all sampling-grid slices.
   * @tparam OutputT Specifies the output feature-ID type.
   * @tparam FaceIndexT Stores triangle indices independently of the face labels.
   * @param algorithm Supplies grid dimensions and serial slice-point generation.
   * @param triangleGeom Supplies the surface geometry.
   * @param faceLists Maps each feature to triangle indices.
   * @param faceBBs Supplies one bounding box per triangle.
   * @param featureBounds Supplies one precomputed bounding volume per feature.
   * @param polyIds Receives output feature IDs.
   * @param shouldCancel Supplies the cancellation flag.
   * @param messageHandler Reports progress.
   * @return Valid result, bulk-write error, or feature-ID overflow error.
   */
  template <typename OutputT, typename FaceIndexT>
  Result<> operator()(SampleSurfaceMesh* algorithm, const TriangleGeom& triangleGeom, const std::vector<std::vector<FaceIndexT>>& faceLists, const std::vector<BoundingBox3DfType>& faceBBs,
                      const std::vector<FeatureBoundingVolume>& featureBounds, IDataArray& polyIds, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
  {
    const usize maxFeatureId = faceLists.size() - 1;
    if(!std::in_range<OutputT>(maxFeatureId))
    {
      return MakeErrorResult(-158630, fmt::format("Face label {} of type {} exceeds the maximum feature ID ({}) for {}. Select a wider output type.", maxFeatureId,
                                                  DataTypeToString(face_label_type).view(), std::numeric_limits<OutputT>::max(), DataTypeToString(polyIds.getDataType()).view()));
    }

    auto& outputStore = polyIds.getIDataStoreRefAs<AbstractDataStore<OutputT>>();

    const SizeVec3Type gridDims = algorithm->getGridDimensions();
    const usize cellsPerSlice = gridDims.getX() * gridDims.getY();
    const usize numSlices = gridDims.getZ();

    messageHandler.sendInfoMessage("Sampling triangle geometry ...");
    algorithm->resetProgress(numSlices, "Sampling triangle geometry");

    // Reuse point and output buffers whose size is proportional to one XY slice.
    std::vector<FloatVec3Type> slicePoints(cellsPerSlice);
    auto sliceOutput = std::make_unique<OutputT[]>(cellsPerSlice);

    for(usize zSlice = 0; zSlice < numSlices; zSlice++)
    {
      if(shouldCancel)
      {
        break;
      }

      // Serial increasing-Z generation preserves a stateful random draw sequence.
      algorithm->generateSlicePoints(zSlice, slicePoints);

      SliceSampleSurfaceMeshImpl<OutputT, FaceIndexT> impl(triangleGeom, faceLists, faceBBs, featureBounds, slicePoints, nonstd::span<OutputT>(sliceOutput.get(), cellsPerSlice), shouldCancel);
      ParallelDataAlgorithm dataAlg;
      dataAlg.setRange(0, cellsPerSlice);
      dataAlg.execute(impl);

      if(shouldCancel)
      {
        break;
      }

      Result<> copyResult = outputStore.copyFromBuffer(zSlice * cellsPerSlice, nonstd::span<const OutputT>(sliceOutput.get(), cellsPerSlice));
      if(copyResult.invalid())
      {
        return copyResult;
      }

      algorithm->sendThreadSafeProgressMessage(1);
    }

    messageHandler.sendInfoMessage("Complete");

    return {};
  }
};

/**
 * @struct SampleSurfaceMeshFunctor
 * @brief Dispatches face-label processing for one runtime integer type.
 * @tparam FaceIndexT Unsigned type that can hold the largest triangle index.
 */
template <typename FaceIndexT>
struct SampleSurfaceMeshFunctor
{
  /**
   * @brief Builds mesh lookup data and starts bounded slice sampling.
   * @tparam T Specifies the face-label integer type.
   * @param algorithm Supplies slice generation.
   * @param triangleGeom Supplies the surface geometry.
   * @param iFaceLabels Supplies two feature labels per triangle.
   * @param polyIds Receives cell feature IDs.
   * @param shouldCancel Supplies the cancellation flag.
   * @param messageHandler Reports progress.
   * @return Valid result, bulk-write error, or feature-ID overflow error.
   */
  template <typename T>
  Result<> operator()(SampleSurfaceMesh* algorithm, const TriangleGeom& triangleGeom, const IDataArray& iFaceLabels, IDataArray& polyIds, const std::atomic_bool& shouldCancel,
                      const IFilter::MessageHandler& messageHandler)
  {
    const AbstractDataStore<T>& faceLabelsSM = dynamic_cast<const DataArray<T>&>(iFaceLabels).getDataStoreRef();
    const usize numFaces = RequireTupleCount(faceLabelsSM.getNumberOfTuples());

    messageHandler.sendInfoMessage("Counting number of Features...");

    // The largest positive face label determines the feature-list count.
    T g1 = 0;
    T g2 = 0;
    T maxFeatureId = 0;
    for(usize i = 0; i < numFaces; i++)
    {
      if(i % 4096 == 0 && shouldCancel)
      {
        return {};
      }
      g1 = faceLabelsSM[2 * i];
      g2 = faceLabelsSM[2 * i + 1];
      if(g1 > maxFeatureId)
      {
        maxFeatureId = g1;
      }
      if(g2 > maxFeatureId)
      {
        maxFeatureId = g2;
      }
    }

    if(shouldCancel)
    {
      return {};
    }

    // Include feature zero for background-compatible indexing.
    const usize numFeatures = static_cast<usize>(maxFeatureId) + 1;
    std::vector<std::vector<FaceIndexT>> faceLists(numFeatures);
    std::vector<BoundingBox3DfType> faceBBs;
    faceBBs.reserve(numFaces);
    messageHandler.sendInfoMessage("Collecting triangle faces per feature ...");
    {
      // Keep this GeometryStoreCache in the serial face traversal. It performs
      // per-element generic-store reads and does not make concurrent access safe.
      const geometry_math::detail::GeometryStoreCache cache(triangleGeom.getVertices()->getDataStoreRef(), triangleGeom.getFaces()->getDataStoreRef(), triangleGeom.getNumberOfVerticesPerFace());

      // Reuse the vertex-index buffer for each triangle.
      std::vector<usize> verts(cache.num_verts_per_face);

      // Fill feature face lists and calculate one bounding box per triangle.
      for(usize i = 0; i < numFaces; i++)
      {
        if(i % 4096 == 0 && shouldCancel)
        {
          return {};
        }
        g1 = faceLabelsSM[2 * i];
        g2 = faceLabelsSM[2 * i + 1];
        if(g1 > 0)
        {
          faceLists[g1].push_back(static_cast<FaceIndexT>(i));
        }
        if(g2 > 0)
        {
          faceLists[g2].push_back(static_cast<FaceIndexT>(i));
        }
        faceBBs.emplace_back(geometry_math::FindBoundingBoxOfFace(cache, triangleGeom, i, verts));
      }
    }

    if(shouldCancel)
    {
      return {};
    }

    // Feature bounding volumes depend only on the mesh and serve all sample points.
    std::vector<FeatureBoundingVolume> featureBounds;
    featureBounds.reserve(numFeatures);
    for(usize featureId = 0; featureId < numFeatures; featureId++)
    {
      if(shouldCancel)
      {
        return {};
      }
      BoundingBox3DfType boundingBox(geometry_math::FindBoundingBoxOfFaces(triangleGeom, faceLists[featureId]));
      // The ray starts at the sample point, not the box center. Use the full diagonal with a margin.
      float32 radius = geometry_math::FindDistanceBetweenPoints(boundingBox.getMinPoint(), boundingBox.getMaxPoint()) * 1.01F;
      featureBounds.emplace_back(FeatureBoundingVolume{.box = boundingBox, .radius = radius});
    }

    if(shouldCancel)
    {
      return {};
    }

    // Dispatch output type after mesh-scale lookup data is complete.
    return ExecuteDataFunctionIntType(SampleSlicesFunctor{.face_label_type = iFaceLabels.getDataType()}, polyIds.getDataType(), algorithm, triangleGeom, faceLists, faceBBs, featureBounds, polyIds,
                                      shouldCancel, messageHandler);
  }
};
} // namespace

SampleSurfaceMesh::SampleSurfaceMesh(DataStructure& dataStructure, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& mesgHandler)
: m_DataStructure(dataStructure)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
, m_Throttle(m_MessageHandler)
{
}

SampleSurfaceMesh::~SampleSurfaceMesh() noexcept = default;

Result<> SampleSurfaceMesh::execute(SampleSurfaceMeshInputValues& inputValues)
{
  auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(inputValues.triangle_geometry_path);
  const auto& iFaceLabels = m_DataStructure.getDataRefAs<IDataArray>(inputValues.surface_mesh_face_labels_array_path);

  // Resolve the existing output that receives one feature ID per sample point.
  auto& polyIds = m_DataStructure.getDataRefAs<IDataArray>(inputValues.feature_ids_array_path);

  // A triangle can belong to two lists. Keep both entries compact whenever the largest index fits.
  const usize numFaces = RequireTupleCount(iFaceLabels.getNumberOfTuples());
  if(numFaces == 0 || std::in_range<uint32>(numFaces - 1))
  {
    return ExecuteDataFunctionIntType(SampleSurfaceMeshFunctor<uint32>{}, iFaceLabels.getDataType(), this, triangleGeom, iFaceLabels, polyIds, m_ShouldCancel, m_MessageHandler);
  }
  return ExecuteDataFunctionIntType(SampleSurfaceMeshFunctor<usize>{}, iFaceLabels.getDataType(), this, triangleGeom, iFaceLabels, polyIds, m_ShouldCancel, m_MessageHandler);
}

const IFilter::MessageHandler& SampleSurfaceMesh::getMessageHandler() const
{
  return m_MessageHandler;
}

void SampleSurfaceMesh::resetProgress(usize maxProgress, std::string label)
{
  std::lock_guard<std::mutex> guard(m_ProgressMessageMutex);
  m_Throttle.reset(maxProgress, std::move(label));
}

void SampleSurfaceMesh::sendThreadSafeProgressMessage(usize counter)
{
  std::lock_guard<std::mutex> guard(m_ProgressMessageMutex);
  m_Throttle.incrementPercent(counter);
}
