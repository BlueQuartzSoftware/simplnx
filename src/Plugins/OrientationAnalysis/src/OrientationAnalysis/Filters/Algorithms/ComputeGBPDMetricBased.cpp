#include "ComputeGBPDMetricBased.hpp"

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

#ifdef SIMPLNX_ENABLE_MULTICORE
#include <tbb/concurrent_vector.h>
#endif

#include <algorithm>
#include <cmath>

using namespace nx::core;
using namespace nx::core::orientation_utilities;
namespace fs = std::filesystem;
using LaueOpsShPtrType = std::shared_ptr<ebsdlib::LaueOps>;
using LaueOpsContainerType = std::vector<LaueOpsShPtrType>;

namespace
{
// Fraction of a step by which (end - start) / step may fall short of a whole number and still count that step.
// Converting degrees to radians leaves the quotient a few ulps off: 45 degrees / 3 degrees gives 14.999999999999998.
constexpr float64 k_StepCountTolerance = 1.0e-9;

/**
 * @brief Calls appendSample for each angle start + i * step that is at most end, with i counting up from 0.
 *
 * An integer counter replaces a floating-point loop variable, so rounding does not build up over the loop.
 * A last angle that lies within k_StepCountTolerance of a step past end is passed as end, so an endpoint that is a
 * whole number of steps from start is always sampled. Calls nothing when end is less than start. The step must be
 * greater than zero.
 */
template <typename Function>
void ForEachSampleAngle(float64 start, float64 end, float64 step, Function appendSample)
{
  // Keep the bound in floating point. A small positive step can give a quotient larger than usize.
  const float64 numSteps = std::floor(((end - start) / step) + k_StepCountTolerance);
  for(usize i = 0; static_cast<float64>(i) <= numSteps; ++i)
  {
    appendSample(std::min(start + (static_cast<float64>(i) * step), end));
  }
}
} // namespace

namespace gbpd_metric_based
{
/**
 * @class TriAreaAndNormals
 * @brief Stores one triangle area and its grain normals.
 */
class TriAreaAndNormals
{
public:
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

  bool operator<(const TriAreaAndNormals& other) const
  {
    return area < other.area;
  }
};

/**
 * @class TrianglesSelector
 * @brief Selects triangles for GBPD calculation.
 *
 * The worker reads triangle arrays through specialized resident access. This
 * does not establish generic DataArray or DataStore thread safety.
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
                    int32 phaseOfInterest, uint32 crystalStruct, const float32* eulerCache, const int32* phasesCache, const Int32ArrayType& faceLabels, const Float64ArrayType& faceNormals,
                    const Float64ArrayType& faceAreas)
  : m_ExcludeTripleLines(excludeTripleLines)
  , m_Triangles(triangles)
  , m_NodeTypes(nodeTypes)
  , m_SelectedTriangles(selectedTriangles)
  , m_PhaseOfInterest(phaseOfInterest)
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
    Eigen::Vector3d normalLab = {0.0, 0.0, 0.0};
    Eigen::Vector3d normalGrain1 = {0.0, 0.0, 0.0};
    Eigen::Vector3d normalGrain2 = {0.0, 0.0, 0.0};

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

      normalLab[0] = m_FaceNormals[3 * triIdx];
      normalLab[1] = m_FaceNormals[3 * triIdx + 1];
      normalLab[2] = m_FaceNormals[3 * triIdx + 2];

      for(int32 whichEa = 0; whichEa < 3; whichEa++)
      {
        g1ea[whichEa] = m_EulerCache[3 * feature1 + whichEa];
        g2ea[whichEa] = m_EulerCache[3 * feature2 + whichEa];
      }

      auto oMatrix1 = ebsdlib::EulerDType(g1ea[0], g1ea[1], g1ea[2]).toOrientationMatrix();
      auto oMatrix2 = ebsdlib::EulerDType(g2ea[0], g2ea[1], g2ea[2]).toOrientationMatrix();

      normalGrain1 = oMatrix1 * normalLab;
      normalGrain2 = oMatrix2 * normalLab;

      m_SelectedTriangles.push_back(TriAreaAndNormals(m_FaceAreas[triIdx], normalGrain1[0], normalGrain1[1], normalGrain1[2], -normalGrain2[0], -normalGrain2[1], -normalGrain2[2]));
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
  int32 m_PhaseOfInterest;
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
 * @brief Calculates GBPD values at sample points.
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
                    float64 limitDist, float64 totalFaceArea, int32 numDistinctGBs, float64 ballVolume, int32 crystal)
  : m_DistributionValues(distributionValues)
  , m_ErrorValues(errorValues)
  , m_SamplePtsX(samplePtsX)
  , m_SamplePtsY(samplePtsY)
  , m_SamplePtsZ(samplePtsZ)
  , m_SelectedTriangles(selectedTriangles)
  , m_LimitDist(limitDist)
  , m_TotalFaceArea(totalFaceArea)
  , m_NumDistinctGBs(numDistinctGBs)
  , m_BallVolume(ballVolume)
  , m_OrientationOps(ebsdlib::LaueOps::GetAllOrientationOps())
  , m_Crystal(crystal)
  , m_NSym(static_cast<int32>(m_OrientationOps[m_Crystal]->getNumSymOps()))
  {
  }

  void probe(usize start, usize end) const
  {
    for(usize ptIdx = start; ptIdx < end; ptIdx++)
    {
      float64 c = 0.0;
      const float64 probeNormal[3] = {m_SamplePtsX[ptIdx], m_SamplePtsY[ptIdx], m_SamplePtsZ[ptIdx]};

      for(const auto& selectedTriangle : m_SelectedTriangles)
      {
        const Eigen::Vector3d normal1 = {selectedTriangle.normal_grain1_x, selectedTriangle.normal_grain1_y, selectedTriangle.normal_grain1_z};
        const Eigen::Vector3d normal2 = {selectedTriangle.normal_grain2_x, selectedTriangle.normal_grain2_y, selectedTriangle.normal_grain2_z};

        for(int32 j = 0; j < m_NSym; j++)
        {
          const Matrix3dRType sym = m_OrientationOps[m_Crystal]->getMatSymOpD(j).toEigenMatrix(); //    EbsdLibMatrixToEigenMatrix(m_OrientationOps[m_Crystal]->getMatSymOpD(j));

          Eigen::Vector3d symNormal1 = sym * normal1;
          Eigen::Vector3d symNormal2 = sym * normal2;

          for(int32 inversion = 0; inversion <= 1; inversion++)
          {
            float64 sign = 1.0f;
            if(inversion == 1)
            {
              sign = -1.0f;
            }

            const float64 gamma1 = std::acos(sign * (probeNormal[0] * symNormal1[0] + probeNormal[1] * symNormal1[1] + probeNormal[2] * symNormal1[2]));
            const float64 gamma2 = std::acos(sign * (probeNormal[0] * symNormal2[0] + probeNormal[1] * symNormal2[1] + probeNormal[2] * symNormal2[2]));

            if(gamma1 < m_LimitDist)
            {
              // Kahan summation reduces area-accumulation error.
              const float64 y = selectedTriangle.area - c;
              const float64 t = m_DistributionValues[ptIdx] + y;
              c = (t - m_DistributionValues[ptIdx]) - y;
              m_DistributionValues[ptIdx] = t;
            }
            if(gamma2 < m_LimitDist)
            {
              const float64 y = selectedTriangle.area - c;
              const float64 t = m_DistributionValues[ptIdx] + y;
              c = (t - m_DistributionValues[ptIdx]) - y;
              m_DistributionValues[ptIdx] = t;
            }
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
  float64 m_LimitDist;
  float64 m_TotalFaceArea;
  int32 m_NumDistinctGBs;
  float64 m_BallVolume;
  LaueOpsContainerType m_OrientationOps;
  uint32 m_Crystal;
  int32 m_NSym;
};

} // namespace gbpd_metric_based

ComputeGBPDMetricBased::ComputeGBPDMetricBased(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                               ComputeGBPDMetricBasedInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& ComputeGBPDMetricBased::getCancel()
{
  return m_ShouldCancel;
}

Result<> ComputeGBPDMetricBased::operator()()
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

  auto& crystalStructures = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
  auto& eulerAngles = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->feature_euler_angles_array_path);
  auto& phases = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_phases_array_path);
  auto& faceLabels = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->surface_mesh_face_labels_array_path);
  auto& faceNormals = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->surface_mesh_face_normals_array_path);
  auto& faceAreas = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->surface_mesh_face_areas_array_path);
  auto& featureFaceLabels = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->surface_mesh_feature_face_labels_array_path);
  auto& nodeTypes = m_DataStructure.getDataRefAs<Int8ArrayType>(m_InputValues->node_types_array_path);

  auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry_path);
  const IGeometry::SharedFaceListType& triangles = triangleGeom.getFacesRef();

  // Feature and ensemble caches prevent random per-triangle OOC access.
  const usize numEulerElements = eulerAngles.getSize();
  std::vector<float32> eulerCache(numEulerElements);
  if(Result<> ioResult = eulerAngles.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(eulerCache.data(), numEulerElements)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  const usize numPhaseElements = phases.getSize();
  std::vector<int32> phasesCache(numPhaseElements);
  if(Result<> ioResult = phases.getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(phasesCache.data(), numPhaseElements)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  const usize numCrystalStructures = crystalStructures.getSize();
  std::vector<uint32> crystalStructuresCache(numCrystalStructures);
  if(Result<> ioResult = crystalStructures.getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint32>(crystalStructuresCache.data(), numCrystalStructures)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  const float64 limitDist = m_InputValues->limit_dist * constants::k_PiOver180D;

  if(crystalStructuresCache[m_InputValues->phase_of_interest] > 10)
  {
    return MakeErrorResult(-8325, fmt::format("Unsupported CrystalStructure value {} for phase index {}.", static_cast<uint32>(crystalStructuresCache[m_InputValues->phase_of_interest]),
                                              m_InputValues->phase_of_interest));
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

  // Make sure any directory path is also available as the user may have just typed
  // in a path without actually creating the full path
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

  std::ofstream distributionOutStream(distributionOutput, std::ios_base::out);
  if(!distributionOutStream.is_open())
  {
    return MakeErrorResult(-8326, fmt::format("Error creating GBPD distribution output file {}", distributionOutput.string()));
  }

  std::ofstream errorOutStream(errorOutput, std::ios_base::out);
  if(!errorOutStream.is_open())
  {
    return MakeErrorResult(-8327, fmt::format("Error creating GBPD distribution errors output file {}", errorOutput.string()));
  }

  // ------------------- before computing the distribution, we must find normalization factors -----
  std::vector<ebsdlib::LaueOps::Pointer> mOrientationOps = ebsdlib::LaueOps::GetAllOrientationOps();
  auto crystal = static_cast<int32>(crystalStructuresCache[m_InputValues->phase_of_interest]);
  const int32 nSym = static_cast<int32>(mOrientationOps[crystal]->getNumSymOps());
  auto ballVolume = static_cast<float64>(nSym) * 2.0 * (1.0 - std::cos(limitDist));

  // ------------------------------ generation of sampling points ----------------------------------
  m_MessageHandler.sendInfoMessage("Generating sampling points");

  // The golden-section spiral distributes points across the sphere.
  const int numSamplePtsWholeSphere = 2 * m_InputValues->num_sampl_pts;
  std::vector<float64> samplePtsXHemisphere(0);
  std::vector<float64> samplePtsYHemisphere(0);
  std::vector<float64> samplePtsZHemisphere(0);
  std::vector<float64> samplePtsX(0);
  std::vector<float64> samplePtsY(0);
  std::vector<float64> samplePtsZ(0);

  const float64 off = 2.0 / static_cast<float64>(numSamplePtsWholeSphere);
  const float64 kConst1 = constants::k_PiD * (3.0 - std::sqrt(5.0));
  for(int32 ptIdxWholeSphere = 0; ptIdxWholeSphere < numSamplePtsWholeSphere; ptIdxWholeSphere++)
  {
    if(getCancel())
    {
      return {};
    }

    const float64 y = (static_cast<float64>(ptIdxWholeSphere) * off) - 1.0 + (0.5 * off);
    const float64 r = std::sqrt(std::fmax(1.0 - y * y, 0.0));
    const float64 phi = static_cast<float64>(ptIdxWholeSphere) * kConst1;

    const double z = std::sin(phi) * r;

    if(z >= 0.0)
    {
      samplePtsXHemisphere.push_back(std::cos(phi) * r);
      samplePtsYHemisphere.push_back(y);
      samplePtsZHemisphere.push_back(z);
    }
  }

  // Select points inside the fundamental symmetry triangle.
  for(usize ptIdxHemisphere = 0; ptIdxHemisphere < samplePtsXHemisphere.size(); ptIdxHemisphere++)
  {
    if(getCancel())
    {
      return {};
    }

    const float64 x = samplePtsXHemisphere[ptIdxHemisphere];
    const float64 y = samplePtsYHemisphere[ptIdxHemisphere];
    const float64 z = samplePtsZHemisphere[ptIdxHemisphere];

    if(crystal == 0) // 6/mmm
    {
      if(x < 0.0 || y < 0.0 || y > x * constants::k_1OverRoot3D)
      {
        continue;
      }
    }
    if(crystal == 1) // m-3m
    {
      if(y < 0.0 || x < y || z < x)
      {
        continue;
      }
    }
    if(crystal == 2 || crystal == 10) // 6/m || -3m
    {
      if(x < 0.0 || y < 0.0 || y > x * constants::k_Sqrt3D)
      {
        continue;
      }
    }
    if(crystal == 3) // m-3
    {
      if(x < 0.0 || y < 0.0 || z < x || z < y)
      {
        continue;
      }
    }
    // m_Crystal = 4  =>  -1
    if(crystal == 5) // 2/m
    {
      if(y < 0.0)
      {
        continue;
      }
    }
    if(crystal == 6 || crystal == 7) // mmm || 4/m
    {
      if(x < 0.0 || y < 0.0)
      {
        continue;
      }
    }
    if(crystal == 8) // 4/mmm
    {
      if(x < 0.0 || y < 0.0 || y > x)
      {
        continue;
      }
    }
    if(crystal == 9) // -3
    {
      if(y < 0.0 || x < -y * constants::k_1OverRoot3D)
      {
        continue;
      }
    }

    samplePtsX.push_back(x);
    samplePtsY.push_back(y);
    samplePtsZ.push_back(z);
  }

  // Add points at the edges and vertices of a fundamental region
  if(crystal == 0) // 6/mmm
  {
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 0.0, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 30.0 * constants::k_PiOver180D, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedZenith(samplePtsX, samplePtsY, samplePtsZ, 90.0 * constants::k_PiOver180D, 0.0, 30.0 * constants::k_PiOver180D, limitDist);
  }
  if(crystal == 1) // m-3m
  {
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 0.0, 0.0, 45.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 45.0 * constants::k_PiOver180D, 0.0, std::acos(constants::k_1OverRoot3D), limitDist);

    ForEachSampleAngle(0.0, 45.0 * constants::k_PiOver180D, limitDist, [&](float64 phi) {
      const float64 cosPhi = std::cos(phi);
      const float64 sinPhi = std::sin(phi);
      const float64 atan1OverCosPhi = std::atan(1.0 / cosPhi);
      const float64 sinAtan1OverCosPhi = std::sin(atan1OverCosPhi);
      float64 cosAtan1OverCosPhi = std::cos(atan1OverCosPhi);

      samplePtsX.push_back(static_cast<float64>(sinAtan1OverCosPhi * cosPhi));
      samplePtsY.push_back(static_cast<float64>(sinAtan1OverCosPhi * sinPhi));
      samplePtsZ.push_back(cosAtan1OverCosPhi);
    });
  }
  if(crystal == 2 || crystal == 10) // 6/m ||  -3m
  {
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 0.0, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 60.0 * constants::k_PiOver180D, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedZenith(samplePtsX, samplePtsY, samplePtsZ, 90.0 * constants::k_PiOver180D, 0.0, 60.0 * constants::k_PiOver180D, limitDist);
  }
  if(crystal == 3) // m-3
  {
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 0.0, 0.0, 45.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 90.0 * constants::k_PiOver180D, 0.0, 45.0 * constants::k_PiOver180D, limitDist);
    ForEachSampleAngle(0.0, 45.0 * constants::k_PiOver180D, limitDist, [&](float64 phi) {
      const float64 cosPhi = std::cos(phi);
      const float64 sinPhi = std::sin(phi);
      const float64 atan1OverCosPhi = std::atan(1.0 / cosPhi);
      const float64 sinAtan1OverCosPhi = std::sin(atan1OverCosPhi);
      float64 cosAtan1OverCosPhi = std::cos(atan1OverCosPhi);

      samplePtsX.push_back(static_cast<float64>(sinAtan1OverCosPhi * cosPhi));
      samplePtsY.push_back(static_cast<float64>(sinAtan1OverCosPhi * sinPhi));
      samplePtsZ.push_back(cosAtan1OverCosPhi);

      samplePtsX.push_back(static_cast<float64>(sinAtan1OverCosPhi * sinPhi));
      samplePtsY.push_back(static_cast<float64>(sinAtan1OverCosPhi * cosPhi));
      samplePtsZ.push_back(cosAtan1OverCosPhi);
    });
  }
  if(crystal == 4) // -1
  {
    AppendSamplePtsFixedZenith(samplePtsX, samplePtsY, samplePtsZ, 90.0 * constants::k_PiOver180D, 0.0, 360.0 * constants::k_PiOver180D, limitDist);
  }
  if(crystal == 5) // 2/m
  {
    AppendSamplePtsFixedZenith(samplePtsX, samplePtsY, samplePtsZ, 90.0 * constants::k_PiOver180D, 0.0, 180.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 0.0, -90.0 * constants::k_PiOver180D, 90.0 * constants::k_PiOver180D, limitDist);
  }
  if(crystal == 6 || crystal == 7) // mmm || 4/m
  {
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 0.0, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 90.0 * constants::k_PiOver180D, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedZenith(samplePtsX, samplePtsY, samplePtsZ, 90.0 * constants::k_PiOver180D, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
  }
  if(crystal == 8) // 4/mmm
  {
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 0.0, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 45.0 * constants::k_PiOver180D, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedZenith(samplePtsX, samplePtsY, samplePtsZ, 90.0 * constants::k_PiOver180D, 0.0, 45.0 * constants::k_PiOver180D, limitDist);
  }
  if(crystal == 9) // -3
  {
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 0.0, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedAzimuth(samplePtsX, samplePtsY, samplePtsZ, 120.0 * constants::k_PiOver180D, 0.0, 90.0 * constants::k_PiOver180D, limitDist);
    AppendSamplePtsFixedZenith(samplePtsX, samplePtsY, samplePtsZ, 90.0 * constants::k_PiOver180D, 0.0, 120.0 * constants::k_PiOver180D, limitDist);
  }

  // Select phase-of-interest triangles and transform their normals.
  auto numMeshTrianglesResult = ResolveTupleCount(faceAreas.getNumberOfTuples(), faceAreas.getName());
  if(numMeshTrianglesResult.invalid())
  {
    return ConvertResult(std::move(numMeshTrianglesResult));
  }
  const usize numMeshTriangles = numMeshTrianglesResult.value();

#ifdef SIMPLNX_ENABLE_MULTICORE
  tbb::concurrent_vector<gbpd_metric_based::TriAreaAndNormals> selectedTriangles(0);
#else
  std::vector<gbpd_metric_based::TriAreaAndNormals> selectedTriangles(0);
#endif

  usize triChunkSize = 50000;
  triChunkSize = std::min(numMeshTriangles, triChunkSize);

  ThrottledMessageHandler progressThrottle(m_MessageHandler);
  m_MessageHandler.sendInfoMessage("Selecting Triangles for the Phase of Interest");
  progressThrottle.reset(numMeshTriangles, "Selecting Triangles for the Phase of Interest");
  for(usize i = 0; i < numMeshTriangles; i += triChunkSize)
  {
    if(getCancel())
    {
      return {};
    }
    if(i + triChunkSize >= numMeshTriangles)
    {
      triChunkSize = numMeshTriangles - i;
    }

    ParallelDataAlgorithm dataAlg;
    dataAlg.setRange(i, i + triChunkSize);
    dataAlg.execute(gbpd_metric_based::TrianglesSelector(m_InputValues->exclude_triple_lines, triangles, nodeTypes, selectedTriangles, m_InputValues->phase_of_interest,
                                                         crystalStructuresCache[m_InputValues->phase_of_interest], eulerCache.data(), phasesCache.data(), faceLabels, faceNormals, faceAreas));
    progressThrottle.updatePercent(i + triChunkSize);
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

    const int32 feature1 = featureFaceLabels[2 * featureFaceIdx];
    const int32 feature2 = featureFaceLabels[2 * featureFaceIdx + 1];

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

  // ----------------- determining distribution values at the sampling points (and their errors) ---
  float64 totalFaceArea = 0.0;
  for(const auto& selectedTri : selectedTriangles)
  {
    totalFaceArea += selectedTri.area;
  }

  std::vector<float64> distributionValues(samplePtsX.size(), 0.0);
  std::vector<float64> errorValues(samplePtsX.size(), 0.0);

  usize pointsChunkSize = 20;
  pointsChunkSize = std::min(samplePtsX.size(), pointsChunkSize);

  m_MessageHandler.sendInfoMessage("Determining GBPD Values");
  progressThrottle.reset(samplePtsX.size(), "Determining GBPD Values");
  for(usize i = 0; i < samplePtsX.size(); i = i + pointsChunkSize)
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
    dataAlg.execute(
        gbpd_metric_based::ProbeDistribution(distributionValues, errorValues, samplePtsX, samplePtsY, samplePtsZ, selectedTriangles, limitDist, totalFaceArea, numDistinctGBs, ballVolume, crystal));
    progressThrottle.updateCount(i + pointsChunkSize);
  }

  // ------------------------------------------- writing the output --------------------------------
  std::string outputString = fmt::format("{:.1f} {:.1f} {:.1f} {:.1f}\n", 0.0, 0.0, 0.0, 0.0);
  distributionOutStream << outputString;
  errorOutStream << outputString;

  for(usize ptIdx = 0; ptIdx < samplePtsX.size(); ptIdx++)
  {
    const Eigen::Vector3d point = {samplePtsX.at(ptIdx), samplePtsY.at(ptIdx), samplePtsZ.at(ptIdx)};
    Matrix3dRType sym;
    sym.fill(0.0);

    for(int32 j = 0; j < nSym; j++)
    {
      sym = mOrientationOps[crystal]->getMatSymOpD(j).toEigenMatrix();
      Eigen::Vector3d symPoint = {0.0, 0.0, 0.0};
      symPoint = sym * point;

      if(symPoint[2] < 0.0)
      {
        symPoint[0] = -symPoint[0];
        symPoint[1] = -symPoint[1];
        symPoint[2] = -symPoint[2];
      }

      const float64 zenith = std::acos(symPoint[2]);
      const float64 azimuth = std::atan2(symPoint[1], symPoint[0]);

      const float64 zenithDeg = constants::k_180OverPiD * zenith;
      const float64 azimuthDeg = constants::k_180OverPiD * azimuth;

      outputString = fmt::format("{:.8E} {:.8E} {:.8E}\n", azimuthDeg, 90.0 - zenithDeg, distributionValues[ptIdx]);
      distributionOutStream << outputString;

      if(!m_InputValues->save_relative_err)
      {
        outputString = fmt::format("{:.8E} {:.8E} {:.8E}\n", azimuthDeg, 90.0 - zenithDeg, errorValues[ptIdx]);
        errorOutStream << outputString;
      }
      else
      {
        float64 saneErr = 100.0;
        if(distributionValues[ptIdx] > 1e-10)
        {
          saneErr = std::fmin(100.0, 100.0 * errorValues[ptIdx] / distributionValues[ptIdx]);
        }
        outputString = fmt::format("{:.8E} {:.8E} {:.8E}\n", azimuthDeg, 90.0 - zenithDeg, saneErr);
        errorOutStream << outputString;
      }
    }
  }
  distributionOutStream.close();
  errorOutStream.close();

  return {};
}

void ComputeGBPDMetricBased::AppendSamplePtsFixedZenith(std::vector<float64>& xVec, std::vector<float64>& yVec, std::vector<float64>& zVec, float64 theta, float64 minPhi, float64 maxPhi, float64 step)
{
  ForEachSampleAngle(minPhi, maxPhi, step, [&](float64 phi) {
    xVec.push_back(std::sin(theta) * std::cos(phi));
    yVec.push_back(std::sin(theta) * std::sin(phi));
    zVec.push_back(std::cos(theta));
  });
  xVec.push_back(std::sin(theta) * std::cos(maxPhi));
  yVec.push_back(std::sin(theta) * std::sin(maxPhi));
  zVec.push_back(std::cos(theta));
}

void ComputeGBPDMetricBased::AppendSamplePtsFixedAzimuth(std::vector<float64>& xVec, std::vector<float64>& yVec, std::vector<float64>& zVec, float64 phi, float64 minTheta, float64 maxTheta,
                                                         float64 step)
{
  ForEachSampleAngle(minTheta, maxTheta, step, [&](float64 theta) {
    xVec.push_back(std::sin(theta) * std::cos(phi));
    yVec.push_back(std::sin(theta) * std::sin(phi));
    zVec.push_back(std::cos(theta));
  });
  xVec.push_back(std::sin(maxTheta) * std::cos(phi));
  yVec.push_back(std::sin(maxTheta) * std::sin(phi));
  zVec.push_back(std::cos(maxTheta));
}
