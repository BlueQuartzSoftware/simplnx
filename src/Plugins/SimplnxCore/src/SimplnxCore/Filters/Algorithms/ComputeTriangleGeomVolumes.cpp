#include "ComputeTriangleGeomVolumes.hpp"

#include <algorithm>

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/Meshing/TriangleUtilities.hpp"

using namespace nx::core;

// -----------------------------------------------------------------------------
ComputeTriangleGeomVolumes::ComputeTriangleGeomVolumes(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                       ComputeTriangleGeomVolumesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& ComputeTriangleGeomVolumes::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ComputeTriangleGeomVolumes::operator()()
{
  const auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry_path);
  const auto& faceLabels = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->face_labels_array_path)->getDataStoreRef();

  auto& volumeArray = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->volumes_array_path);
  const auto maxFaceLabel = std::ranges::max_element(faceLabels);
  if(maxFaceLabel == faceLabels.end() || *maxFaceLabel < 0)
  {
    // No face contributes to a feature. Resizing the matrix would discard unrelated feature data.
    volumeArray.fill(0.0F);
    return {};
  }

  const ShapeType tDims = {static_cast<usize>(*maxFaceLabel) + 1};
  auto& featAttrMat = m_DataStructure.getDataRefAs<AttributeMatrix>(m_InputValues->feature_attribute_matrix_path);
  Result<> resizeResult = featAttrMat.resizeTuples(tDims);
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  auto& volumes = volumeArray.getDataStoreRef();
  volumes.fill(0.0f); // Initialize all volumes to ZERO

  // Ensure any FeatureId/FaceLabel that is used will be a valid index into the volumes array.
  auto validateNumFeatResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->volumes_array_path,
                                                                                  m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->face_labels_array_path), true, m_MessageHandler);
  if(validateNumFeatResult.invalid())
  {
    return validateNumFeatResult;
  }

  auto result = meshing_utilities::CalculateFeatureVolumes(triangleGeom.getFaces()->getDataStoreRef(), triangleGeom.getVertices()->getDataStoreRef(), faceLabels, volumes, m_ShouldCancel);
  if(result.invalid())
  {
    return result;
  }

  for(auto&& volume : volumes)
  {
    volume = std::abs(volume);
  }

  return {};
}
