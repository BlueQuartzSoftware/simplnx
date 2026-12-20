/* ============================================================================
 * Copyright (c) 2009-2023 BlueQuartz Software, LLC
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * Redistributions of source code must retain the above copyright notice, this
 * list of conditions and the following disclaimer.
 *
 * Redistributions in binary form must reproduce the above copyright notice, this
 * list of conditions and the following disclaimer in the documentation and/or
 * other materials provided with the distribution.
 *
 * Neither the name of BlueQuartz Software, the US Air Force, nor the names of its
 * contributors may be used to endorse or promote products derived from this software
 * without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * The code contained herein was partially funded by the following contracts:
 *    United States Air Force Prime Contract FA8650-07-D-5800
 *    United States Air Force Prime Contract FA8650-10-D-5210
 *    United States Prime Contract Navy N00173-07-C-2068
 *
 * ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~ */

#include "CalculateTriangleGroupCurvatures.hpp"

#include "SimplnxCore/Filters/Algorithms/FindNRingNeighbors.hpp"

#include "simplnx/Common/Array.hpp"

#include <Eigen/Dense>

#include <cmath>
#include <limits>
#include <numeric>

namespace nx::core
{
namespace
{
/**
 * @brief extractPatchData Extracts out the needed data values from the global arrays
 * @param triId The seed triangle Id
 * @param triPatch The group of triangles being used
 * @param data The data to extract from
 * @return Shared pointer to the extracted data
 */
std::shared_ptr<Float64DataStoreType> ExtractPatchData(int64_t triId, FindNRingNeighbors::UniqueFaceIdsTType& triPatch, Float64AbstractDataStoreType& data)
{
  ShapeType cDims = {3ULL};

  for(auto iter = triPatch.begin(); iter != triPatch.end();)
  {
    int64_t t = static_cast<int64_t>(*iter);

    if(std::isnan(data[t * 3]) || std::isnan(data[t * 3 + 1]) || std::isnan(data[t * 3 + 2]))
    {
      iter = triPatch.erase(iter);
    }
    else
    {
      ++iter;
    }
  }

  // Keep the requested seed and require a neighbor to construct the local frame.
  if(triPatch.size() < 2 || !triPatch.contains(triId))
  {
    return nullptr;
  }

  ShapeType tupleShape = {triPatch.size()};
  std::optional<float64> initValue = {};
  std::shared_ptr<Float64DataStoreType> extractedData = std::make_shared<Float64DataStoreType>(tupleShape, cDims, initValue);
  // This little chunk makes sure the current seed triangles centroid and normal data appear
  // first in the returned arrays which makes the next steps a tad easier.
  int32_t i = 0;
  extractedData->setComponent(i, 0, data[triId * 3]);
  extractedData->setComponent(i, 1, data[triId * 3 + 1]);
  extractedData->setComponent(i, 2, data[triId * 3 + 2]);
  ++i;
  triPatch.erase(triId);

  for(const auto faceId : triPatch)
  {
    const int64_t t = static_cast<int64_t>(faceId);
    extractedData->setComponent(i, 0, data[t * 3]);
    extractedData->setComponent(i, 1, data[t * 3 + 1]);
    extractedData->setComponent(i, 2, data[t * 3 + 2]);
    ++i;
  }
  triPatch.insert(triId);

  return extractedData;
}
} // namespace

// -----------------------------------------------------------------------------
CalculateTriangleGroupCurvatures::CalculateTriangleGroupCurvatures(FeatureFaceCurvature* filter, int64_t nring, std::vector<int64_t> triangleIds, bool useNormalsForCurveFitting,
                                                                   Float64ArrayType* principleCurvature1, Float64ArrayType* principleCurvature2, Float64ArrayType* principleDirection1,
                                                                   Float64ArrayType* principleDirection2, Float64ArrayType* gaussianCurvature, Float64ArrayType* meanCurvature,
                                                                   Float64ArrayType* weingartenMatrix, TriangleGeom* trianglesGeom, Int32ArrayType* surfaceMeshFaceLabels,
                                                                   Float64ArrayType* surfaceMeshFaceNormals, Float64ArrayType* surfaceMeshTriangleCentroids,
                                                                   const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
: m_Filter(filter)
, m_NRing(nring)
, m_TriangleIds(std::move(triangleIds))
, m_UseNormalsForCurveFitting(useNormalsForCurveFitting)
, m_PrincipleCurvature1(principleCurvature1)
, m_PrincipleCurvature2(principleCurvature2)
, m_PrincipleDirection1(principleDirection1)
, m_PrincipleDirection2(principleDirection2)
, m_GaussianCurvature(gaussianCurvature)
, m_MeanCurvature(meanCurvature)
, m_WeingartenMatrix(weingartenMatrix)
, m_TrianglesPtr(trianglesGeom)
, m_SurfaceMeshFaceLabels(surfaceMeshFaceLabels)
, m_SurfaceMeshFaceNormals(surfaceMeshFaceNormals)
, m_SurfaceMeshTriangleCentroids(surfaceMeshTriangleCentroids)
, m_MessageHandler(messageHandler)
, m_ShouldCancel(shouldCancel)
{
}

// -----------------------------------------------------------------------------
CalculateTriangleGroupCurvatures::~CalculateTriangleGroupCurvatures() = default;

// -----------------------------------------------------------------------------
void CalculateTriangleGroupCurvatures::markOutputsInvalid(int64 triId) const
{
  for(Float64ArrayType* outputPtr : {m_PrincipleCurvature1, m_PrincipleCurvature2, m_PrincipleDirection1, m_PrincipleDirection2, m_GaussianCurvature, m_MeanCurvature, m_WeingartenMatrix})
  {
    if(outputPtr == nullptr)
    {
      continue;
    }
    for(usize component = 0; component < outputPtr->getNumberOfComponents(); ++component)
    {
      outputPtr->setComponent(triId, component, std::numeric_limits<float64>::quiet_NaN());
    }
  }
}

// -----------------------------------------------------------------------------
void CalculateTriangleGroupCurvatures::operator()() const
{
  if(m_TriangleIds.empty())
  {
    return;
  }

  // Instantiate a FindNRingNeighbors class to use during the loop
  auto& faceLabels = m_SurfaceMeshFaceLabels->getDataStoreRef();
  usize triangleIdOffset = m_TriangleIds[0] * 2;

  int32_t feature0 = 0;
  int32_t feature1 = 0;
  if(faceLabels[triangleIdOffset] < faceLabels[triangleIdOffset + 1])
  {
    feature0 = faceLabels[triangleIdOffset];
    feature1 = faceLabels[triangleIdOffset + 1];
  }
  else
  {
    feature0 = faceLabels[triangleIdOffset + 1];
    feature1 = faceLabels[triangleIdOffset];
  }

  bool computeGaussian = (m_GaussianCurvature != nullptr);
  bool computeMean = (m_MeanCurvature != nullptr);
  bool computeDirection = (m_PrincipleDirection1 != nullptr);
  bool computeWeingartenMatrix = (m_WeingartenMatrix != nullptr);

  std::vector<int64_t>::size_type tCount = m_TriangleIds.size();
  usize invalidFrameCount = 0;
  // For each triangle in the group
  for(std::vector<int64_t>::size_type i = 0; i < tCount; ++i)
  {
    if(m_ShouldCancel)
    {
      return;
    }

    int64_t triId = m_TriangleIds[i];
    FindNRingNeighborsInputValues inputs;
    inputs.triangle_geom_ptr = m_TrianglesPtr;
    inputs.triangle_id = triId;
    inputs.region_id0 = feature0;
    inputs.region_id1 = feature1;
    inputs.ring = m_NRing;
    inputs.face_labels_array = m_SurfaceMeshFaceLabels;

    FindNRingNeighbors nRingNeighborAlg(&inputs);
    auto result = nRingNeighborAlg(m_MessageHandler, m_ShouldCancel);

    // generate(m_TrianglesPtr, m_SurfaceMeshFaceLabels);
    if(result.invalid())
    {
      throw std::runtime_error("NRingNeighbor returned an error.");
    }

    FindNRingNeighbors::UniqueFaceIdsTType triPatch = nRingNeighborAlg.getNRingTriangles();
    if(triPatch.size() <= 1)
    {
      markOutputsInvalid(triId);
      continue;
    }

    size_t beforeSize = triPatch.size();
    std::shared_ptr<Float64DataStoreType> patchNormals = ExtractPatchData(triId, triPatch, m_SurfaceMeshFaceNormals->getDataStoreRef());
    // A removed seed or fewer than two valid triangles cannot define a curvature.
    if(nullptr == patchNormals)
    {
      markOutputsInvalid(triId);
      continue;
    }

    // If something got removed, redo this part again.
    if(triPatch.size() != beforeSize)
    {
      patchNormals = ExtractPatchData(triId, triPatch, m_SurfaceMeshFaceNormals->getDataStoreRef());
    }

    beforeSize = triPatch.size();
    std::shared_ptr<Float64DataStoreType> patchCentroids = ExtractPatchData(triId, triPatch, m_SurfaceMeshTriangleCentroids->getDataStoreRef());
    // A removed seed or fewer than two valid triangles cannot define a curvature.
    if(nullptr == patchCentroids)
    {
      markOutputsInvalid(triId);
      continue;
    }

    // If something got removed, redo this part again.
    if(triPatch.size() != beforeSize)
    {
      patchNormals = ExtractPatchData(triId, triPatch, m_SurfaceMeshFaceNormals->getDataStoreRef());
      patchCentroids = ExtractPatchData(triId, triPatch, m_SurfaceMeshTriangleCentroids->getDataStoreRef());
    }

    Float64Vec3Type normal = {patchNormals->getComponentValue(0, 0), patchNormals->getComponentValue(0, 1), patchNormals->getComponentValue(0, 2)};
    const float64 normalLength = normal.magnitude();
    if(normalLength == 0.0 || !std::isfinite(normalLength))
    {
      ++invalidFrameCount;
      markOutputsInvalid(triId);
      continue;
    }
    normal /= normalLength;

    const auto centroid = [&patchCentroids](usize index) -> Float64Vec3Type {
      return {patchCentroids->getComponentValue(index, 0), patchCentroids->getComponentValue(index, 1), patchCentroids->getComponentValue(index, 2)};
    };
    const auto seed = centroid(0);

    // Keep the first usable neighbor so existing fits retain their local axes. With a unit normal,
    // the squared cross product divided by the squared offset is sin^2(angle), independent of mesh units.
    Float64Vec3Type tangentV = {0.0, 0.0, 0.0};
    const usize patchCentroidsTuples = RequireTupleCount(patchCentroids->getNumberOfTuples());
    for(usize m = 1; m < patchCentroidsTuples; ++m)
    {
      const auto offset = centroid(m) - seed;
      const auto cross = normal.cross(offset);
      const float64 lengthSquared = cross.sumOfSquares();
      if(std::isfinite(lengthSquared) && lengthSquared > std::numeric_limits<float64>::epsilon() * offset.sumOfSquares())
      {
        tangentV = cross / std::sqrt(lengthSquared);
        break;
      }
    }
    if(tangentV.sumOfSquares() == 0.0)
    {
      ++invalidFrameCount;
      markOutputsInvalid(triId);
      continue;
    }
    const auto tangentU = tangentV.cross(normal).normalize();

    {
      // Solve the Least Squares fit
      static constexpr uint32_t k_NoNormals = 3;
      static constexpr uint32_t k_UseNormals = 7;
      uint32_t cols = k_NoNormals;
      if(m_UseNormalsForCurveFitting)
      {
        cols = k_UseNormals;
      }
      const usize rows = patchCentroidsTuples;
      Eigen::MatrixXd a(rows, cols);
      Eigen::VectorXd b(rows);
      usize usableRows = 0;
      for(usize m = 0; m < rows; ++m)
      {
        const auto offset = centroid(m) - seed;
        const float64 x = tangentU.dot(offset);
        const float64 y = tangentV.dot(offset);
        const float64 z = normal.dot(offset);

        a(static_cast<Eigen::Index>(m)) = 0.5 * x * x;            // 1/2 x^2
        a(static_cast<Eigen::Index>(m + rows)) = x * y;           // x*y
        a(static_cast<Eigen::Index>(m + rows * 2)) = 0.5 * y * y; // 1/2 y^2
        if(m_UseNormalsForCurveFitting)
        {
          a(static_cast<Eigen::Index>(m + rows * 3)) = x * x * x;
          a(static_cast<Eigen::Index>(m + rows * 4)) = x * x * y;
          a(static_cast<Eigen::Index>(m + rows * 5)) = x * y * y;
          a(static_cast<Eigen::Index>(m + rows * 6)) = y * y * y;
        }
        b[static_cast<Eigen::Index>(m)] = z; // The Z Values
        if(m != 0 && !a.row(static_cast<Eigen::Index>(m)).isZero(0.0))
        {
          ++usableRows;
        }
      }

      // The seed row is zero. Each coefficient needs a nonzero neighbor row.
      // The column norms below also reject nonfinite coefficients.
      if(usableRows < cols || !b.allFinite())
      {
        markOutputsInvalid(triId);
        continue;
      }

      // Enough usable rows do not make the fit unique: neighbors on one line (3 coefficients), or on two parallel
      // lines (7 coefficients), leave a null space, and the solver would return arbitrary curvatures. Scale each
      // column to unit norm so the rank test does not depend on the length unit of the centroids, then require full
      // rank. The threshold sqrt(epsilon) also rejects patches that are degenerate up to rounding noise.
      const Eigen::VectorXd columnNorms = a.colwise().norm().transpose();
      if(!columnNorms.allFinite() || (columnNorms.array() == 0.0).any())
      {
        markOutputsInvalid(triId);
        continue;
      }
      const Eigen::VectorXd columnScale = columnNorms.cwiseInverse();
      Eigen::ColPivHouseholderQR<Eigen::MatrixXd> qr(a * columnScale.asDiagonal());
      qr.setThreshold(std::sqrt(std::numeric_limits<double>::epsilon()));
      if(qr.rank() < static_cast<Eigen::Index>(cols))
      {
        markOutputsInvalid(triId);
        continue;
      }
      const Eigen::VectorXd sln1 = columnScale.cwiseProduct(qr.solve(b));

      // The first three coefficients (A, B, C) form the Weingarten matrix. The principal curvatures and principal
      // directions are its eigenvalues and eigenvectors. The cubic coefficients of the normals fit are not used.
      Eigen::Matrix2d weingarten;
      weingarten << sln1(0), sln1(1), sln1(1), sln1(2);

      if(!weingarten.allFinite())
      {
        markOutputsInvalid(triId);
        continue;
      }
      const Eigen::SelfAdjointEigenSolver<Eigen::Matrix2d> eig(weingarten);
      if(eig.info() != Eigen::Success || !eig.eigenvalues().allFinite() || !eig.eigenvectors().allFinite())
      {
        markOutputsInvalid(triId);
        continue;
      }

      // Eigen returns ascending eigenvalues, so negating them gives kappa1 >= kappa2.
      const float64 kappa1 = -eig.eigenvalues()(0);
      const float64 kappa2 = -eig.eigenvalues()(1);
      if(computeGaussian && !std::isfinite(kappa1 * kappa2))
      {
        markOutputsInvalid(triId);
        continue;
      }

      if(computeWeingartenMatrix)
      {
        m_WeingartenMatrix->setComponent(triId, 0, weingarten.coeff(0, 0));
        m_WeingartenMatrix->setComponent(triId, 1, weingarten.coeff(0, 1));
        m_WeingartenMatrix->setComponent(triId, 2, weingarten.coeff(1, 0));
        m_WeingartenMatrix->setComponent(triId, 3, weingarten.coeff(1, 1));
      }

      m_PrincipleCurvature1->setValue(triId, kappa1);
      m_PrincipleCurvature2->setValue(triId, kappa2);

      if(computeGaussian)
      {
        m_GaussianCurvature->setValue(triId, kappa1 * kappa2);
      }
      if(computeMean)
      {
        m_MeanCurvature->setValue(triId, std::midpoint(kappa1, kappa2));
      }

      if(computeDirection)
      {
        // Express each unit eigenvector in the same tangent basis used for the fit.
        const auto& vectors = eig.eigenvectors();
        const auto dir1 = tangentU * vectors(0, 0) + tangentV * vectors(1, 0);
        const auto dir2 = tangentU * vectors(0, 1) + tangentV * vectors(1, 1);
        m_PrincipleDirection1->getDataStoreRef().setTuple(triId, dir1.data());
        m_PrincipleDirection2->getDataStoreRef().setTuple(triId, dir2.data());
      }
    }

  } // End Loop over this triangle

  m_Filter->reportCompletedFace(invalidFrameCount);
}
} // namespace nx::core
