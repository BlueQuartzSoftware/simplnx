#include "ComputeShapes.hpp"

#include "OrientationAnalysis/utilities/OrientationUtilities.hpp"

#include "simplnx/Common/Numbers.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <Eigen/Core>
#include <Eigen/Eigenvalues>

#include <nonstd/span.hpp>

#include <array>
#include <numbers>
#include <utility>
#include <vector>

namespace
{
std::array<nx::core::usize, 2> ActivePlanarAxes(const nx::core::ImageGeom& geometry)
{
  if(geometry.getNumZCells() == 1)
  {
    return {0, 1};
  }
  if(geometry.getNumYCells() == 1)
  {
    return {0, 2};
  }
  return {1, 2};
}

/**
 * @brief Sorts three values by index.
 * @tparam T Specifies the comparable value type.
 * @param a Identifies the first value.
 * @param b Identifies the second value.
 * @param c Identifies the third value.
 * @param lowToHigh Selects ascending order.
 * @return Indices in the selected order.
 */
template <typename T>
std::array<size_t, 3> TripletSort(T a, T b, T c, bool lowToHigh)
{
  constexpr size_t k_A = 0;
  constexpr size_t k_B = 1;
  constexpr size_t k_CIdx = 2;
  std::array<size_t, 3> idx = {0, 1, 2};
  if(a > b && a > c)
  {
    // sorted[2] = a;
    if(b > c)
    {
      // sorted[1] = b;
      // sorted[0] = c;
      idx = {k_CIdx, k_B, k_A};
    }
    else
    {
      // sorted[1] = c;
      // sorted[0] = b;
      idx = {k_B, k_CIdx, k_A};
    }
  }
  else if(b > a && b > c)
  {
    // sorted[2] = b;
    if(a > c)
    {
      // sorted[1] = a;
      // sorted[0] = c;
      idx = {k_CIdx, k_A, k_B};
    }
    else
    {
      // sorted[1] = c;
      // sorted[0] = a;
      idx = {k_A, k_CIdx, k_B};
    }
  }
  else if(a > b)
  {
    // sorted[1] = a;
    // sorted[0] = b;
    // sorted[2] = c;
    idx = {k_B, k_A, k_CIdx};
  }
  else if(a >= c && b >= c)
  {
    // sorted[0] = c;
    // sorted[1] = a;
    // sorted[2] = b;
    idx = {k_CIdx, k_A, k_B};
  }
  else
  {
    // sorted[0] = a;
    // sorted[1] = b;
    // sorted[2] = c;
    idx = {k_A, k_B, k_CIdx};
  }

  if(!lowToHigh)
  {
    std::swap(idx[0], idx[2]);
  }
  return idx;
}

} // namespace
using namespace nx::core;

// -----------------------------------------------------------------------------
ComputeShapes::ComputeShapes(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ComputeShapesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
, m_Throttle(mesgHandler)
{
}

// -----------------------------------------------------------------------------
ComputeShapes::~ComputeShapes() noexcept = default;

// -----------------------------------------------------------------------------
const std::atomic_bool& ComputeShapes::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ComputeShapes::operator()()
{
  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  auto validateNumFeatResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->feature_attribute_matrix_path, featureIds, false, m_MessageHandler);
  if(validateNumFeatResult.invalid())
  {
    return validateNumFeatResult;
  }

  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
  auto spacing = imageGeom.getSpacing();

  m_ScaleFactor = static_cast<double>(1.0f / spacing[0]);
  if(spacing[1] > spacing[0] && spacing[1] > spacing[2])
  {
    m_ScaleFactor = static_cast<double>(1.0f / spacing[1]);
  }
  if(spacing[2] > spacing[0] && spacing[2] > spacing[1])
  {
    m_ScaleFactor = static_cast<double>(1.0f / spacing[2]);
  }

  auto& centroids = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->centroids_array_path);

  auto numfeaturesResult = ResolveTupleCount(centroids.getNumberOfTuples(), centroids.getName());
  if(numfeaturesResult.invalid())
  {
    return ConvertResult(std::move(numfeaturesResult));
  }
  const usize numfeatures = numfeaturesResult.value();

  m_FeatureMoments.assign(numfeatures * 6, 0.0F);
  m_FeatureEigenVals.assign(numfeatures * 3, 0.0F);

  // this is a temp array that is used during the calculations
  m_EFVec.resize(numfeatures * 9);

  if(imageGeom.getNumXCells() > 1 && imageGeom.getNumYCells() > 1 && imageGeom.getNumZCells() > 1)
  {
    if(Result<> result = findMoments(); result.invalid())
    {
      return ConvertResult(std::move(result));
    }
    findAxes();
    findAxisEulers();
  }
  if(imageGeom.getNumXCells() == 1 || imageGeom.getNumYCells() == 1 || imageGeom.getNumZCells() == 1)
  {
    if(Result<> result = findMoments2D(); result.invalid())
    {
      return ConvertResult(std::move(result));
    }
    findAxes2D();
    findAxisEulers2D();
  }

  return {};
}

// -----------------------------------------------------------------------------
Result<> ComputeShapes::findMoments()
{
  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);

  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto& centroids = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->centroids_array_path);
  // Calculated Arrays
  auto& volumes = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->volumes_array_path);
  auto& omega3s = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->omega3s_array_path);

  float u200 = 0.0f;
  float u020 = 0.0f;
  float u002 = 0.0f;
  float u110 = 0.0f;
  float u011 = 0.0f;
  float u101 = 0.0f;
  float xx = 0.0f;
  float yy = 0.0f;
  float zz = 0.0f;
  float xy = 0.0f;
  float xz = 0.0f;
  float yz = 0.0f;

  size_t xPoints = imageGeom.getNumXCells();
  size_t yPoints = imageGeom.getNumYCells();
  size_t zPoints = imageGeom.getNumZCells();
  FloatVec3Type spacing = imageGeom.getSpacing();

  // using a modified resolution to keep the moment calculations "small" and prevent exceeding numerical bounds.
  // scaleFactor is applied later to rescale the calculated axis lengths
  float modXRes = spacing[0] * static_cast<float>(m_ScaleFactor);
  float modYRes = spacing[1] * static_cast<float>(m_ScaleFactor);
  float modZRes = spacing[2] * static_cast<float>(m_ScaleFactor);

  auto numfeaturesResult = ResolveTupleCount(centroids.getNumberOfTuples(), centroids.getName());
  if(numfeaturesResult.invalid())
  {
    return ConvertResult(std::move(numfeaturesResult));
  }
  const usize numfeatures = numfeaturesResult.value();

  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  float x1 = 0.0f;
  float x2 = 0.0f;
  float y1 = 0.0f;
  float y2 = 0.0f;
  float z1 = 0.0f;
  float z2 = 0.0f;
  float xdist1 = 0.0f;
  float xdist2 = 0.0f;
  float xdist3 = 0.0f;
  float xdist4 = 0.0f;
  float xdist5 = 0.0f;
  float xdist6 = 0.0f;
  float xdist7 = 0.0f;
  float xdist8 = 0.0f;
  float ydist1 = 0.0f;
  float ydist2 = 0.0f;
  float ydist3 = 0.0f;
  float ydist4 = 0.0f;
  float ydist5 = 0.0f;
  float ydist6 = 0.0f;
  float ydist7 = 0.0f;
  float ydist8 = 0.0f;
  float zdist1 = 0.0f;
  float zdist2 = 0.0f;
  float zdist3 = 0.0f;
  float zdist4 = 0.0f;
  float zdist5 = 0.0f;
  float zdist6 = 0.0f;
  float zdist7 = 0.0f;
  float zdist8 = 0.0f;
  // The local centroid cache avoids random feature lookup in the voxel loop.
  std::vector<float32> localCentroids(numfeatures * 3);
  if(Result<> ioResult = centroids.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(localCentroids.data(), localCentroids.size())); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  // Local counts avoid per-voxel volume writes.
  std::vector<float32> featureVoxelCounts(numfeatures, 0.0f);

  // Read FeatureIds one Z-slice at a time: a single bulk read per slice replaces one store access per
  // voxel. The buffer is sized to a single slice (xPoints * yPoints), never the whole volume.
  const usize sliceSize = xPoints * yPoints;
  std::vector<int32> featureIdsSlice(sliceSize);
  const auto& featureIdsStore = featureIds.getDataStoreRef();

  size_t zStride = 0;
  size_t yStride = 0;
  m_MessageHandler.sendInfoMessage("Computing Volume Moment Slices");
  m_Throttle.reset(zPoints, "Computing Volume Moment Slices");
  for(size_t i = 0; i < zPoints; i++)
  {
    m_Throttle.updateCount(i);
    if(m_ShouldCancel)
    {
      return {};
    }

    zStride = i * xPoints * yPoints;
    if(Result<> ioResult = featureIdsStore.copyIntoBuffer(zStride, nonstd::span<int32>(featureIdsSlice.data(), sliceSize)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
    for(size_t j = 0; j < yPoints; j++)
    {
      yStride = j * xPoints;
      for(size_t k = 0; k < xPoints; k++)
      {
        int32_t gnum = featureIdsSlice[yStride + k];
        FloatVec3Type voxelCenter = imageGeom.getCoordsf(k, j, i);
        x = voxelCenter[0] * static_cast<float>(m_ScaleFactor);
        y = voxelCenter[1] * static_cast<float>(m_ScaleFactor);
        z = voxelCenter[2] * static_cast<float>(m_ScaleFactor);
        x1 = x + (modXRes / 4.0f);
        x2 = x - (modXRes / 4.0f);
        y1 = y + (modYRes / 4.0f);
        y2 = y - (modYRes / 4.0f);
        z1 = z + (modZRes / 4.0f);
        z2 = z - (modZRes / 4.0f);

        xdist1 = (x1 - (localCentroids[gnum * 3 + 0] * static_cast<float>(m_ScaleFactor)));
        ydist1 = (y1 - (localCentroids[gnum * 3 + 1] * static_cast<float>(m_ScaleFactor)));
        zdist1 = (z1 - (localCentroids[gnum * 3 + 2] * static_cast<float>(m_ScaleFactor)));

        xdist2 = (x1 - (localCentroids[gnum * 3 + 0] * static_cast<float>(m_ScaleFactor)));
        ydist2 = (y1 - (localCentroids[gnum * 3 + 1] * static_cast<float>(m_ScaleFactor)));
        zdist2 = (z2 - (localCentroids[gnum * 3 + 2] * static_cast<float>(m_ScaleFactor)));
        xdist3 = (x1 - (localCentroids[gnum * 3 + 0] * static_cast<float>(m_ScaleFactor)));
        ydist3 = (y2 - (localCentroids[gnum * 3 + 1] * static_cast<float>(m_ScaleFactor)));
        zdist3 = (z1 - (localCentroids[gnum * 3 + 2] * static_cast<float>(m_ScaleFactor)));
        xdist4 = (x1 - (localCentroids[gnum * 3 + 0] * static_cast<float>(m_ScaleFactor)));
        ydist4 = (y2 - (localCentroids[gnum * 3 + 1] * static_cast<float>(m_ScaleFactor)));
        zdist4 = (z2 - (localCentroids[gnum * 3 + 2] * static_cast<float>(m_ScaleFactor)));
        xdist5 = (x2 - (localCentroids[gnum * 3 + 0] * static_cast<float>(m_ScaleFactor)));
        ydist5 = (y1 - (localCentroids[gnum * 3 + 1] * static_cast<float>(m_ScaleFactor)));
        zdist5 = (z1 - (localCentroids[gnum * 3 + 2] * static_cast<float>(m_ScaleFactor)));
        xdist6 = (x2 - (localCentroids[gnum * 3 + 0] * static_cast<float>(m_ScaleFactor)));
        ydist6 = (y1 - (localCentroids[gnum * 3 + 1] * static_cast<float>(m_ScaleFactor)));
        zdist6 = (z2 - (localCentroids[gnum * 3 + 2] * static_cast<float>(m_ScaleFactor)));
        xdist7 = (x2 - (localCentroids[gnum * 3 + 0] * static_cast<float>(m_ScaleFactor)));
        ydist7 = (y2 - (localCentroids[gnum * 3 + 1] * static_cast<float>(m_ScaleFactor)));
        zdist7 = (z1 - (localCentroids[gnum * 3 + 2] * static_cast<float>(m_ScaleFactor)));
        xdist8 = (x2 - (localCentroids[gnum * 3 + 0] * static_cast<float>(m_ScaleFactor)));
        ydist8 = (y2 - (localCentroids[gnum * 3 + 1] * static_cast<float>(m_ScaleFactor)));
        zdist8 = (z2 - (localCentroids[gnum * 3 + 2] * static_cast<float>(m_ScaleFactor)));

        xx = ((ydist1) * (ydist1)) + ((zdist1) * (zdist1)) + ((ydist2) * (ydist2)) + ((zdist2) * (zdist2)) + ((ydist3) * (ydist3)) + ((zdist3) * (zdist3)) + ((ydist4) * (ydist4)) +
             ((zdist4) * (zdist4)) + ((ydist5) * (ydist5)) + ((zdist5) * (zdist5)) + ((ydist6) * (ydist6)) + ((zdist6) * (zdist6)) + ((ydist7) * (ydist7)) + ((zdist7) * (zdist7)) +
             ((ydist8) * (ydist8)) + ((zdist8) * (zdist8));
        yy = ((xdist1) * (xdist1)) + ((zdist1) * (zdist1)) + ((xdist2) * (xdist2)) + ((zdist2) * (zdist2)) + ((xdist3) * (xdist3)) + ((zdist3) * (zdist3)) + ((xdist4) * (xdist4)) +
             ((zdist4) * (zdist4)) + ((xdist5) * (xdist5)) + ((zdist5) * (zdist5)) + ((xdist6) * (xdist6)) + ((zdist6) * (zdist6)) + ((xdist7) * (xdist7)) + ((zdist7) * (zdist7)) +
             ((xdist8) * (xdist8)) + ((zdist8) * (zdist8));
        zz = ((xdist1) * (xdist1)) + ((ydist1) * (ydist1)) + ((xdist2) * (xdist2)) + ((ydist2) * (ydist2)) + ((xdist3) * (xdist3)) + ((ydist3) * (ydist3)) + ((xdist4) * (xdist4)) +
             ((ydist4) * (ydist4)) + ((xdist5) * (xdist5)) + ((ydist5) * (ydist5)) + ((xdist6) * (xdist6)) + ((ydist6) * (ydist6)) + ((xdist7) * (xdist7)) + ((ydist7) * (ydist7)) +
             ((xdist8) * (xdist8)) + ((ydist8) * (ydist8));
        xy = ((xdist1) * (ydist1)) + ((xdist2) * (ydist2)) + ((xdist3) * (ydist3)) + ((xdist4) * (ydist4)) + ((xdist5) * (ydist5)) + ((xdist6) * (ydist6)) + ((xdist7) * (ydist7)) +
             ((xdist8) * (ydist8));
        yz = ((ydist1) * (zdist1)) + ((ydist2) * (zdist2)) + ((ydist3) * (zdist3)) + ((ydist4) * (zdist4)) + ((ydist5) * (zdist5)) + ((ydist6) * (zdist6)) + ((ydist7) * (zdist7)) +
             ((ydist8) * (zdist8));
        xz = ((xdist1) * (zdist1)) + ((xdist2) * (zdist2)) + ((xdist3) * (zdist3)) + ((xdist4) * (zdist4)) + ((xdist5) * (zdist5)) + ((xdist6) * (zdist6)) + ((xdist7) * (zdist7)) +
             ((xdist8) * (zdist8));

        m_FeatureMoments[gnum * 6 + 0] = m_FeatureMoments[gnum * 6 + 0] + static_cast<double>(xx);
        m_FeatureMoments[gnum * 6 + 1] = m_FeatureMoments[gnum * 6 + 1] + static_cast<double>(yy);
        m_FeatureMoments[gnum * 6 + 2] = m_FeatureMoments[gnum * 6 + 2] + static_cast<double>(zz);
        m_FeatureMoments[gnum * 6 + 3] = m_FeatureMoments[gnum * 6 + 3] + static_cast<double>(xy);
        m_FeatureMoments[gnum * 6 + 4] = m_FeatureMoments[gnum * 6 + 4] + static_cast<double>(yz);
        m_FeatureMoments[gnum * 6 + 5] = m_FeatureMoments[gnum * 6 + 5] + static_cast<double>(xz);
        featureVoxelCounts[gnum] += 1.0f;
      }
    }
  }
  m_Throttle.updateCount(zPoints);

  // Write the accumulated raw voxel counts back to the volumes array (feature-level, one pass).
  // The feature loop below reads these counts in place and rescales them to physical volumes,
  // reproducing the original per-voxel accumulation exactly.
  for(size_t featureId = 0; featureId < numfeatures; featureId++)
  {
    volumes[featureId] = featureVoxelCounts[featureId];
  }

  double sphere = (2000.0 * std::numbers::pi * std::numbers::pi) / 9.0;
  // constant for moments because voxels are broken into smaller voxels
  double konst1 = ((modXRes / 2.0) * (modYRes / 2.0) * (modZRes / 2.0));
  // constant for volumes because voxels are counted as one
  double konst2 = static_cast<double>((spacing[0]) * (spacing[1]) * (spacing[2]));
  double konst3 = static_cast<double>((modXRes) * (modYRes) * (modZRes));
  double o3 = 0.0;
  double vol5 = 0.0;
  double omega3 = 0.0;
  m_MessageHandler.sendInfoMessage("Computing Feature Moments");
  m_Throttle.reset(numfeatures > 0 ? numfeatures - 1 : 0, "Computing Feature Moments");
  for(size_t featureId = 1; featureId < numfeatures; featureId++)
  {
    m_Throttle.updateCount(featureId - 1);
    if(m_ShouldCancel)
    {
      return {};
    }

    // calculating the modified volume for the omega3 value
    vol5 = volumes[featureId] * konst3;
    volumes[featureId] = static_cast<float>(volumes[featureId] * konst2);
    m_FeatureMoments[featureId * 6 + 0] = m_FeatureMoments[featureId * 6 + 0] * konst1;
    m_FeatureMoments[featureId * 6 + 1] = m_FeatureMoments[featureId * 6 + 1] * konst1;
    m_FeatureMoments[featureId * 6 + 2] = m_FeatureMoments[featureId * 6 + 2] * konst1;
    m_FeatureMoments[featureId * 6 + 3] = -m_FeatureMoments[featureId * 6 + 3] * konst1;
    m_FeatureMoments[featureId * 6 + 4] = -m_FeatureMoments[featureId * 6 + 4] * konst1;
    m_FeatureMoments[featureId * 6 + 5] = -m_FeatureMoments[featureId * 6 + 5] * konst1;

    // Assemble the moment matrix for eigen analysis.
    Eigen::Matrix3f moment;
    /* clang-format off */
    moment <<
      static_cast<float>(m_FeatureMoments[featureId * 6 + 0]), static_cast<float>(m_FeatureMoments[featureId * 6 + 3]), static_cast<float>(m_FeatureMoments[featureId * 6 + 5]),
      static_cast<float>(m_FeatureMoments[featureId * 6 + 3]), static_cast<float>(m_FeatureMoments[featureId * 6 + 1]), static_cast<float>(m_FeatureMoments[featureId * 6 + 4]),
      static_cast<float>(m_FeatureMoments[featureId * 6 + 5]), static_cast<float>(m_FeatureMoments[featureId * 6 + 4]), static_cast<float>(m_FeatureMoments[featureId * 6 + 2]);
    /* clang-format on */
    Eigen::EigenSolver<Eigen::Matrix3f> es(moment);
    Eigen::EigenSolver<Eigen::Matrix3f>::EigenvalueType eigenValues = es.eigenvalues();
    Eigen::EigenSolver<Eigen::Matrix3f>::EigenvectorsType eigenVectors = es.eigenvectors();

    // Returns the argument order sorted high to low
    std::array<size_t, 3> idxs = ::TripletSort(eigenValues[0].real(), eigenValues[1].real(), eigenValues[2].real(), false);
    m_FeatureEigenVals[featureId * 3 + 0] = eigenValues[static_cast<Eigen::Index>(idxs[0])].real();
    m_FeatureEigenVals[featureId * 3 + 1] = eigenValues[static_cast<Eigen::Index>(idxs[1])].real();
    m_FeatureEigenVals[featureId * 3 + 2] = eigenValues[static_cast<Eigen::Index>(idxs[2])].real();

    // The largest eigenvector becomes the third reference-frame column.
    auto col = eigenVectors.col(static_cast<Eigen::Index>(idxs[0]));
    m_EFVec[featureId * 9 + 2] = col(0).real();
    m_EFVec[featureId * 9 + 5] = col(1).real();
    m_EFVec[featureId * 9 + 8] = col(2).real();

    // Then the next largest into the 2nd column
    col = eigenVectors.col(static_cast<Eigen::Index>(idxs[1]));
    m_EFVec[featureId * 9 + 1] = col(0).real();
    m_EFVec[featureId * 9 + 4] = col(1).real();
    m_EFVec[featureId * 9 + 7] = col(2).real();

    // The smallest into the 1rst column
    col = eigenVectors.col(static_cast<Eigen::Index>(idxs[2]));
    m_EFVec[featureId * 9 + 0] = col(0).real();
    m_EFVec[featureId * 9 + 3] = col(1).real();
    m_EFVec[featureId * 9 + 6] = col(2).real();

    // Only for Omega3 below
    u200 = static_cast<float>((m_FeatureMoments[featureId * 6 + 1] + m_FeatureMoments[featureId * 6 + 2] - m_FeatureMoments[featureId * 6 + 0]) / 2.0f);
    u020 = static_cast<float>((m_FeatureMoments[featureId * 6 + 0] + m_FeatureMoments[featureId * 6 + 2] - m_FeatureMoments[featureId * 6 + 1]) / 2.0f);
    u002 = static_cast<float>((m_FeatureMoments[featureId * 6 + 0] + m_FeatureMoments[featureId * 6 + 1] - m_FeatureMoments[featureId * 6 + 2]) / 2.0f);
    u110 = static_cast<float>(-m_FeatureMoments[featureId * 6 + 3]);
    u011 = static_cast<float>(-m_FeatureMoments[featureId * 6 + 4]);
    u101 = static_cast<float>(-m_FeatureMoments[featureId * 6 + 5]);

    o3 = static_cast<double>((u200 * u020 * u002) + (2.0f * u110 * u101 * u011) - (u200 * u011 * u011) - (u020 * u101 * u101) - (u002 * u110 * u110));
    vol5 = pow(vol5, 5.0);
    omega3 = vol5 / o3;
    omega3 = omega3 / sphere;
    if(omega3 > 1)
    {
      omega3 = 1.0;
    }
    if(vol5 == 0.0)
    {
      omega3 = 0.0;
    }
    omega3s[featureId] = static_cast<float>(omega3);
  }
  m_Throttle.updateCount(numfeatures > 0 ? numfeatures - 1 : 0);

  return {};
}

// -----------------------------------------------------------------------------
Result<> ComputeShapes::findMoments2D()
{

  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto& centroids = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->centroids_array_path);
  auto& volumes = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->volumes_array_path);

  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);

  float xx = 0.0f;
  float yy = 0.0f;
  float xy = 0.0f;
  auto numfeaturesResult = ResolveTupleCount(centroids.getNumberOfTuples(), centroids.getName());
  if(numfeaturesResult.invalid())
  {
    return ConvertResult(std::move(numfeaturesResult));
  }
  const usize numfeatures = numfeaturesResult.value();

  const auto axes = ActivePlanarAxes(imageGeom);
  const auto dims = imageGeom.getDimensions();
  const usize xPoints = dims[axes[0]];
  const usize yPoints = dims[axes[1]];
  const auto spacing = imageGeom.getSpacing();
  const float32 modXRes = static_cast<float32>(spacing[axes[0]] * m_ScaleFactor);
  const float32 modYRes = static_cast<float32>(spacing[axes[1]] * m_ScaleFactor);

  for(size_t featureId = 0; featureId < 6 * numfeatures; featureId++)
  {
    m_FeatureMoments[featureId] = 0.0;
  }

  // Cache the feature-level centroids locally to keep the per-cell centroid reads in RAM rather than
  // routing each through the (out-of-core-capable) store. Sized by feature count.
  std::vector<float32> localCentroids(numfeatures * 3);
  if(Result<> ioResult = centroids.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(localCentroids.data(), localCentroids.size())); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  // Accumulate voxel counts locally, written back to the volumes array once after the scan.
  std::vector<float32> featureVoxelCounts(numfeatures, 0.0f);

  // Read FeatureIds one row (xPoints) at a time via a bounded buffer, replacing one store access per cell.
  std::vector<int32> featureIdsRow(xPoints);
  const auto& featureIdsStore = featureIds.getDataStoreRef();

  size_t yStride = 0;
  m_MessageHandler.sendInfoMessage("Computing Planar Moment Rows");
  m_Throttle.reset(yPoints, "Computing Planar Moment Rows");
  for(size_t yPoint = 0; yPoint < yPoints; yPoint++)
  {
    m_Throttle.updateCount(yPoint);
    if(m_ShouldCancel)
    {
      return {};
    }

    yStride = yPoint * xPoints;
    if(Result<> ioResult = featureIdsStore.copyIntoBuffer(yStride, nonstd::span<int32>(featureIdsRow.data(), xPoints)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
    for(size_t xPoint = 0; xPoint < xPoints; xPoint++)
    {
      int32_t gnum = featureIdsRow[xPoint];
      std::array<usize, 3> point = {0, 0, 0};
      point[axes[0]] = xPoint;
      point[axes[1]] = yPoint;
      const auto center = imageGeom.getCoordsf(point[0], point[1], point[2]);
      const float32 x = center[axes[0]] * static_cast<float32>(m_ScaleFactor);
      const float32 y = center[axes[1]] * static_cast<float32>(m_ScaleFactor);
      float x1 = x + (modXRes / 4.0f);
      float x2 = x - (modXRes / 4.0f);
      float y1 = y + (modYRes / 4.0f);
      float y2 = y - (modYRes / 4.0f);
      float xdist1 = (x1 - (localCentroids[static_cast<usize>(gnum) * 3 + axes[0]] * static_cast<float>(m_ScaleFactor)));
      float ydist1 = (y1 - (localCentroids[static_cast<usize>(gnum) * 3 + axes[1]] * static_cast<float>(m_ScaleFactor)));
      float xdist2 = (x1 - (localCentroids[static_cast<usize>(gnum) * 3 + axes[0]] * static_cast<float>(m_ScaleFactor)));
      float ydist2 = (y2 - (localCentroids[static_cast<usize>(gnum) * 3 + axes[1]] * static_cast<float>(m_ScaleFactor)));
      float xdist3 = (x2 - (localCentroids[static_cast<usize>(gnum) * 3 + axes[0]] * static_cast<float>(m_ScaleFactor)));
      float ydist3 = (y1 - (localCentroids[static_cast<usize>(gnum) * 3 + axes[1]] * static_cast<float>(m_ScaleFactor)));
      float xdist4 = (x2 - (localCentroids[static_cast<usize>(gnum) * 3 + axes[0]] * static_cast<float>(m_ScaleFactor)));
      float ydist4 = (y2 - (localCentroids[static_cast<usize>(gnum) * 3 + axes[1]] * static_cast<float>(m_ScaleFactor)));
      xx = ((ydist1) * (ydist1)) + ((ydist2) * (ydist2)) + ((ydist3) * (ydist3)) + ((ydist4) * (ydist4));
      yy = ((xdist1) * (xdist1)) + ((xdist2) * (xdist2)) + ((xdist3) * (xdist3)) + ((xdist4) * (xdist4));
      xy = ((xdist1) * (ydist1)) + ((xdist2) * (ydist2)) + ((xdist3) * (ydist3)) + ((xdist4) * (ydist4));
      m_FeatureMoments[gnum * 6 + 0] = m_FeatureMoments[gnum * 6 + 0] + xx;
      m_FeatureMoments[gnum * 6 + 1] = m_FeatureMoments[gnum * 6 + 1] + yy;
      m_FeatureMoments[gnum * 6 + 2] = m_FeatureMoments[gnum * 6 + 2] + xy;
      featureVoxelCounts[gnum] += 1.0f;
    }
  }
  m_Throttle.updateCount(yPoints);

  // The feature loop rescales raw counts to physical area.
  for(size_t featureId = 0; featureId < numfeatures; featureId++)
  {
    volumes[featureId] = featureVoxelCounts[featureId];
  }

  double konst1 = static_cast<double>((modXRes / 2.0f) * (modYRes / 2.0f));
  double konst2 = static_cast<double>(spacing[axes[0]] * spacing[axes[1]]);
  m_MessageHandler.sendInfoMessage("Computing Planar Feature Moments");
  m_Throttle.reset(numfeatures > 0 ? numfeatures - 1 : 0, "Computing Planar Feature Moments");
  for(size_t featureId = 1; featureId < numfeatures; featureId++)
  {
    m_Throttle.updateCount(featureId - 1);
    if(m_ShouldCancel)
    {
      return {};
    }

    // Eq. 12 Moment matrix. Omega 2
    // Eq. 11 Omega 2
    // E1. 13 Omega 1
    // xx = u20 =
    volumes[featureId] = static_cast<float>(volumes[featureId] * konst2);                // Area
    m_FeatureMoments[featureId * 6 + 0] = m_FeatureMoments[featureId * 6 + 0] * konst1;  // u20
    m_FeatureMoments[featureId * 6 + 1] = m_FeatureMoments[featureId * 6 + 1] * konst1;  // u02
    m_FeatureMoments[featureId * 6 + 2] = -m_FeatureMoments[featureId * 6 + 2] * konst1; // u11
  }
  m_Throttle.updateCount(numfeatures > 0 ? numfeatures - 1 : 0);

  return {};
}

// -----------------------------------------------------------------------------
void ComputeShapes::findAxes()
{
  auto& axisLengths = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->axis_lengths_array_path);
  auto& aspectRatios = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->aspect_ratios_array_path);

  const auto& centroids = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->centroids_array_path);

  size_t numfeatures = RequireTupleCount(centroids.getNumberOfTuples());
  constexpr double k_Multiplier = 1.0 / (4.0 * std::numbers::pi);
  m_MessageHandler.sendInfoMessage("Computing Feature Axes");
  m_Throttle.reset(numfeatures > 0 ? numfeatures - 1 : 0, "Computing Feature Axes");
  for(size_t featureId = 1; featureId < numfeatures; featureId++)
  {
    m_Throttle.updateCount(featureId - 1);
    if(m_ShouldCancel)
    {
      return;
    }

    double r1 = m_FeatureEigenVals[3 * featureId];
    double r2 = m_FeatureEigenVals[3 * featureId + 1];
    double r3 = m_FeatureEigenVals[3 * featureId + 2];

    // Adjust to ABC of ellipsoid volume
    double i1 = (15.0 * r1) * k_Multiplier;
    double i2 = (15.0 * r2) * k_Multiplier;
    double i3 = (15.0 * r3) * k_Multiplier;
    double axisTermA = (i1 + i2 - i3) * 0.5;
    double axisTermB = (i1 + i3 - i2) * 0.5;
    double axisTermC = (i2 + i3 - i1) * 0.5;
    double a = (axisTermA * axisTermA * axisTermA * axisTermA) / (axisTermB * axisTermC);
    a = std::pow(a, 0.1);
    double b = axisTermB / axisTermA;
    b = std::sqrt(b) * a;
    double c = axisTermA / (a * a * a * b);

    axisLengths[3 * featureId] = static_cast<float>(a / m_ScaleFactor);
    axisLengths[3 * featureId + 1] = static_cast<float>(b / m_ScaleFactor);
    axisLengths[3 * featureId + 2] = static_cast<float>(c / m_ScaleFactor);
    double bovera = b / a;
    double covera = c / a;
    if(axisTermA == 0.0 || axisTermB == 0.0 || axisTermC == 0.0)
    {
      bovera = 0.0f;
      covera = 0.0f;
    }
    aspectRatios[2 * featureId] = static_cast<float32>(bovera);
    aspectRatios[2 * featureId + 1] = static_cast<float32>(covera);
  }
  m_Throttle.updateCount(numfeatures > 0 ? numfeatures - 1 : 0);
}

// -----------------------------------------------------------------------------
void ComputeShapes::findAxes2D()
{
  auto& volumes = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->volumes_array_path);
  auto& axisLengths = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->axis_lengths_array_path);
  auto& aspectRatios = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->aspect_ratios_array_path);

  const auto& centroids = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->centroids_array_path);

  double ixx = 0.0;
  double iyy = 0.0;
  double ixy = 0.0;

  size_t numfeatures = RequireTupleCount(centroids.getNumberOfTuples());
  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);

  const auto axes = ActivePlanarAxes(imageGeom);
  const auto spacing = imageGeom.getSpacing();

  double preterm = 4.0 / std::numbers::pi;
  preterm = std::pow(preterm, 0.25);

  m_MessageHandler.sendInfoMessage("Computing Planar Feature Axes");
  m_Throttle.reset(numfeatures > 0 ? numfeatures - 1 : 0, "Computing Planar Feature Axes");
  for(size_t i = 1; i < numfeatures; i++)
  {
    m_Throttle.updateCount(i - 1);
    if(m_ShouldCancel)
    {
      return;
    }

    ixx = m_FeatureMoments[i * 6 + 0];
    iyy = m_FeatureMoments[i * 6 + 1];
    ixy = m_FeatureMoments[i * 6 + 2];
    double r1 = (ixx + iyy) / 2.0 + std::sqrt(((ixx + iyy) * (ixx + iyy)) / 4.0 - (ixx * iyy - ixy * ixy));
    double r2 = (ixx + iyy) / 2.0 - std::sqrt(((ixx + iyy) * (ixx + iyy)) / 4.0 - (ixx * iyy - ixy * ixy));
    if(r2 <= 0)
    {
      float tempScale1 = 1.0f;
      float tempScale2 = 1.0f;
      if(ixx >= iyy)
      {
        tempScale1 = spacing[axes[0]];
        tempScale2 = spacing[axes[1]];
      }
      if(ixx < iyy)
      {
        tempScale1 = spacing[axes[1]];
        tempScale2 = spacing[axes[0]];
      }
      axisLengths[3 * i] = volumes[i] / tempScale1;
      axisLengths[3 * i + 1] = volumes[i] / tempScale2;
      aspectRatios[2 * i] = tempScale2 / tempScale1;
      aspectRatios[2 * i + 1] = 0.0f;
      continue;
    }

    double postterm1 = r1 * r1 * r1 / r2;
    double postterm2 = r2 * r2 * r2 / r1;
    postterm1 = std::pow(postterm1, 0.125f);
    postterm2 = std::pow(postterm2, 0.125f);
    r1 = preterm * postterm1;
    r2 = preterm * postterm2;
    axisLengths[3 * i] = static_cast<float>(r1 / m_ScaleFactor);
    axisLengths[3 * i + 1] = static_cast<float>(r2 / m_ScaleFactor);
    aspectRatios[2 * i] = static_cast<float>(r2 / r1);
    aspectRatios[2 * i + 1] = 0.0f;
  }
  m_Throttle.updateCount(numfeatures > 0 ? numfeatures - 1 : 0);
}

// -----------------------------------------------------------------------------
void ComputeShapes::findAxisEulers()
{
  const auto& centroids = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->centroids_array_path);
  auto& axisEulerAngles = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->axis_euler_angles_array_path);

  size_t numfeatures = RequireTupleCount(centroids.getNumberOfTuples());
  m_MessageHandler.sendInfoMessage("Computing Feature Axis Orientations");
  m_Throttle.reset(numfeatures > 0 ? numfeatures - 1 : 0, "Computing Feature Axis Orientations");
  for(size_t featureId = 1; featureId < numfeatures; featureId++)
  {
    m_Throttle.updateCount(featureId - 1);
    if(m_ShouldCancel)
    {
      return;
    }

    // Each row contains one principal axis, ordered by increasing inertia.
    const usize idx = featureId * 9;
    orientation_utilities::Matrix3dRType frame;
    frame << m_EFVec[idx + 0], m_EFVec[idx + 3], m_EFVec[idx + 6], m_EFVec[idx + 1], m_EFVec[idx + 4], m_EFVec[idx + 7], m_EFVec[idx + 2], m_EFVec[idx + 5], m_EFVec[idx + 8];
    const auto eu = orientation_utilities::PrincipalAxisFrameToEuler(frame);

    axisEulerAngles[3 * featureId] = static_cast<float32>(eu[0]);
    axisEulerAngles[3 * featureId + 1] = static_cast<float32>(eu[1]);
    axisEulerAngles[3 * featureId + 2] = static_cast<float32>(eu[2]);
  }
  m_Throttle.updateCount(numfeatures > 0 ? numfeatures - 1 : 0);
}

// -----------------------------------------------------------------------------
void ComputeShapes::findAxisEulers2D()
{
  const auto& centroids = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->centroids_array_path);
  auto& axisEulerAngles = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->axis_euler_angles_array_path);

  size_t numfeatures = RequireTupleCount(centroids.getNumberOfTuples());

  m_MessageHandler.sendInfoMessage("Computing Planar Feature Axis Orientations");
  m_Throttle.reset(numfeatures > 0 ? numfeatures - 1 : 0, "Computing Planar Feature Axis Orientations");
  for(size_t featureId = 1; featureId < numfeatures; featureId++)
  {
    m_Throttle.updateCount(featureId - 1);
    if(m_ShouldCancel)
    {
      return;
    }

    double ixx = m_FeatureMoments[featureId * 6 + 0];
    double iyy = m_FeatureMoments[featureId * 6 + 1];
    double ixy = m_FeatureMoments[featureId * 6 + 2];
    if(ixy == 0)
    {
      if(ixx > iyy)
      {
        axisEulerAngles[3 * featureId] = nx::core::numbers::k_Pi / 2.0F;
        axisEulerAngles[3 * featureId + 1] = 0.0f;
        axisEulerAngles[3 * featureId + 2] = 0.0f;
        continue;
      }
      if(iyy >= ixx)
      {
        axisEulerAngles[3 * featureId] = 0.0f;
        axisEulerAngles[3 * featureId + 1] = 0.0f;
        axisEulerAngles[3 * featureId + 2] = 0.0f;
        continue;
      }
    }
    double i1 = (ixx + iyy) / 2.0 + std::sqrt(((ixx + iyy) * (ixx + iyy)) / 4.0 + (ixy * ixy - ixx * iyy));
    double n1x = (ixx - i1) / ixy;
    double n1y = 1.0;
    double norm1 = sqrt((n1x * n1x + n1y * n1y));
    n1x = n1x / norm1;
    double cosine1 = n1x;
    double ea1 = acos(cosine1);
    if(ea1 > nx::core::numbers::k_Pi)
    {
      ea1 = ea1 - nx::core::numbers::k_Pi;
    }
    axisEulerAngles[3 * featureId] = static_cast<float>(ea1);
    axisEulerAngles[3 * featureId + 1] = 0.0f;
    axisEulerAngles[3 * featureId + 2] = 0.0f;
  }
  m_Throttle.updateCount(numfeatures > 0 ? numfeatures - 1 : 0);
}
