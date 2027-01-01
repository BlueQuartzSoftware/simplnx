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
#include "PointSampleTriangleGeometry.hpp"
#include "TupleTransfer.hpp"

#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

using namespace nx::core;

// -----------------------------------------------------------------------------
PointSampleTriangleGeometry::PointSampleTriangleGeometry(DataStructure& dataStructure, PointSampleTriangleGeometryInputs* inputValues, const std::atomic_bool& shouldCancel,
                                                         const IFilter::MessageHandler& mesgHandler)
: m_DataStructure(dataStructure)
, m_Inputs(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

Result<> PointSampleTriangleGeometry::operator()()
{
  DataPath triangleGeometryDataPath = m_Inputs->p_triangle_geometry;
  auto& triangle = m_DataStructure.getDataRefAs<TriangleGeom>(triangleGeometryDataPath);
  if(m_Inputs->p_number_of_samples == 0)
  {
    return {};
  }
  std::vector<DataObject::IdType> required = {triangle.getVerticesRef().getId(), triangle.getFacesRef().getId(),
                                              m_DataStructure.getDataRefAs<IDataArray>(m_Inputs->p_triangle_areas_array_path).getId()};
  if(m_Inputs->p_use_mask)
  {
    required.push_back(m_DataStructure.getDataRefAs<IDataArray>(m_Inputs->p_mask_array_path).getId());
  }
  for(const auto& path : m_Inputs->p_selected_data_array_paths)
  {
    required.push_back(m_DataStructure.getDataRefAs<IDataArray>(path).getId());
  }
  auto resolved = m_DataStructure.validateResolvedTupleShapes(required);
  if(resolved.invalid())
  {
    return resolved;
  }
  const auto numTris = static_cast<int64_t>(triangle.getNumberOfFaces());
  auto& vertex = m_DataStructure.getDataRefAs<VertexGeom>(m_Inputs->p_vertex_geometry_path);

  std::mt19937_64 generator(m_Inputs->seed);
  std::uniform_real_distribution<> distribution(0.0f, 1.0f);

  // Initialize the Triangle Weights with the Triangle Area Values
  const auto& faceAreasStore = m_DataStructure.getDataAs<Float64ArrayType>(m_Inputs->p_triangle_areas_array_path)->getDataStoreRef();

  // VS2013 does not implement the iterator constructor for std::discrete_distribution<>, which
  // really is a massively idiotic oversight; hack the equivalent using the unary_op constructor
  std::discrete_distribution<size_t> triangleDistribution(numTris, -0.5, -0.5 + static_cast<double>(numTris), [&faceAreasStore](double index) { return faceAreasStore[static_cast<size_t>(index)]; });

  ThrottledMessageHandler progressThrottle(m_MessageHandler);
  progressThrottle.reset(m_Inputs->p_number_of_samples, "Sampling Triangles");
  int64_t counter = 0;

  std::vector<FloatVec3Type> faceVerts = {{0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 0.0F}};

  // We get the pointer to the Array instead of a reference because it might not have been set because
  // the bool "use_mask" might have been false, but we do NOT want to try to get the array
  // 'on demand' in the loop. That is a BAD idea as is it really slow to do that. (10x slower).
  std::unique_ptr<mask_compare_utilities::MaskCompare> maskArray = nullptr;
  if(m_Inputs->p_use_mask)
  {
    try
    {
      maskArray = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_Inputs->p_mask_array_path);
    } catch(const std::out_of_range& exception)
    {
      // This really should NOT be happening as the path was verified during preflight BUT we may be calling this from
      // somewhere else that is NOT going through the normal nx::core::IFilter API of Preflight and Execute
      std::string message = fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_Inputs->p_mask_array_path.toString());
      return MakeErrorResult(-506, message);
    }
  }

  // Get a reference to the Vertex List
  AbstractDataStore<IGeometry::SharedVertexListType::value_type>& vertices = vertex.getVertices()->getDataStoreRef();

  // Create a vector of TupleTransferFunctions for each of the Triangle Face to Vertex Data Arrays
  std::vector<std::shared_ptr<AbstractTupleTransfer>> tupleTransferFunctions;
  for(size_t i = 0; i < m_Inputs->p_selected_data_array_paths.size(); i++)
  {
    ::AddTupleTransferInstance(m_DataStructure, m_Inputs->p_selected_data_array_paths[i], m_Inputs->p_created_data_array_paths[i], tupleTransferFunctions);
  }

  for(int64_t curVertex = 0; curVertex < m_Inputs->p_number_of_samples; curVertex++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    int64_t randomTri = 0;

    if(m_Inputs->p_use_mask && maskArray != nullptr)
    {
      while(true)
      {
        randomTri = static_cast<int64_t>(triangleDistribution(generator));
        if(randomTri >= numTris || randomTri < 0)
        {
          throw std::out_of_range(fmt::format("Generated Random Triangle Index '{}' was out of range. '0->{}'", randomTri, numTris));
        }
        if(maskArray->isTrue(randomTri))
        {
          break;
        }
      }
    }
    else
    {
      randomTri = static_cast<int64_t>(triangleDistribution(generator));
      if(randomTri >= numTris || randomTri < 0)
      {
        throw std::out_of_range(fmt::format("Generated Random Triangle Index '{}' was out of range. '0->{}'", randomTri, numTris));
      }
    }

    triangle.getFaceCoordinates(randomTri, faceVerts);

    auto r1 = static_cast<float>(distribution(generator));
    auto r2 = static_cast<float>(distribution(generator));

    float prefactorA = 1.0f - sqrtf(r1);
    float prefactorB = sqrtf(r1) * (1 - r2);
    float prefactorC = sqrtf(r1) * r2;

    vertices[curVertex * 3 + 0] = (prefactorA * faceVerts[0][0]) + (prefactorB * faceVerts[1][0]) + (prefactorC * faceVerts[2][0]);
    vertices[curVertex * 3 + 1] = (prefactorA * faceVerts[0][1]) + (prefactorB * faceVerts[1][1]) + (prefactorC * faceVerts[2][1]);
    vertices[curVertex * 3 + 2] = (prefactorA * faceVerts[0][2]) + (prefactorB * faceVerts[1][2]) + (prefactorC * faceVerts[2][2]);

    // Transfer the face data to the vertex data
    for(size_t dataVectorIndex = 0; dataVectorIndex < m_Inputs->p_selected_data_array_paths.size(); dataVectorIndex++)
    {
      tupleTransferFunctions[dataVectorIndex]->pointSampleTransfer(randomTri, curVertex);
    }

    counter++;
    if(counter % 1024 == 0 || counter == m_Inputs->p_number_of_samples)
    {
      progressThrottle.updatePercent(counter);
    }
  }

  return {};
}
