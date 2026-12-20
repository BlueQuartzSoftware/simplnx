#include "ComputeGBCDMetricBased.hpp"

#include "OrientationAnalysis/utilities/OrientationUtilities.hpp"

#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <EbsdLib/LaueOps/LaueOps.h>

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <utility>

#ifdef SIMPLNX_ENABLE_MULTICORE
#include <tbb/concurrent_vector.h>
#endif

using namespace nx::core;
using namespace nx::core::orientation_utilities;
namespace fs = std::filesystem;
using LaueOpsShPtrType = std::shared_ptr<ebsdlib::LaueOps>;
using LaueOpsContainerType = std::vector<LaueOpsShPtrType>;

namespace
{
constexpr float64 k_BallVolumesM3M[ComputeGBCDMetricBased::k_NumberResolutionChoices] = {0.0000641361, 0.000139158, 0.000287439, 0.00038019, 0.000484151, 0.000747069, 0.00145491};
}

namespace gbcd_metric_based
{
/**
 * @struct TriAreaAndNormals
 * @brief Stores one triangle area and its grain normals.
 */
struct TriAreaAndNormals
{
  TriAreaAndNormals(float64 triArea, float64 n1x, float64 n1y, float64 n1z, float64 n2x, float64 n2y, float64 n2z)
  : area(triArea)
  , normal_grain1_x(n1x)
  , normal_grain1_y(n1y)
  , normal_grain1_z(n1z)
  , normal_grain2_x(n2x)
  , normal_grain2_y(n2y)
  , normal_grain2_z(n2z)
  {
  }
  TriAreaAndNormals() = default;

  float64 area = 0.0;
  float64 normal_grain1_x = 0.0;
  float64 normal_grain1_y = 0.0;
  float64 normal_grain1_z = 0.0;
  float64 normal_grain2_x = 0.0;
  float64 normal_grain2_y = 0.0;
  float64 normal_grain2_z = 0.0;
};

/**
 * @class TrianglesSelector
 * @brief Selects triangles for metric-based GBCD calculation.
 *
 * Feature Euler angles and phases are local caches. The worker reads triangle
 * arrays through specialized resident access. This does not establish generic
 * DataArray or DataStore thread safety.
 */
class TrianglesSelector
{
public:
  TrianglesSelector(bool excludeTripleLines, const IGeometry::SharedFaceListType& triangles, const Int8ArrayType& nodeTypes,
#ifdef SIMPLNX_ENABLE_MULTICORE
                    tbb::concurrent_vector<TriAreaAndNormals>& selectedTriangles,
#else
                    std::vector<TriAreaAndNormals>& selectedTriangles,
#endif
                    float64 misResolution, int32 phaseOfInterest, const Matrix3dRType& gFixedT, uint32 crystalStruct, const float32* eulerCache, const int32* phasesCache,
                    const Int32ArrayType& faceLabels, const Float64ArrayType& faceNormals, const Float64ArrayType& faceAreas)
  : m_ExcludeTripleLines(excludeTripleLines)
  , m_Triangles(triangles)
  , m_NodeTypes(nodeTypes)
  , m_SelectedTriangles(selectedTriangles)
  , m_MisResolution(misResolution)
  , m_PhaseOfInterest(phaseOfInterest)
  , m_GFixedT(gFixedT)
  , m_OrientationOps(ebsdlib::LaueOps::GetAllOrientationOps())
  , m_Crystal(crystalStruct)
  , m_NSym(static_cast<int32>(m_OrientationOps[m_Crystal]->getNumSymOps()))
  , m_EulerCache(eulerCache)
  , m_PhasesCache(phasesCache)
  , m_FaceLabels(faceLabels)
  , m_FaceNormals(faceNormals)
  , m_FaceAreas(faceAreas)
  {
  }

  void select(usize start, usize end) const
  {
    Eigen::Vector3d g1ea = {0.0, 0.0, 0.0};
    Eigen::Vector3d g2ea = {0.0, 0.0, 0.0};
    Matrix3dRType g1s;
    g1s.fill(0.0);
    Matrix3dRType g2s;
    g2s.fill(0.0);
    Matrix3dRType dg;
    dg.fill(0.0);
    Matrix3dRType dgT;
    dgT.fill(0.0);
    Matrix3dRType diffFromFixed;
    diffFromFixed.fill(0.0);

    Eigen::Vector3d normalLab = {0.0, 0.0, 0.0};
    Eigen::Vector3d normalGrain1 = {0.0, 0.0, 0.0};
    Eigen::Vector3d normalGrain2 = {0.0, 0.0, 0.0};

    std::set<usize> uniqueTri;

    for(usize triIdx = start; triIdx < end; triIdx++)
    {
      const int32 feature1 = m_FaceLabels[2 * triIdx];
      const int32 feature2 = m_FaceLabels[2 * triIdx + 1];

      if(feature1 < 1 || feature2 < 1)
      {
        continue;
      }
      if(m_PhasesCache[feature1] != m_PhasesCache[feature2])
      {
        continue;
      }
      if(m_PhasesCache[feature1] != m_PhaseOfInterest || m_PhasesCache[feature2] != m_PhaseOfInterest)
      {
        continue;
      }

      if(m_ExcludeTripleLines)
      {
        if(m_NodeTypes[m_Triangles[triIdx * 3]] != 2 || m_NodeTypes[m_Triangles[triIdx * 3 + 1]] != 2 || m_NodeTypes[m_Triangles[triIdx * 3 + 2]] != 2)
        {
          continue;
        }
      }

      normalLab[0] = (m_FaceNormals[3 * triIdx]);
      normalLab[1] = (m_FaceNormals[3 * triIdx + 1]);
      normalLab[2] = (m_FaceNormals[3 * triIdx + 2]);

      for(int whichEa = 0; whichEa < 3; whichEa++)
      {
        g1ea[whichEa] = m_EulerCache[3 * feature1 + whichEa];
        g2ea[whichEa] = m_EulerCache[3 * feature2 + whichEa];
      }

      auto oMatrix1 = ebsdlib::EulerDType(g1ea[0], g1ea[1], g1ea[2]).toOrientationMatrix();
      auto oMatrix2 = ebsdlib::EulerDType(g2ea[0], g2ea[1], g2ea[2]).toOrientationMatrix();

      for(int j = 0; j < m_NSym; j++)
      {
        // rotate g1 by symOp
        g1s = m_OrientationOps[m_Crystal]->getMatSymOpD(j).toEigenMatrix() * oMatrix1.toEigenGMatrix();
        // get the crystal directions along the triangle normals
        normalGrain1 = g1s * normalLab;

        for(int k = 0; k < m_NSym; k++)
        {
          // calculate the symmetric mis orientation
          // rotate g2 by symOp
          g2s = m_OrientationOps[m_Crystal]->getMatSymOpD(k).toEigenMatrix() * oMatrix2.toEigenGMatrix();
          // transpose rotated g2
          // calculate delta g
          dg = g1s * g2s.transpose(); // dg -- the mis orientation between adjacent grains
          dgT = dg.transpose();

          for(int32 transpose = 0; transpose <= 1; transpose++)
          {
            // check if dg is close to gFix
            if(transpose == 0)
            {
              diffFromFixed = dg * m_GFixedT;
            }
            else
            {
              diffFromFixed = dgT * m_GFixedT;
            }

            const float64 diffAngle = std::acos((diffFromFixed(0, 0) + diffFromFixed(1, 1) + diffFromFixed(2, 2) - 1.0f) * 0.5f);

            if(diffAngle < m_MisResolution)
            {
              normalGrain2 = dgT * normalGrain1; // minus sign before normal_grain2 will be added later

              if(transpose == 0)
              {
                m_SelectedTriangles.push_back(TriAreaAndNormals(m_FaceAreas[triIdx], normalGrain1[0], normalGrain1[1], normalGrain1[2], -normalGrain2[0], -normalGrain2[1], -normalGrain2[2]));
              }
              else
              {
                m_SelectedTriangles.push_back(TriAreaAndNormals(m_FaceAreas[triIdx], -normalGrain2[0], -normalGrain2[1], -normalGrain2[2], normalGrain1[0], normalGrain1[1], normalGrain1[2]));
              }
              uniqueTri.insert(triIdx);
            }
          }
        }
      }
    }
  }

  void operator()(const Range& range) const
  {
    select(range.min(), range.max());
  }

private:
  bool m_ExcludeTripleLines;
  const IGeometry::SharedFaceListType& m_Triangles;
  const Int8ArrayType& m_NodeTypes;

#ifdef SIMPLNX_ENABLE_MULTICORE
  tbb::concurrent_vector<TriAreaAndNormals>& m_SelectedTriangles;
#else
  std::vector<TriAreaAndNormals>& m_SelectedTriangles;
#endif
  float64 m_MisResolution;
  int32 m_PhaseOfInterest;
  const Matrix3dRType& m_GFixedT;

  LaueOpsContainerType m_OrientationOps;
  uint32 m_Crystal;
  int32 m_NSym;

  const float32* m_EulerCache;
  const int32* m_PhasesCache;
  const Int32ArrayType& m_FaceLabels;
  const Float64ArrayType& m_FaceNormals;
  const Float64ArrayType& m_FaceAreas;
};

/**
 * @class ProbeDistribution
 * @brief Calculates metric-based GBCD values at sample points.
 */
class ProbeDistribution
{
public:
  ProbeDistribution(std::vector<float64>& distributionValues, std::vector<float64>& errorValues, const std::vector<float64>& samplePtsX, const std::vector<float64>& samplePtsY,
                    const std::vector<float64>& samplePtsZ,
#ifdef SIMPLNX_ENABLE_MULTICORE
                    const tbb::concurrent_vector<TriAreaAndNormals>& selectedTriangles,
#else
                    const std::vector<TriAreaAndNormals>& selectedTriangles,
#endif
                    float64 planeResolutionSq, float64 totalFaceArea, int32 numDistinctGBs, float64 ballVolume, Matrix3dRType gFixedT)
  : m_DistributionValues(distributionValues)
  , m_ErrorValues(errorValues)
  , m_SamplePtsX(samplePtsX)
  , m_SamplePtsY(samplePtsY)
  , m_SamplePtsZ(samplePtsZ)
  , m_SelectedTriangles(selectedTriangles)
  , m_PlaneResolutionSq(planeResolutionSq)
  , m_TotalFaceArea(totalFaceArea)
  , m_NumDistinctGBs(numDistinctGBs)
  , m_BallVolume(ballVolume)
  , m_GFixedT(std::move(gFixedT))
  {
  }

  void probe(usize start, usize end) const
  {

    for(usize ptIdx = start; ptIdx < end; ptIdx++)
    {
      Eigen::Vector3d fixedNormal1 = {m_SamplePtsX.at(ptIdx), m_SamplePtsY.at(ptIdx), m_SamplePtsZ.at(ptIdx)};
      Eigen::Vector3d fixedNormal2 = m_GFixedT * fixedNormal1;

      for(const auto& selectedTriangle : m_SelectedTriangles)
      {
        for(int32 inversion = 0; inversion <= 1; inversion++)
        {
          float64 sign = 1.0f;
          if(inversion == 1)
          {
            sign = -1.0f;
          }

          const float64 theta1 =
              std::acos(sign * (selectedTriangle.normal_grain1_x * fixedNormal1[0] + selectedTriangle.normal_grain1_y * fixedNormal1[1] + selectedTriangle.normal_grain1_z * fixedNormal1[2]));
          const float64 theta2 =
              std::acos(-sign * (selectedTriangle.normal_grain2_x * fixedNormal2[0] + selectedTriangle.normal_grain2_y * fixedNormal2[1] + selectedTriangle.normal_grain2_z * fixedNormal2[2]));
          const float64 distSq = 0.5f * (theta1 * theta1 + theta2 * theta2);

          if(distSq < m_PlaneResolutionSq)
          {
            m_DistributionValues[ptIdx] += selectedTriangle.area;
          }
        }
      }
      m_ErrorValues[ptIdx] = sqrt(m_DistributionValues[ptIdx] / m_TotalFaceArea / static_cast<float64>(m_NumDistinctGBs)) / m_BallVolume;

      m_DistributionValues[ptIdx] /= m_TotalFaceArea;
      m_DistributionValues[ptIdx] /= m_BallVolume;
    }
  }

  void operator()(const Range& range) const
  {
    probe(range.min(), range.max());
  }

private:
  std::vector<float64>& m_DistributionValues;
  std::vector<float64>& m_ErrorValues;
  std::vector<float64> m_SamplePtsX;
  std::vector<float64> m_SamplePtsY;
  std::vector<float64> m_SamplePtsZ;
#ifdef SIMPLNX_ENABLE_MULTICORE
  const tbb::concurrent_vector<TriAreaAndNormals>& m_SelectedTriangles;
#else
  const std::vector<TriAreaAndNormals>& m_SelectedTriangles;
#endif
  float64 m_PlaneResolutionSq;
  float64 m_TotalFaceArea;
  int32 m_NumDistinctGBs;
  float64 m_BallVolume;
  Matrix3dRType m_GFixedT;
};

} // namespace gbcd_metric_based

ComputeGBCDMetricBased::ComputeGBCDMetricBased(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                               ComputeGBCDMetricBasedInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& ComputeGBCDMetricBased::getCancel()
{
  return m_ShouldCancel;
}

Result<> ComputeGBCDMetricBased::ValidateMisorientationRotation(const std::vector<float32>& misorientationRotation)
{
  const float32 angle = misorientationRotation[3];
  if(angle <= 0.0f || angle > 180.0f)
  {
    return MakeErrorResult(k_InvalidMisorientationAngleError, fmt::format("The misorientation angle ({}) should be in the range (0, 180] degrees", angle));
  }
  if(!orientation_utilities::NormalizeDirection(misorientationRotation[0], misorientationRotation[1], misorientationRotation[2]).has_value())
  {
    return MakeErrorResult(k_InvalidMisorientationAxisError,
                           fmt::format("The axis of the Fixed Misorientation is [{}, {}, {}]. The axis needs a length greater than 0. Enter an axis such as [1, 1, 1].", misorientationRotation[0],
                                       misorientationRotation[1], misorientationRotation[2]));
  }
  return {};
}

Result<> ComputeGBCDMetricBased::operator()()
{
  // Nonnegative Face Labels and Feature Face Labels index the Feature-level arrays, which preflight requires to have
  // equal tuple counts. Check them before any output file is created.
  for(const DataPath& labelsPath : {m_InputValues->surface_mesh_face_labels_array_path, m_InputValues->surface_mesh_feature_face_labels_array_path})
  {
    Result<> validateResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->feature_phases_array_path, m_DataStructure.getDataRefAs<Int32ArrayType>(labelsPath),
                                                                                 true, m_MessageHandler, &m_ShouldCancel);
    if(validateResult.invalid())
    {
      return validateResult;
    }
    if(m_ShouldCancel)
    {
      return {};
    }
  }

  // GMT scripts require the _1 filename suffix.
  fs::path distributionOutput = m_InputValues->dist_output_file;
  std::string distFName = m_InputValues->dist_output_file.stem().string();
  if(!distFName.empty() && !string_utilities::EndsWith(distFName, "_1"))
  {
    distFName = distFName + "_1.dat";
    distributionOutput = fs::path(m_InputValues->dist_output_file.parent_path() / distFName);
  }

  fs::path errorOutput = m_InputValues->err_output_file;
  std::string errFName = m_InputValues->err_output_file.stem().string();
  if(!errFName.empty() && !string_utilities::EndsWith(errFName, "_1"))
  {
    errFName = errFName + "_1.dat";
    errorOutput = fs::path(m_InputValues->err_output_file.parent_path() / errFName);
  }

  // Create requested output directories before opening files.
  Result<> createDirectoriesResult = CreateOutputDirectories(distributionOutput.parent_path());
  if(createDirectoriesResult.invalid())
  {
    return createDirectoriesResult;
  }
  createDirectoriesResult = CreateOutputDirectories(errorOutput.parent_path());
  if(createDirectoriesResult.invalid())
  {
    return createDirectoriesResult;
  }

  // -------------------- set resolutions and 'ball volumes' based on user's selection -------------
  float64 misResolution = k_ResolutionChoices[m_InputValues->chosen_limit_dists][0];
  float64 planeResolution = k_ResolutionChoices[m_InputValues->chosen_limit_dists][1];

  misResolution *= nx::core::constants::k_PiOver180D;
  planeResolution *= nx::core::constants::k_PiOver180D;
  const float64 planeResolutionSq = planeResolution * planeResolution;

  const auto& crystalStructuresArrayRef = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
  auto& eulerAngles = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->feature_euler_angles_array_path);
  const auto& featurePhasesArrayRef = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_phases_array_path);
  auto& faceLabels = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->surface_mesh_face_labels_array_path);
  auto& faceNormals = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->surface_mesh_face_normals_array_path);
  auto& faceAreas = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->surface_mesh_face_areas_array_path);
  auto& featureFaceLabels = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->surface_mesh_feature_face_labels_array_path);
  auto& nodeTypes = m_DataStructure.getDataRefAs<Int8ArrayType>(m_InputValues->node_types_array_path);

  auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry_path);
  const IGeometry::SharedFaceListType& triangles = triangleGeom.getFacesRef();

  // Bulk-read feature-level arrays (Euler angles, phases) into local vectors.
  // The parallel TrianglesSelector accesses these randomly by feature ID from
  // triangle face labels — leaving them in OOC DataStores would cause thrashing.
  const usize numEulerElements = eulerAngles.getSize();
  std::vector<float32> eulerCache(numEulerElements);
  if(Result<> ioResult = eulerAngles.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(eulerCache.data(), numEulerElements)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  const usize numPhaseElements = featurePhasesArrayRef.getSize();
  std::vector<int32> phasesCache(numPhaseElements);
  if(Result<> ioResult = featurePhasesArrayRef.getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(phasesCache.data(), numPhaseElements)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  // Bulk-read ensemble-level crystal structures (tiny, typically < 10 entries)
  const usize numCrystalStructures = crystalStructuresArrayRef.getSize();
  std::vector<uint32> crystalStructuresCache(numCrystalStructures);
  if(Result<> ioResult = crystalStructuresArrayRef.getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint32>(crystalStructuresCache.data(), numCrystalStructures)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  // Bulk-read feature-face labels for the distinct boundary count loop below.
  // This is O(feature_faces) which is much smaller than O(mesh_triangles).
  const usize numFeatureFaceElements = featureFaceLabels.getSize();
  std::vector<int32> featureFaceLabelsCache(numFeatureFaceElements);
  if(Result<> ioResult = featureFaceLabels.getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(featureFaceLabelsCache.data(), numFeatureFaceElements)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  // ------------------- before computing the distribution, we must find normalization factors -----
  float64 ballVolume = k_BallVolumesM3M[m_InputValues->chosen_limit_dists];
  const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();
  const uint32 currentLaueIndex = crystalStructuresCache[m_InputValues->phase_of_interest];
  if(currentLaueIndex >= orientationOps.size())
  {
    return MakeErrorResult(-7240,
                           fmt::format("Crystal Structures array '{}' has value {} at Phase index {}, but only {} Laue operations are available. Valid Laue indices are in [0, {}).",
                                       m_InputValues->crystal_structures_array_path.toString(), currentLaueIndex, m_InputValues->phase_of_interest, orientationOps.size(), orientationOps.size()));
  }
  {
    const int32 nSym = static_cast<int32>(orientationOps[currentLaueIndex]->getNumSymOps());

    if(currentLaueIndex != 1)
    {
      auto symFactor = static_cast<float64>(nSym) / 24.0;
      symFactor *= symFactor;
      ballVolume *= symFactor;
    }
  }

  // ------------------------------ generation of sampling points ----------------------------------
  m_MessageHandler.sendInfoMessage("Generating sampling points");

  // generate "Golden Section Spiral", see http://www.softimageblog.com/archives/115
  const int32 numSamplePtsWholeSphere = 2 * m_InputValues->num_sampl_pts; // here we generate points on the whole sphere
  std::vector<float64> samplePtsX(0);
  std::vector<float64> samplePtsY(0);
  std::vector<float64> samplePtsZ(0);

  const float64 off = 2.0 / static_cast<float64>(numSamplePtsWholeSphere);
  const float64 kConst1 = constants::k_PiD * (3.0 - std::sqrt(5.0));
  for(int32 ptIdxWholeSph = 0; ptIdxWholeSph < numSamplePtsWholeSphere; ptIdxWholeSph++)
  {
    if(getCancel())
    {
      return {};
    }

    const float64 y = (static_cast<float64>(ptIdxWholeSph) * off) - 1.0 + (0.5 * off);
    const float64 r = std::sqrt(std::fmax(1.0 - y * y, 0.0));
    const float64 phi = static_cast<float64>(ptIdxWholeSph) * kConst1;

    const float64 z = std::sin(phi) * r;

    if(z > 0.0)
    {
      samplePtsX.push_back(std::cos(phi) * r);
      samplePtsY.push_back(y);
      samplePtsZ.push_back(z);
    }
  }

  // Add points at the equator for better performance of some plotting tools.
  // Count whole steps with a small tolerance and clamp to 2 pi, so 360 degrees is sampled when the plane resolution
  // divides it: in radians the quotient can fall a few ulps short of a whole number (360 / 3 gives 119.99999999999999).
  constexpr float64 k_StepCountTolerance = 1.0e-9;
  const auto numSteps = static_cast<usize>(std::floor((constants::k_2PiD / planeResolution) + k_StepCountTolerance));
  for(usize i = 0; i <= numSteps; ++i)
  {
    const float64 phi = std::min(static_cast<float64>(i) * planeResolution, constants::k_2PiD);
    samplePtsX.push_back(std::cos(phi));
    samplePtsY.push_back(std::sin(phi));
    samplePtsZ.push_back(0.0);
  }

  // Convert axis angle to matrix representation of mis orientation
  auto gFixedAngle = m_InputValues->misorientation_rotation[3] * nx::core::constants::k_PiOver180D;
  const std::optional<std::array<float64, 3>> normalizedAxis =
      orientation_utilities::NormalizeDirection(m_InputValues->misorientation_rotation[0], m_InputValues->misorientation_rotation[1], m_InputValues->misorientation_rotation[2]);
  if(!normalizedAxis.has_value())
  {
    // Preflight already rejects this axis. Return the same error in case execute runs without it.
    return ValidateMisorientationRotation(m_InputValues->misorientation_rotation);
  }
  const std::array<float64, 3>& gFixedAxis = *normalizedAxis;
  auto oMatrix = ebsdlib::AxisAngleDType(gFixedAxis[0], gFixedAxis[1], gFixedAxis[2], gFixedAngle).toOrientationMatrix();
  const Matrix3dRType gFixedT = oMatrix.transpose().toEigenGMatrix();

  auto numMeshTrianglesResult = ResolveTupleCount(faceAreas.getNumberOfTuples(), faceAreas.getName());
  if(numMeshTrianglesResult.invalid())
  {
    return ConvertResult(std::move(numMeshTrianglesResult));
  }
  const usize numMeshTriangles = numMeshTrianglesResult.value();

// ---------  find triangles (and equivalent crystallographic parameters) with +- the fixed mis orientation ---------
#ifdef SIMPLNX_ENABLE_MULTICORE
  tbb::concurrent_vector<gbcd_metric_based::TriAreaAndNormals> selectedTriangles(0);
#else
  std::vector<gbcd_metric_based::TriAreaAndNormals> selectedTriangles(0);
#endif

  usize triChunkSize = 50000;
  triChunkSize = std::min(numMeshTriangles, triChunkSize);

  // Accumulate totalFaceArea by re-checking geometric filter conditions per
  // chunk, rather than storing an O(n) triIncluded mask. This trades a small
  // amount of redundant computation for eliminating a large boolean array
  // that would also need OOC-safe access patterns.
  float64 totalFaceArea = 0.0;

  ThrottledMessageHandler progressThrottle(m_MessageHandler);
  m_MessageHandler.sendInfoMessage("Selecting Triangles with the Specified Misorientation");
  progressThrottle.reset(numMeshTriangles, "Selecting Triangles with the Specified Misorientation");

  for(usize i = 0; i < numMeshTriangles; i += triChunkSize)
  {
    if(getCancel())
    {
      return {};
    }
    usize currentChunkSize = triChunkSize;
    if(i + currentChunkSize >= numMeshTriangles)
    {
      currentChunkSize = numMeshTriangles - i;
    }

    ParallelDataAlgorithm dataAlg;
    dataAlg.setRange(i, i + currentChunkSize);
    dataAlg.setParallelizationEnabled(true);
    dataAlg.execute(gbcd_metric_based::TrianglesSelector(m_InputValues->exclude_triple_lines, triangles, nodeTypes, selectedTriangles, misResolution, m_InputValues->phase_of_interest, gFixedT,
                                                         currentLaueIndex, eulerCache.data(), phasesCache.data(), faceLabels, faceNormals, faceAreas));

    // Bulk-read this chunk's face labels and areas for totalFaceArea accumulation.
    // Re-applies the same geometric filter conditions that TrianglesSelector uses.
    {
      std::vector<int32> labelsBuf(currentChunkSize * 2);
      std::vector<float64> areasBuf(currentChunkSize);
      if(Result<> ioResult = faceLabels.getDataStoreRef().copyIntoBuffer(i * 2, nonstd::span<int32>(labelsBuf.data(), currentChunkSize * 2)); ioResult.invalid())
      {
        return ConvertResult(std::move(ioResult));
      }
      if(Result<> ioResult = faceAreas.getDataStoreRef().copyIntoBuffer(i, nonstd::span<float64>(areasBuf.data(), currentChunkSize)); ioResult.invalid())
      {
        return ConvertResult(std::move(ioResult));
      }

      for(usize j = 0; j < currentChunkSize; j++)
      {
        const int32 feature1 = labelsBuf[2 * j];
        const int32 feature2 = labelsBuf[2 * j + 1];
        if(feature1 < 1 || feature2 < 1)
        {
          continue;
        }
        if(phasesCache[feature1] != m_InputValues->phase_of_interest || phasesCache[feature2] != m_InputValues->phase_of_interest)
        {
          continue;
        }
        if(m_InputValues->exclude_triple_lines)
        {
          if(nodeTypes[triangles[(i + j) * 3]] != 2 || nodeTypes[triangles[(i + j) * 3 + 1]] != 2 || nodeTypes[triangles[(i + j) * 3 + 2]] != 2)
          {
            continue;
          }
        }
        totalFaceArea += areasBuf[j];
      }
    }
    progressThrottle.updatePercent(i + currentChunkSize);
  }

  // ------------------------  find the number of distinct boundaries ------------------------------
  int32 numDistinctGBs = 0;
  auto numFaceFeaturesResult = ResolveTupleCount(featureFaceLabels.getNumberOfTuples(), featureFaceLabels.getName());
  if(numFaceFeaturesResult.invalid())
  {
    return ConvertResult(std::move(numFaceFeaturesResult));
  }
  const usize numFaceFeatures = numFaceFeaturesResult.value();

  for(usize featureFaceIdx = 0; featureFaceIdx < numFaceFeatures; featureFaceIdx++)
  {
    if(getCancel())
    {
      return {};
    }

    const int32 feature1 = featureFaceLabelsCache[2 * featureFaceIdx];
    const int32 feature2 = featureFaceLabelsCache[2 * featureFaceIdx + 1];

    if(feature1 < 1 || feature2 < 1)
    {
      continue;
    }
    if(phasesCache[feature1] != phasesCache[feature2])
    {
      continue;
    }
    if(phasesCache[feature1] != m_InputValues->phase_of_interest || phasesCache[feature2] != m_InputValues->phase_of_interest)
    {
      continue;
    }

    numDistinctGBs++;
  }

  std::vector<float64> distributionValues(samplePtsX.size(), 0.0);
  std::vector<float64> errorValues(samplePtsX.size(), 0.0);

  usize pointsChunkSize = 100;
  pointsChunkSize = std::min(samplePtsX.size(), pointsChunkSize);

  m_MessageHandler.sendInfoMessage("Computing Distribution Values at the Section of Interest");
  progressThrottle.reset(samplePtsX.size(), "Computing Distribution Values at the Section of Interest");
  for(usize i = 0; i < samplePtsX.size(); i += pointsChunkSize)
  {
    if(getCancel())
    {
      return {};
    }
    if(i + pointsChunkSize >= samplePtsX.size())
    {
      pointsChunkSize = samplePtsX.size() - i;
    }

    ParallelDataAlgorithm dataAlg;
    dataAlg.setRange(i, i + pointsChunkSize);
    dataAlg.setParallelizationEnabled(true);
    dataAlg.execute(gbcd_metric_based::ProbeDistribution(distributionValues, errorValues, samplePtsX, samplePtsY, samplePtsZ, selectedTriangles, planeResolutionSq, totalFaceArea, numDistinctGBs,
                                                         ballVolume, gFixedT));
    progressThrottle.updateCount(i + pointsChunkSize);
  }

  // ------------------------------------------- writing the output --------------------------------

  std::ofstream distributionOutStream(distributionOutput, std::ios_base::out);
  if(!distributionOutStream.is_open())
  {
    return MakeErrorResult(-7237, fmt::format("Error creating GBCD Metric distribution output file {}", distributionOutput.string()));
  }

  std::ofstream errorOutStream(errorOutput, std::ios_base::out);
  if(!errorOutStream.is_open())
  {
    return MakeErrorResult(-7238, fmt::format("Error creating GBCD Metric distribution errors output file {}", errorOutput.string()));
  }

  std::string outputString = fmt::format("{:.1F} {:.1F} {:.1F} {:.1F}\n", m_InputValues->misorientation_rotation[0], m_InputValues->misorientation_rotation[1],
                                         m_InputValues->misorientation_rotation[2], m_InputValues->misorientation_rotation[3]);
  distributionOutStream << outputString;
  errorOutStream << outputString;

  for(usize ptIdx = 0; ptIdx < samplePtsX.size(); ptIdx++)
  {
    const float64 zenith = std::acos(samplePtsZ.at(ptIdx));
    const float64 azimuth = std::atan2(samplePtsY.at(ptIdx), samplePtsX.at(ptIdx));

    const float64 zenithDeg = constants::k_180OverPiD * zenith;
    const float64 azimuthDeg = constants::k_180OverPiD * azimuth;

    outputString = fmt::format("{:1.8E} {:1.8E} {:1.8E}\n", azimuthDeg, 90.0 - zenithDeg, distributionValues[ptIdx]);
    distributionOutStream << outputString;

    if(!m_InputValues->save_relative_err)
    {
      outputString = fmt::format("{:1.8E} {:1.8E} {:1.8E}\n", azimuthDeg, 90.0 - zenithDeg, errorValues[ptIdx]);
      errorOutStream << outputString;
    }
    else
    {
      float64 saneErr = 100.0;
      if(distributionValues[ptIdx] > 1e-10)
      {
        saneErr = fmin(100.0, 100.0 * errorValues[ptIdx] / distributionValues[ptIdx]);
      }
      outputString = fmt::format("{:1.8E} {:1.8E} {:1.8E}\n", azimuthDeg, 90.0 - zenithDeg, saneErr);
      errorOutStream << outputString;
    }
  }
  distributionOutStream.close();
  errorOutStream.close();

  return {};
}
