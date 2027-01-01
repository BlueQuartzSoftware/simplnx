#include "ComputeShapesTriangleGeom.hpp"

#include "OrientationAnalysis/utilities/OrientationUtilities.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"
#include "simplnx/Utilities/IntersectionUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"

#include <algorithm>
#include <array>
#include <numbers>

using namespace nx::core;

namespace
{
using TriStoreType = AbstractDataStore<INodeGeometry2D::SharedFaceListType::value_type>;
using VertsStoreType = AbstractDataStore<INodeGeometry0D::SharedVertexListType::value_type>;

// usize FindEulerCharacteristic(usize numVertices, usize numFaces, usize numRegions)
// {
//   return numVertices + numFaces - (2 * numRegions);
// }

// template <typename T>
// bool ValidateMesh(const AbstractDataStore<T>& faceStore, usize numVertices, usize numRegions)
// {
//   // Expensive call
//   const usize numEdges = GeometryHelpers::Connectivity::FindNumEdges(faceStore, numVertices);
//
//   return numEdges == FindEulerCharacteristic(numVertices, faceStore.getNumberOfTuples(), numRegions);
// }

/**
 * @brief Buckets triangle faces by referenced feature IDs.
 * @param faceLabels Provides two feature IDs for each face.
 * @param numFeatures Specifies feature buckets, including zero.
 * @return One ascending face-index list for each feature.
 *
 * One face scan avoids a full mesh scan for every feature. A face enters at
 * most two buckets.
 */
std::vector<std::vector<usize>> BuildFacesByFeature(const AbstractDataStore<int32>& faceLabels, usize numFeatures)
{
  const usize numFaces = RequireTupleCount(faceLabels.getNumberOfTuples());
  std::vector<std::vector<usize>> facesByFeature(numFeatures);
  for(usize i = 0; i < numFaces; i++)
  {
    const int32 labelA = faceLabels[2 * i];
    const int32 labelB = faceLabels[(2 * i) + 1];
    if(labelA > 0 && static_cast<usize>(labelA) < numFeatures)
    {
      facesByFeature[labelA].push_back(i);
    }
    // Skip labelB when it duplicates labelA so a face is never recorded twice in the same feature's bucket
    if(labelB > 0 && labelB != labelA && static_cast<usize>(labelB) < numFeatures)
    {
      facesByFeature[labelB].push_back(i);
    }
  }
  return facesByFeature;
}

} // namespace

namespace nx::core::compute_shapes_triangle_geom_detail
{
AxialLengths FindIntersections(const Eigen::Matrix<float64, 3, 3, Eigen::RowMajor>& orientationMatrix, const std::vector<usize>& featureFaces,
                               const AbstractDataStore<IGeometry::MeshIndexType>& triStore, const AbstractDataStore<IGeometry::SharedVertexListType::value_type>& vertexStore,
                               const AbstractDataStore<float32>& centroidsStore, IGeometry::MeshIndexType featureId, const std::atomic_bool& shouldCancel)
{
  using T = float64;

  std::array<float64, 3> positive{};
  std::array<float64, 3> negative{};

  using PointTType = Eigen::Vector3<T>;

  // Each row is one unit principal axis; reversing it swaps the two distances.
  const std::array<PointTType, 3> directions = {orientationMatrix.row(0), orientationMatrix.row(1), orientationMatrix.row(2)};

  intersection_utilities::MTPointsCache<T> cache;

  // Feature Centroid
  cache.origin = PointTType{centroidsStore[3 * featureId], centroidsStore[(3 * featureId) + 1], centroidsStore[(3 * featureId) + 2]};

  for(const usize i : featureFaces)
  {
    if(shouldCancel)
    {
      break;
    }

    // Here we are manually extracting the vertex points from the SharedVertexList
    const usize threeCompIndex = 3 * i;

    // Extract tuple index of the first vertex and compute the index to the first x-value in the SharedVertexList
    const usize vertAIndex = triStore[threeCompIndex] * 3;
    cache.point_a = PointTType{vertexStore[vertAIndex], vertexStore[vertAIndex + 1], vertexStore[vertAIndex + 2]};

    const usize vertBIndex = triStore[threeCompIndex + 1] * 3;
    cache.point_b = PointTType{vertexStore[vertBIndex], vertexStore[vertBIndex + 1], vertexStore[vertBIndex + 2]};

    const usize vertCIndex = triStore[threeCompIndex + 2] * 3;
    cache.point_c = PointTType{vertexStore[vertCIndex], vertexStore[vertCIndex + 1], vertexStore[vertCIndex + 2]};

    cache.edge1 = cache.point_b - cache.point_a;
    cache.edge2 = cache.point_c - cache.point_a;

    cache.s_dist = cache.origin - cache.point_a;
    cache.s_cross_e1 = cache.s_dist.cross(cache.edge1);

    for(usize axis = 0; axis < directions.size(); axis++)
    {
      const auto positiveHit = intersection_utilities::MTIntersection(directions[axis], cache);
      if(positiveHit.has_value())
      {
        positive[axis] = std::max(positive[axis], (positiveHit.value() - cache.origin).norm());
      }
      const PointTType oppositeDirection = -directions[axis];
      const auto negativeHit = intersection_utilities::MTIntersection(oppositeDirection, cache);
      if(negativeHit.has_value())
      {
        negative[axis] = std::max(negative[axis], (negativeHit.value() - cache.origin).norm());
      }
    }
  }

  // Retain gaps between hits, including when the centroid lies outside the mesh.
  return {(positive[0] + negative[0]) / 2.0, (positive[1] + negative[1]) / 2.0, (positive[2] + negative[2]) / 2.0};
}

} // namespace nx::core::compute_shapes_triangle_geom_detail

namespace
{
/**
 * @brief Extracts three coordinates for one triangle face.
 * @param triangleId Identifies the triangle face.
 * @param verts Provides shared vertex coordinates.
 * @param triangleList Provides triangle vertex indices.
 * @return The three face coordinates.
 */
inline std::array<nx::core::FloatVec3Type, 3> GetFaceCoordinates(usize triangleId, const VertsStoreType& verts, const TriStoreType& triangleList)
{
  const usize v0Idx = triangleList[triangleId * 3];
  const usize v1Idx = triangleList[(triangleId * 3) + 1];
  const usize v2Idx = triangleList[(triangleId * 3) + 2];
  return {FloatVec3Type{verts[v0Idx * 3], verts[(v0Idx * 3) + 1], verts[(v0Idx * 3) + 2]}, FloatVec3Type{verts[v1Idx * 3], verts[(v1Idx * 3) + 1], verts[(v1Idx * 3) + 2]},
          FloatVec3Type{verts[v2Idx * 3], verts[(v2Idx * 3) + 1], verts[(v2Idx * 3) + 2]}};
}

/**
 * @brief Sorts three values by index.
 * @tparam T Specifies the comparable value type.
 * @param aVal Identifies the first value.
 * @param bVal Identifies the second value.
 * @param cVal Identifies the third value.
 * @param lowToHigh Selects ascending order.
 * @return Indices in the selected order.
 */
template <typename T>
std::array<size_t, 3> TripletSort(T aVal, T bVal, T cVal, bool lowToHigh)
{
  constexpr size_t k_AIdx = 0;
  constexpr size_t k_BIdx = 1;
  constexpr size_t k_CIdx = 2;
  std::array<size_t, 3> idx = {0, 1, 2};
  if(aVal > bVal && aVal > cVal)
  {
    // sorted[2] = aVal;
    if(bVal > cVal)
    {
      // sorted[1] = bVal;
      // sorted[0] = cVal;
      idx = {k_CIdx, k_BIdx, k_AIdx};
    }
    else
    {
      // sorted[1] = cVal;
      // sorted[0] = bVal;
      idx = {k_BIdx, k_CIdx, k_AIdx};
    }
  }
  else if(bVal > aVal && bVal > cVal)
  {
    // sorted[2] = bVal;
    if(aVal > cVal)
    {
      // sorted[1] = aVal;
      // sorted[0] = cVal;
      idx = {k_CIdx, k_AIdx, k_BIdx};
    }
    else
    {
      // sorted[1] = cVal;
      // sorted[0] = aVal;
      idx = {k_AIdx, k_CIdx, k_BIdx};
    }
  }
  else if(aVal > bVal)
  {
    // sorted[1] = aVal;
    // sorted[0] = bVal;
    // sorted[2] = cVal;
    idx = {k_BIdx, k_AIdx, k_CIdx};
  }
  else if(aVal >= cVal && bVal >= cVal)
  {
    // sorted[0] = cVal;
    // sorted[1] = aVal;
    // sorted[2] = bVal;
    idx = {k_CIdx, k_AIdx, k_BIdx};
  }
  else
  {
    // sorted[0] = aVal;
    // sorted[1] = bVal;
    // sorted[2] = cVal;
    idx = {k_AIdx, k_BIdx, k_CIdx};
  }

  if(!lowToHigh)
  {
    std::swap(idx[0], idx[2]);
  }
  return idx;
}

using Matrix3x3Type = Eigen::Matrix<float64, 3, 3, Eigen::RowMajor>;

class ComputeShapesTriangleGeomImpl
{
private:
  ComputeShapesTriangleGeom* m_FilterPtr = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const AbstractDataStore<float32>& m_Centroids;
  const AbstractDataStore<int32>& m_FaceLabels;
  const TriangleGeom& m_TriangleGeom;
  const std::vector<std::vector<usize>>& m_FacesByFeature;

public:
  ComputeShapesTriangleGeomImpl(ComputeShapesTriangleGeom* filter, const std::atomic_bool& shouldCancel, const AbstractDataStore<float32>& centroids, const AbstractDataStore<int32>& faceLabels,
                                const TriangleGeom& triangleGeom, const std::vector<std::vector<usize>>& facesByFeature)
  : m_FilterPtr(filter)
  , m_ShouldCancel(shouldCancel)
  , m_Centroids(centroids)
  , m_FaceLabels(faceLabels)
  , m_TriangleGeom(triangleGeom)
  , m_FacesByFeature(facesByFeature)
  {
  }

  void convert(size_t featureIdStart, size_t featureIdEnd) const
  {

    std::vector<ShapeResultValues> results;

    const TriStoreType& triangleList = m_TriangleGeom.getFacesRef().getDataStoreRef();
    const VertsStoreType& verts = m_TriangleGeom.getVerticesRef().getDataStoreRef();

    Matrix3x3Type cinertia;
    nx::core::FloatVec3Type centroid = {0.0F, 0.0F, 0.0F};

    // Theoretical perfect Sphere value of Omega-3. Each calculated Omega-3
    // will be normalized using this value;
    constexpr float64 k_Sphere = (2000.0 * std::numbers::pi * std::numbers::pi) / 9.0;

    // define the canonical cMatrix matrix
    constexpr float64 k_AVal = 1.0 / 60.0;
    constexpr float64 k_BVal = k_AVal / 2.0;
    /* clang-format off */
    Matrix3x3Type cMatrix;
    cMatrix << k_AVal, k_BVal, k_BVal, k_BVal, k_AVal, k_BVal, k_BVal, k_BVal, k_AVal;

    // and the identity matrix
    Matrix3x3Type identityMat;
    identityMat << 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0;

    // The cMatrix-Prime matrix
    Matrix3x3Type cPrime;
    cPrime << -0.50000000, 0.50000000, 0.50000000,
          0.50000000, -0.50000000, 0.50000000,
          0.50000000, 0.50000000, -0.50000000;
    /* clang-format on */

    // Loop over each "Feature" which is the number of tuples in the "Centroids" array
    // We could parallelize over the features?
    for(usize featureId = featureIdStart; featureId < featureIdEnd; featureId++)
    {
      ShapeResultValues currentResult{};
      currentResult.feature_id = static_cast<int32>(featureId);
      // ===== The following section calculates the moment of inertia tensor (Cinertia) and omega3s =======
      if(m_ShouldCancel)
      {
        return;
      }
      float64 vol = 0.0;
      // define the accumulator arrays
      Matrix3x3Type cacc;
      cacc << 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0;

      // Get the centroid for the feature
      centroid[0] = m_Centroids[(3 * featureId) + 0];
      centroid[1] = m_Centroids[(3 * featureId) + 1];
      centroid[2] = m_Centroids[(3 * featureId) + 2];

      // for each triangle we need the transformation matrix A defined by the three points as columns
      // Loop over only the faces that reference this feature (pre-bucketed once in
      // ComputeShapesTriangleGeom::operator() by BuildFacesByFeature()) instead of rescanning the whole mesh
      const std::vector<usize>& featureFaces = m_FacesByFeature[featureId];
      for(const usize i : featureFaces)
      {
        const usize compIndex = (m_FaceLabels[2 * i] == featureId ? 0 : 1);
        std::array<nx::core::FloatVec3Type, 3> vertCoords = GetFaceCoordinates(i, verts, triangleList);

        const nx::core::FloatVec3Type& aVert = vertCoords[0] - centroid;
        const nx::core::FloatVec3Type& bVert = (compIndex == 0 ? vertCoords[1] : vertCoords[2]) - centroid;
        const nx::core::FloatVec3Type& cVert = (compIndex == 0 ? vertCoords[2] : vertCoords[1]) - centroid;

        Matrix3x3Type aMat;
        aMat << aVert[0], bVert[0], cVert[0], aVert[1], bVert[1], cVert[1], aVert[2], bVert[2], cVert[2];

        const float64 detA = aMat.determinant();

        cacc = (cacc + detA * (aMat * (cMatrix * (aMat.transpose())))).eval();
        vol += (detA / 6.0f); // accumulate the volumes
      }

      cacc = (cacc / vol).eval();
      cinertia = identityMat * cacc.trace() - cacc;
      // extract the moments from the inertia tensor
      const Eigen::Vector3d eVec(cinertia(0, 0), cinertia(1, 1), cinertia(2, 2));
      auto sols = cPrime * eVec;
      currentResult.omega3 = static_cast<float32>(((vol * vol) / sols.prod()) / k_Sphere);

      // Inertia-tensor eigenvectors define the principal axes.
      const Eigen::EigenSolver<Matrix3x3Type> eigenSolver(cinertia);

      // Sort by inertia eigenvalue; row 0 uses the smallest eigenvalue.
      Eigen::EigenSolver<Matrix3x3Type>::EigenvalueType eigenvalues = eigenSolver.eigenvalues();

      // Eigenvectors are columns until the ordered principal frame is assembled below.
      Eigen::EigenSolver<Matrix3x3Type>::EigenvectorsType eigenvectors = eigenSolver.eigenvectors();

      /**
       * Following section for debugging
       */
      //    std::cout << "Eigenvalues:\n" << eigenvalues << std::endl;
      //    std::cout << "\n Eigenvectors:\n" << eigenvectors << std::endl;
      //
      //    constexpr char k_BaselineAxisLabel = 'x'; // x
      //    char axisLabel = 'x';
      //    float64 primaryAxis = eigenvalues[0].real();
      //    for(usize i = 1; i < eigenvalues.size(); i++)
      //    {
      //      if(primaryAxis < eigenvalues[i].real())
      //      {
      //        axisLabel = k_BaselineAxisLabel + static_cast<char>(i);
      //        primaryAxis = eigenvalues[i].real();
      //      }
      //    }
      //    std::cout << "\nPrimary Axis: " << axisLabel << " | Associated Eigenvalue: " << primaryAxis << std::endl;

      // Presort eigen ordering for the following sections
      // Returns the argument order sorted high to low
      std::array<size_t, 3> idxs = ::TripletSort(eigenvalues[0].real(), eigenvalues[1].real(), eigenvalues[2].real(), false);

      // ============ The following section calculates the axis eulers ===========
      if(m_ShouldCancel)
      {
        return;
      }

      // EigenVector associated with the largest EigenValue goes in the 3rd column
      auto col3 = eigenvectors.col(static_cast<Eigen::Index>(idxs[0]));

      // Then the next largest into the 2nd column
      auto col2 = eigenvectors.col(static_cast<Eigen::Index>(idxs[1]));

      // The smallest into the 1rst column
      auto col1 = eigenvectors.col(static_cast<Eigen::Index>(idxs[2]));

      // Principal vectors define the feature reference frame.
      Matrix3x3Type orientationMatrix = {};
      orientationMatrix.row(0) = col1.real();
      orientationMatrix.row(1) = col2.real();
      orientationMatrix.row(2) = col3.real();

      const auto euler = orientation_utilities::PrincipalAxisFrameToEuler(orientationMatrix);

      currentResult.axis_euler_angles[0] = static_cast<float32>(euler[0]);
      currentResult.axis_euler_angles[1] = static_cast<float32>(euler[1]);
      currentResult.axis_euler_angles[2] = static_cast<float32>(euler[2]);

      // ====================  The following section finds axes ==================
      if(m_ShouldCancel)
      {
        return;
      }

      const auto lengths = compute_shapes_triangle_geom_detail::FindIntersections(orientationMatrix, featureFaces, triangleList, verts, m_Centroids, featureId, m_ShouldCancel);

      // Check for zeroes (zeroes = probably invalid)
      if(lengths.x_length == 0.0 || lengths.y_length == 0.0 || lengths.z_length == 0.0)
      {
        currentResult.axis_lengths[0] = -1.0f;
        currentResult.axis_lengths[1] = -1.0f;
        currentResult.axis_lengths[2] = -1.0f;
        currentResult.aspect_ratios[0] = -1.0f;
        currentResult.aspect_ratios[1] = -1.0f;
      }
      else
      {
        currentResult.axis_lengths[0] = static_cast<float32>(lengths.x_length);
        currentResult.axis_lengths[1] = static_cast<float32>(lengths.y_length);
        currentResult.axis_lengths[2] = static_cast<float32>(lengths.z_length);
        currentResult.aspect_ratios[0] = static_cast<float32>(lengths.y_length / lengths.x_length);
        currentResult.aspect_ratios[1] = static_cast<float32>(lengths.z_length / lengths.x_length);
      }
      results.push_back(currentResult);
    } // end

    m_FilterPtr->updateResults(results);
  }

  void operator()(const Range& range) const
  {
    convert(range.min(), range.max());
  }
};

} // namespace

// -----------------------------------------------------------------------------
ComputeShapesTriangleGeom::ComputeShapesTriangleGeom(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                     ComputeShapesTriangleGeomInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
, m_Throttle(mesgHandler)
{
}

// -----------------------------------------------------------------------------
ComputeShapesTriangleGeom::~ComputeShapesTriangleGeom() noexcept = default;

void ComputeShapesTriangleGeom::updateResults(const std::vector<ShapeResultValues>& results)
{
  std::lock_guard<std::mutex> guard(m_ProgressMessageMutex);
  auto& omega3sRef = *m_Omega3s;                 // m_DataStructure.getDataRefAs<Float32Array>(m_InputValues->Omega3sArrayPath);
  auto& axisEulerAnglesRef = *m_AxisEulerAngles; // m_DataStructure.getDataRefAs<Float32Array>(m_InputValues->AxisEulerAnglesArrayPath);
  auto& axisLengthsRef = *m_AxisLengths;         // m_DataStructure.getDataRefAs<Float32Array>(m_InputValues->AxisLengthsArrayPath);
  auto& aspectRatiosRef = *m_AspectRatios;       // m_DataStructure.getDataRefAs<Float32Array>(m_InputValues->AspectRatiosArrayPath);

  for(const auto& result : results)
  {
    omega3sRef.setValue(result.feature_id, result.omega3);

    axisEulerAnglesRef.setValue(3ULL * result.feature_id, static_cast<float32>(result.axis_euler_angles[0]));
    axisEulerAnglesRef.setValue((3 * result.feature_id) + 1, static_cast<float32>(result.axis_euler_angles[1]));
    axisEulerAnglesRef.setValue((3 * result.feature_id) + 2, static_cast<float32>(result.axis_euler_angles[2]));

    axisLengthsRef.setValue(3ULL * result.feature_id, result.axis_lengths[0]);
    axisLengthsRef.setValue((3 * result.feature_id) + 1, result.axis_lengths[1]);
    axisLengthsRef.setValue((3 * result.feature_id) + 2, result.axis_lengths[2]);

    aspectRatiosRef.setValue(2ULL * result.feature_id, result.aspect_ratios[0]);
    aspectRatiosRef.setValue((2 * result.feature_id) + 1, result.aspect_ratios[1]);
  }
  m_Throttle.incrementCount(results.size());
}

// -----------------------------------------------------------------------------
Result<> ComputeShapesTriangleGeom::operator()()
{
  const auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry_path);
  const auto& faceLabels = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->face_labels_array_path).getDataStoreRef();
  if(faceLabels.getSize() == 0)
  {
    constexpr int32 k_EmptyFaceLabels = -12905;
    return MakeErrorResult(k_EmptyFaceLabels, fmt::format("Face Labels array '{}' in Triangle Geometry '{}' has 0 tuples. Check the filter that creates this array.",
                                                          m_InputValues->face_labels_array_path.toString(), m_InputValues->triangle_geometry_path.toString()));
  }
  const auto& centroids = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->centroids_array_path).getDataStoreRef();

  // Nonnegative Face Labels index the Feature-level outputs, which have one tuple per Feature Attribute Matrix tuple.
  Result<> validateResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(
      m_DataStructure, m_InputValues->feature_attribute_matrix_path, m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->face_labels_array_path), true, m_MessageHandler, &m_ShouldCancel);
  if(validateResult.invalid())
  {
    return validateResult;
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  // Face labels must use contiguous positive feature IDs.
  {
    std::vector<int32> eulerCharacteristics =
        nx::core::geometry_helpers::connectivity::FindEulerCharacteristicValues(triangleGeom, m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->face_labels_array_path));

    auto& eulerCharStoreRef = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->euler_characteristic_path).getDataStoreRef();
    // NOLINTNEXTLINE(modernize-use-ranges) simplnx array and store iterators return a proxy that the std::ranges algorithms cannot write through.
    std::copy(eulerCharacteristics.begin(), eulerCharacteristics.end(), eulerCharStoreRef.begin());
  }

  // Calculated Arrays
  m_Omega3s = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->omega3s_array_path);
  m_AxisEulerAngles = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->axis_euler_angles_array_path);
  m_AxisLengths = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->axis_lengths_array_path);
  m_AspectRatios = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->aspect_ratios_array_path);

  m_NumFeatures = RequireTupleCount(centroids.getNumberOfTuples());
  m_MessageHandler.sendInfoMessage("Computing Feature Shapes");
  m_Throttle.reset(m_NumFeatures > 0 ? m_NumFeatures - 1 : 0, "Computing Feature Shapes");

  // One face pass prevents repeated full-mesh scans in the feature loop.
  const std::vector<std::vector<usize>> facesByFeature = ::BuildFacesByFeature(faceLabels, m_NumFeatures);

  ParallelDataAlgorithm dataAlg;
  dataAlg.setRange(1, m_NumFeatures);
  dataAlg.setParallelizationEnabled(true);
  dataAlg.execute(ComputeShapesTriangleGeomImpl(this, m_ShouldCancel, centroids, faceLabels, triangleGeom, facesByFeature));

  return {};
}
