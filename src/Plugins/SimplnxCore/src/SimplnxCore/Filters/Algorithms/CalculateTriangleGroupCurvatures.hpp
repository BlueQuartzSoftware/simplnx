/* ============================================================================
 * Copyright (c) 2009-2016 BlueQuartz Software, LLC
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

#pragma once

#include <set>

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include "SimplnxCore/Filters/Algorithms/FeatureFaceCurvature.hpp"
#include "SimplnxCore/SimplnxCore_export.hpp"

namespace nx::core
{
/**
 * @brief The CalculateTriangleGroupCurvatures class calculates the curvature values for a group of triangles
 * where each triangle in the group will have the 2 Principal Curvature values computed and optionally
 * the 2 Principal Directions and optionally the Mean and Gaussian Curvature computed.
 */
class SIMPLNXCORE_EXPORT CalculateTriangleGroupCurvatures
{
public:
  CalculateTriangleGroupCurvatures(FeatureFaceCurvature* filter, int64_t nring, std::vector<int64_t> triangleIds, bool useNormalsForCurveFitting, Float64ArrayType* principleCurvature1,
                                   Float64ArrayType* principleCurvature2, Float64ArrayType* principleDirection1, Float64ArrayType* principleDirection2, Float64ArrayType* gaussianCurvature,
                                   Float64ArrayType* meanCurvature, Float64ArrayType* weingartenMatrix, TriangleGeom* trianglesGeom, Int32ArrayType* surfaceMeshFaceLabels,
                                   Float64ArrayType* surfaceMeshFaceNormals, Float64ArrayType* surfaceMeshTriangleCentroids, const IFilter::MessageHandler& messageHandler,
                                   const std::atomic_bool& shouldCancel);

  virtual ~CalculateTriangleGroupCurvatures();

  CalculateTriangleGroupCurvatures(const CalculateTriangleGroupCurvatures&) = default;
  CalculateTriangleGroupCurvatures(CalculateTriangleGroupCurvatures&&) noexcept = default;
  CalculateTriangleGroupCurvatures& operator=(const CalculateTriangleGroupCurvatures&) = delete;
  CalculateTriangleGroupCurvatures& operator=(CalculateTriangleGroupCurvatures&&) noexcept = delete;

  /**
   * @brief Fits curvature to the selected triangle group.
   * A triangle without a usable tangent frame gets NaN in every requested output and contributes to the filter warning.
   * @pre The neighborhood ring count is at least 1; triangle and output selections are valid.
   */
  void operator()() const;

  using UniqueFaceIdsTType = std::set<int64_t>;

private:
  /**
   * @brief Writes NaN to every component of each allocated output for one triangle.
   * @param triId Identifies the triangle that has no valid curvature.
   */
  void markOutputsInvalid(int64 triId) const;

  FeatureFaceCurvature* m_Filter = nullptr;
  int64_t m_NRing;
  std::vector<int64_t> m_TriangleIds;
  bool m_UseNormalsForCurveFitting;
  Float64ArrayType* m_PrincipleCurvature1;
  Float64ArrayType* m_PrincipleCurvature2;
  Float64ArrayType* m_PrincipleDirection1;
  Float64ArrayType* m_PrincipleDirection2;
  Float64ArrayType* m_GaussianCurvature;
  Float64ArrayType* m_MeanCurvature;
  Float64ArrayType* m_WeingartenMatrix;
  TriangleGeom* m_TrianglesPtr;
  Int32ArrayType* m_SurfaceMeshFaceLabels;
  Float64ArrayType* m_SurfaceMeshFaceNormals;
  Float64ArrayType* m_SurfaceMeshTriangleCentroids;
  const IFilter::MessageHandler& m_MessageHandler;
  const std::atomic_bool& m_ShouldCancel;
};
} // namespace nx::core
