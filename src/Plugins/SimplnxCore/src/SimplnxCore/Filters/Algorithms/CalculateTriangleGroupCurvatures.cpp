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

#include "simplnx/Common/Matrix3X3.hpp"
#include "simplnx/Utilities/ParallelAlgorithmUtilities.hpp"

#include "SimplnxCore/Filters/Algorithms/FindNRingNeighbors.hpp"
#include "SimplnxCore/Filters/FeatureFaceCurvatureFilter.hpp"

#include <Eigen/Dense>

#include <cmath>
#include <limits>

#include <array>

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
    int64_t t = *iter;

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

  for(int64_t t : triPatch)
  {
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
static void SubtractVector3d(Float64AbstractDataStoreType& data, const std::array<double, 3>& v)
{
  size_t count = data.getNumberOfTuples();
  for(size_t i = 0; i < count; ++i)
  {
    const usize offset = i * 3;
    data.setValue(offset + 0, data.getValue(offset + 0) - v[0]);
    data.setValue(offset + 1, data.getValue(offset + 1) - v[1]);
    data.setValue(offset + 2, data.getValue(offset + 2) - v[2]);
  }
}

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

    // Translate the patch to the 0,0,0 origin
    std::array<double, 3> sub = {patchCentroids->getComponentValue(0, 0), patchCentroids->getComponentValue(0, 1), patchCentroids->getComponentValue(0, 2)};
    SubtractVector3d(*patchCentroids, sub);

    nx::core::Matrix3X1dType np = {patchNormals->getComponentValue(0, 0), patchNormals->getComponentValue(0, 1), patchNormals->getComponentValue(0, 2)};

    nx::core::Matrix3X1dType seedCentroid = {patchCentroids->getComponentValue(0, 0), patchCentroids->getComponentValue(0, 1), patchCentroids->getComponentValue(0, 2)};
    nx::core::Matrix3X1dType firstCentroid = {patchCentroids->getComponentValue(1, 0), patchCentroids->getComponentValue(1, 1), patchCentroids->getComponentValue(1, 2)};

    nx::core::Matrix3X1dType temp = {firstCentroid[0] - seedCentroid[0], firstCentroid[1] - seedCentroid[1], firstCentroid[2] - seedCentroid[2]};
    nx::core::Matrix3X1dType vp = {0.0, 0.0, 0.0};

    // Cross Product of np and temp
    np = np.normalize();
    vp = np.cross(temp).normalize();

    // get the third orthogonal vector
    Matrix3X1dType up = vp.cross(np).normalize();

    // this constitutes a rotation matrix to a local coordinate system
    nx::core::Matrix3X3DType rot = {up[0], up[1], up[2], vp[0], vp[1], vp[2], np[0], np[1], np[2]};
    double outPtr[3] = {0.0, 0.0, 0.0};
    // Transform all centroids and normals to a new coordinate system
    for(size_t m = 0; m < patchCentroids->getNumberOfTuples(); ++m)
    {
      nx::core::Matrix3X1dType patchCentroid = {patchCentroids->getComponentValue(m, 0), patchCentroids->getComponentValue(m, 1), patchCentroids->getComponentValue(m, 2)};
      auto out = rot * patchCentroid;

      if(std::isnan(out[0]) || std::isnan(out[1]) || std::isnan(out[2]))
      {
        break;
      }
      // Copy the result back into `patchCentroids`
      patchCentroids->setTuple(m, out.data());

      nx::core::Matrix3X1dType patchNormal = {patchNormals->getComponentValue(m, 0), patchNormals->getComponentValue(m, 1), patchNormals->getComponentValue(m, 2)};
      out = rot * patchNormal;
      patchNormals->setTuple(m, out.data());

      // We rotate the normals now, but we don't use them yet. If we start using part 3 of Goldfeather's paper, then we
      // will need the normals.
    }

    {
      // Solve the Least Squares fit
      static constexpr uint32_t k_NoNormals = 3;
      static constexpr uint32_t k_UseNormals = 7;
      uint32_t cols = k_NoNormals;
      if(m_UseNormalsForCurveFitting)
      {
        cols = k_UseNormals;
      }
      size_t rows = patchCentroids->getNumberOfTuples();
      Eigen::MatrixXd a(rows, cols);
      Eigen::VectorXd b(rows);
      usize usableRows = 0;
      double x = 0.0;
      double y = 0.0;
      double z = 0.0;
      for(size_t m = 0; m < rows; ++m)
      {
        x = patchCentroids->getComponentValue(m, 0);
        y = patchCentroids->getComponentValue(m, 1);
        z = patchCentroids->getComponentValue(m, 2);

        a(m) = 0.5 * x * x;            // 1/2 x^2
        a(m + rows) = x * y;           // x*y
        a(m + rows * 2) = 0.5 * y * y; // 1/2 y^2
        if(m_UseNormalsForCurveFitting)
        {
          a(m + rows * 3) = x * x * x;
          a(m + rows * 4) = x * x * y;
          a(m + rows * 5) = x * y * y;
          a(m + rows * 6) = y * y * y;
        }
        b[m] = z; // The Z Values
        if(m != 0 && a.row(m).allFinite() && !a.row(m).isZero(0.0) && std::isfinite(z))
        {
          ++usableRows;
        }
      }

      // Translation makes the seed row zero. Each coefficient needs a usable neighbor row.
      if(usableRows < cols)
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

      if(computeWeingartenMatrix)
      {
        m_WeingartenMatrix->setComponent(triId, 0, weingarten.coeff(0, 0));
        m_WeingartenMatrix->setComponent(triId, 1, weingarten.coeff(0, 1));
        m_WeingartenMatrix->setComponent(triId, 2, weingarten.coeff(1, 0));
        m_WeingartenMatrix->setComponent(triId, 3, weingarten.coeff(1, 1));
      }

      Eigen::SelfAdjointEigenSolver<Eigen::Matrix2d> eig(weingarten);
      Eigen::SelfAdjointEigenSolver<Eigen::Matrix2d>::RealVectorType eValues = eig.eigenvalues();
      Eigen::SelfAdjointEigenSolver<Eigen::Matrix2d>::MatrixType eVectors = eig.eigenvectors();

      // Kappa1 >= Kappa2
      double kappa1 = eValues(0) * -1; // Kappa 1
      double kappa2 = eValues(1) * -1; // kappa 2
      if(kappa1 < kappa2)
      {
        throw std::runtime_error("Kappa1 should be >= Kappa2");
      }
      m_PrincipleCurvature1->setValue(triId, kappa1);
      m_PrincipleCurvature2->setValue(triId, kappa2);

      if(computeGaussian)
      {
        m_GaussianCurvature->setValue(triId, kappa1 * kappa2);
      }
      if(computeMean)
      {
        m_MeanCurvature->setValue(triId, (kappa1 + kappa2) / 2.0);
      }

      if(computeDirection)
      {
        Eigen::Matrix3d eRotT;
        eRotT.row(0) = Eigen::Vector3d(up[0], vp[0], np[0]);
        eRotT.row(1) = Eigen::Vector3d(up[1], vp[1], np[1]);
        eRotT.row(2) = Eigen::Vector3d(up[2], vp[2], np[2]);

        // Rotate our principal directions back into the original coordinate system
        Eigen::Vector3d dir1(eVectors.col(0)(0), eVectors.col(0)(1), 0.0);
        dir1 = eRotT * dir1;
        std::copy(dir1.data(), dir1.data() + 3, m_PrincipleDirection1->begin() + (triId * 3));

        Eigen::Vector3d dir2(eVectors.col(1)(0), eVectors.col(1)(1), 0.0);
        dir2 = eRotT * dir2;
        std::copy(dir2.data(), dir2.data() + 3, m_PrincipleDirection2->begin() + (triId * 3));
      }
    }

  } // End Loop over this triangle

  // Send some feedback
  m_Filter->sendThreadSafeProgressMessage(1);
}
} // namespace nx::core
