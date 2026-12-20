#include "ComputeTwinBoundaries.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"
#include "simplnx/Utilities/Math/GeometryMath.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"

#include <EbsdLib/LaueOps/LaueOps.h>
#include <EbsdLib/Orientation/OrientationFwd.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <nonstd/span.hpp>
#include <numbers>

using namespace nx::core;

namespace
{
template <typename T>
bool IsTwinBoundary(const Eigen::Quaternion<T>& quat1, const Eigen::Quaternion<T>& quat2, const std::vector<ebsdlib::LaueOps::Pointer>& orientationOps, uint32 laueClass, float32 angTolerance,
                    float32 axisTolerance)
{
  T real = std::numeric_limits<T>::max();
  T axisdiff111;
  T angdiff60;
  T xVal;
  T yVal;
  T zVal;

  Eigen::Quaternion<T> misq;
  Eigen::Quaternion<T> symQ;
  Eigen::Quaternion<T> s1Misq;
  Eigen::Quaternion<T> s2Misq;

  const int32 nsym = static_cast<int32>(orientationOps[laueClass]->getNumSymOps());
  const Eigen::Quaternion<T> q2 = quat2.conjugate();
  misq = quat1 * q2;

  for(int32 j = 0; j < nsym; j++)
  {
    ebsdlib::Quaternion<T> jQuat = orientationOps[laueClass]->getQuatSymOp(j);
    symQ = Eigen::Quaterniond(jQuat.w(), jQuat.x(), jQuat.y(), jQuat.z());

    s1Misq = misq * symQ;

    for(int32 k = 0; k < nsym; k++)
    {
      ebsdlib::Quaternion<T> kQuat = orientationOps[laueClass]->getQuatSymOp(k);
      symQ = Eigen::Quaterniond(kQuat.w(), kQuat.x(), kQuat.y(), kQuat.z());
      symQ = symQ.conjugate();
      s2Misq = symQ * s1Misq;

      ebsdlib::Quaternion<T> quat(s2Misq.coeffs());
      ebsdlib::AxisAngleDType ax = quat.toAxisAngle();

      xVal = ax[0];
      yVal = ax[1];
      zVal = ax[2];
      real = ax[3];

      real = real * 180.0f / nx::core::constants::k_PiD;
      // Rounding can put the cosine of a unit axis parallel to <111> just above 1; clamp it so acos() is not NaN.
      axisdiff111 = std::acos(std::clamp((std::abs(xVal) * std::numbers::inv_sqrt3_v<T>)+(std::abs(yVal) * std::numbers::inv_sqrt3_v<T>)+(std::abs(zVal) * std::numbers::inv_sqrt3_v<T>),
                                         static_cast<T>(-1.0), static_cast<T>(1.0)));
      angdiff60 = std::abs(real - 60.0f);
      if(axisdiff111 < axisTolerance && angdiff60 < angTolerance)
      {
        return true;
      }
    }
  }

  return false;
}

template <typename T>
std::optional<T> FindTwinBoundaryIncoherence(const Eigen::Vector3d& xstl_norm, const Eigen::Quaternion<T>& quat1, const Eigen::Quaternion<T>& quat2,
                                             const std::vector<ebsdlib::LaueOps::Pointer>& orientationOps, uint32 laueClass, float32 angTolerance, float32 axisTolerance)
{
  T real = std::numeric_limits<T>::max();
  T axisdiff111;
  T angdiff60;
  T xVal;
  T yVal;
  T zVal;
  T minIncoherence = 180.0;

  Eigen::Quaternion<T> misq;
  Eigen::Quaternion<T> jSymQ;
  Eigen::Quaternion<T> symQ;
  Eigen::Quaternion<T> s1Misq;
  Eigen::Quaternion<T> s2Misq;

  const int32 nsym = static_cast<int32>(orientationOps[laueClass]->getNumSymOps());
  const Eigen::Quaternion<T> q2 = quat2.conjugate();
  misq = quat1 * q2;

  bool valid = false;
  for(int32 j = 0; j < nsym; j++)
  {
    ebsdlib::Quaternion<T> jQuat = orientationOps[laueClass]->getQuatSymOp(j);
    jSymQ = Eigen::Quaterniond(jQuat.w(), jQuat.x(), jQuat.y(), jQuat.z());

    s1Misq = misq * jSymQ;

    for(int32 k = 0; k < nsym; k++)
    {
      ebsdlib::Quaternion<T> kQuat = orientationOps[laueClass]->getQuatSymOp(k);
      symQ = Eigen::Quaterniond(kQuat.w(), kQuat.x(), kQuat.y(), kQuat.z());
      symQ = symQ.conjugate();
      s2Misq = symQ * s1Misq;

      ebsdlib::Quaternion<T> quat(s2Misq.coeffs());
      ebsdlib::AxisAngleDType ax = quat.toAxisAngle();

      xVal = ax[0];
      yVal = ax[1];
      zVal = ax[2];
      real = ax[3];

      real = real * 180.0f / nx::core::constants::k_PiD;
      // Rounding can put the cosine of a unit axis parallel to <111> just above 1; clamp it so acos() is not NaN.
      axisdiff111 = std::acos(std::clamp((std::abs(xVal) * std::numbers::inv_sqrt3_v<T>)+(std::abs(yVal) * std::numbers::inv_sqrt3_v<T>)+(std::abs(zVal) * std::numbers::inv_sqrt3_v<T>),
                                         static_cast<T>(-1.0), static_cast<T>(1.0)));
      angdiff60 = std::abs(real - 60.0f);
      if(axisdiff111 < axisTolerance && angdiff60 < angTolerance)
      {
        const Eigen::Vector3d axVec{xVal, yVal, zVal};
        const Eigen::Vector3d sXstlNorm = jSymQ.conjugate()._transformVector(xstl_norm);

        // A face normal parallel to the twin axis can give a cosine of 1 + 1 ulp; clamp it so acos() is not NaN.
        const T cosTheta = std::clamp(static_cast<T>(geometry_math::CosThetaBetweenVectors(axVec, sXstlNorm)), static_cast<T>(-1.0), static_cast<T>(1.0));
        T incoherence = 180.0 * std::acos(cosTheta) / nx::core::constants::k_PiD;
        if(incoherence > 90.0)
        {
          incoherence = 180.0 - incoherence;
        }
        if(incoherence < minIncoherence)
        {
          minIncoherence = incoherence;
          valid = true;
        }
      }
    }
  }

  if(valid)
  {
    return {minIncoherence};
  }

  return {};
}

/**
 * @class CalculateTwinBoundaryWithIncoherenceImpl
 * @brief Identifies twin boundaries and their incoherence.
 *
 * The worker reads and writes local vectors only.
 */
class CalculateTwinBoundaryWithIncoherenceImpl
{
  using Matrix3x3Type = Eigen::Matrix<float64, 3, 3, Eigen::RowMajor>;

public:
  CalculateTwinBoundaryWithIncoherenceImpl(ComputeTwinBoundaries* algorithm, float32 angtol, float32 axistol, const std::vector<int32>& faceLabels, const std::vector<float64>& faceNormals,
                                           const std::vector<float32>& avgQuats, const std::vector<int32>& featurePhases, const std::vector<uint32>& crystalStructures,
                                           std::vector<uint8>& twinBoundariesOut, std::vector<float32>& twinBoundaryIncoherenceOut, const std::atomic_bool& shouldCancel, std::atomic_bool& hasNaN)
  : m_Algorithm(algorithm)
  , m_AxisTol(axistol)
  , m_AngTol(angtol)
  , m_FaceLabels(faceLabels)
  , m_FaceNormals(faceNormals)
  , m_AvgQuats(avgQuats)
  , m_FeaturePhases(featurePhases)
  , m_CrystalStructures(crystalStructures)
  , m_TwinBoundariesOut(twinBoundariesOut)
  , m_TwinBoundaryIncoherenceOut(twinBoundaryIncoherenceOut)
  , m_ShouldCancel(shouldCancel)
  , m_HasNaN(hasNaN)
  , m_OrientationOps(ebsdlib::LaueOps::GetAllOrientationOps())
  {
  }

  void generate(usize start, usize end) const
  {
    constexpr usize k_FaceChunkSize = 256;
    for(usize chunkStart = start; chunkStart < end;)
    {
      if(m_ShouldCancel)
      {
        return;
      }
      const usize chunkEnd = chunkStart + std::min(k_FaceChunkSize, end - chunkStart);
      for(usize i = chunkStart; i < chunkEnd; i++)
      {
        const int32 feature1 = m_FaceLabels[2 * i];
        const int32 feature2 = m_FaceLabels[2 * i + 1];
        if(feature1 > 0 && feature2 > 0 && m_FeaturePhases[feature1] == m_FeaturePhases[feature2])
        {
          const uint32 crystalStructure = m_CrystalStructures[m_FeaturePhases[feature1]];
          if(crystalStructure != ebsdlib::CrystalStructure::Cubic_High && crystalStructure != ebsdlib::CrystalStructure::Cubic_Low)
          {
            continue;
          }

          const Eigen::Quaterniond q1(m_AvgQuats[(feature1 * 4) + 3], m_AvgQuats[static_cast<usize>(feature1) * 4], m_AvgQuats[(feature1 * 4) + 1], m_AvgQuats[(feature1 * 4) + 2]);
          const Eigen::Quaterniond q2(m_AvgQuats[(feature2 * 4) + 3], m_AvgQuats[static_cast<usize>(feature2) * 4], m_AvgQuats[(feature2 * 4) + 1], m_AvgQuats[(feature2 * 4) + 2]);

          const Matrix3x3Type orientationMatrix = q1.matrix().transpose();
          const Eigen::Vector3d normals{m_FaceNormals[3 * i], m_FaceNormals[3 * i + 1], m_FaceNormals[3 * i + 2]};
          const Eigen::Vector3d xstlNorm = normals.transpose() * orientationMatrix;

          if(normals.hasNaN())
          {
            m_HasNaN.store(true);
            continue;
          }

          std::optional<float64> minIncoherence = FindTwinBoundaryIncoherence(xstlNorm, q1, q2, m_OrientationOps, crystalStructure, m_AngTol, m_AxisTol);

          if(minIncoherence.has_value())
          {
            m_TwinBoundariesOut[i] = 1;
            m_TwinBoundaryIncoherenceOut[i] = static_cast<float32>(minIncoherence.value());
          }
        }
      }
      m_Algorithm->sendThreadSafeProgressMessage(chunkEnd - chunkStart);
      chunkStart = chunkEnd;
    }
  }

  void operator()(const nx::core::Range& range) const
  {
    generate(range.min(), range.max());
  }

private:
  ComputeTwinBoundaries* m_Algorithm = nullptr;
  float32 m_AxisTol;
  float32 m_AngTol;
  const std::vector<int32>& m_FaceLabels;
  const std::vector<float64>& m_FaceNormals;
  const std::vector<float32>& m_AvgQuats;
  const std::vector<int32>& m_FeaturePhases;
  const std::vector<uint32>& m_CrystalStructures;
  std::vector<uint8>& m_TwinBoundariesOut;
  std::vector<float32>& m_TwinBoundaryIncoherenceOut;
  const std::atomic_bool& m_ShouldCancel;
  std::atomic_bool& m_HasNaN;
  std::vector<ebsdlib::LaueOps::Pointer> m_OrientationOps;
};

/**
 * @class CalculateTwinBoundaryImpl
 * @brief Identifies twin boundaries without incoherence.
 *
 * The worker reads and writes local vectors only.
 */
class CalculateTwinBoundaryImpl
{
public:
  CalculateTwinBoundaryImpl(ComputeTwinBoundaries* algorithm, float32 angtol, float32 axistol, const std::vector<int32>& faceLabels, const std::vector<float32>& avgQuats,
                            const std::vector<int32>& featurePhases, const std::vector<uint32>& crystalStructures, std::vector<uint8>& twinBoundariesOut, const std::atomic_bool& shouldCancel)
  : m_Algorithm(algorithm)
  , m_AxisTol(axistol)
  , m_AngTol(angtol)
  , m_FaceLabels(faceLabels)
  , m_AvgQuats(avgQuats)
  , m_FeaturePhases(featurePhases)
  , m_CrystalStructures(crystalStructures)
  , m_TwinBoundariesOut(twinBoundariesOut)
  , m_ShouldCancel(shouldCancel)
  , m_OrientationOps(ebsdlib::LaueOps::GetAllOrientationOps())
  {
  }

  void generate(usize start, usize end) const
  {
    constexpr usize k_FaceChunkSize = 256;
    for(usize chunkStart = start; chunkStart < end;)
    {
      if(m_ShouldCancel)
      {
        return;
      }
      const usize chunkEnd = chunkStart + std::min(k_FaceChunkSize, end - chunkStart);
      for(usize i = chunkStart; i < chunkEnd; i++)
      {
        const int32 feature1 = m_FaceLabels[2 * i];
        const int32 feature2 = m_FaceLabels[2 * i + 1];
        if(feature1 > 0 && feature2 > 0 && m_FeaturePhases[feature1] == m_FeaturePhases[feature2])
        {
          const uint32 crystalStructure = m_CrystalStructures[m_FeaturePhases[feature1]];
          if(crystalStructure != ebsdlib::CrystalStructure::Cubic_High && crystalStructure != ebsdlib::CrystalStructure::Cubic_Low)
          {
            continue;
          }

          const Eigen::Quaterniond q1(m_AvgQuats[(feature1 * 4) + 3], m_AvgQuats[static_cast<usize>(feature1) * 4], m_AvgQuats[(feature1 * 4) + 1], m_AvgQuats[(feature1 * 4) + 2]);
          const Eigen::Quaterniond q2(m_AvgQuats[(feature2 * 4) + 3], m_AvgQuats[static_cast<usize>(feature2) * 4], m_AvgQuats[(feature2 * 4) + 1], m_AvgQuats[(feature2 * 4) + 2]);

          if(IsTwinBoundary(q1, q2, m_OrientationOps, crystalStructure, m_AngTol, m_AxisTol))
          {
            m_TwinBoundariesOut[i] = 1;
          }
        }
      }
      m_Algorithm->sendThreadSafeProgressMessage(chunkEnd - chunkStart);
      chunkStart = chunkEnd;
    }
  }

  void operator()(const nx::core::Range& range) const
  {
    generate(range.min(), range.max());
  }

private:
  ComputeTwinBoundaries* m_Algorithm = nullptr;
  float32 m_AxisTol;
  float32 m_AngTol;
  const std::vector<int32>& m_FaceLabels;
  const std::vector<float32>& m_AvgQuats;
  const std::vector<int32>& m_FeaturePhases;
  const std::vector<uint32>& m_CrystalStructures;
  std::vector<uint8>& m_TwinBoundariesOut;
  const std::atomic_bool& m_ShouldCancel;
  std::vector<ebsdlib::LaueOps::Pointer> m_OrientationOps;
};
} // namespace

ComputeTwinBoundaries::ComputeTwinBoundaries(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                             ComputeTwinBoundariesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
, m_Throttle(mesgHandler)
{
}

ComputeTwinBoundaries::~ComputeTwinBoundaries() noexcept = default;

const std::atomic_bool& ComputeTwinBoundaries::getCancel()
{
  return m_ShouldCancel;
}

void ComputeTwinBoundaries::sendThreadSafeProgressMessage(usize counter)
{
  const std::lock_guard<std::mutex> guard(m_ProgressMessageMutex);
  m_Throttle.incrementPercent(counter);
}

Result<> ComputeTwinBoundaries::operator()()
{
  const auto& crystalStructuresStore = m_DataStructure.getDataAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path)->getDataStoreRef();
  auto numCrystalStructuresResult = ResolveTupleCount(crystalStructuresStore.getNumberOfTuples(), "crystal structures");
  if(numCrystalStructuresResult.invalid())
  {
    return ConvertResult(std::move(numCrystalStructuresResult));
  }
  const usize numCrystalStructures = numCrystalStructuresResult.value();
  std::vector<uint32> crystalStructures(numCrystalStructures);
  if(Result<> ioResult = crystalStructuresStore.copyIntoBuffer(0, nonstd::span<uint32>(crystalStructures.data(), numCrystalStructures)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  bool allPhasesCubic = true;
  bool noPhasesCubic = true;
  for(usize i = 1; i < numCrystalStructures; ++i)
  {
    const auto crystalStructureType = crystalStructures[i];
    const bool isCubic = crystalStructureType == ebsdlib::CrystalStructure::Cubic_High || crystalStructureType == ebsdlib::CrystalStructure::Cubic_Low;
    allPhasesCubic = allPhasesCubic && isCubic;
    noPhasesCubic = noPhasesCubic && !isCubic;
  }

  if(noPhasesCubic)
  {
    return MakeErrorResult(-93210, "Finding the twin boundaries requires at least one phase to be Cubic-Low m-3 or Cubic-High m-3m type crystal structures but none were found.");
  }

  Result<> result;
  if(!allPhasesCubic)
  {
    result.warnings().push_back({-93211, "Finding the twin boundaries requires Cubic-Low m-3 or Cubic-High m-3m type crystal structures. Calculations for non Cubic phases will be skipped."});
  }

  // Nonnegative Face Labels index the Feature-level arrays, which preflight requires to have equal tuple counts.
  Result<> validateResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(
      m_DataStructure, m_InputValues->feature_phases_array_path, m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->face_labels_array_path), true, m_MessageHandler, &m_ShouldCancel);
  if(validateResult.invalid())
  {
    return MergeResults(std::move(result), std::move(validateResult));
  }
  if(m_ShouldCancel)
  {
    return result;
  }

  // Feature buffers support random face-to-feature lookup.
  const auto& featurePhasesStore = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_phases_array_path)->getDataStoreRef();
  auto numFeaturesResult = ResolveTupleCount(featurePhasesStore.getNumberOfTuples(), "feature phases");
  if(numFeaturesResult.invalid())
  {
    return ConvertResult(std::move(numFeaturesResult));
  }
  const usize numFeatures = numFeaturesResult.value();
  std::vector<int32> featurePhases(numFeatures);
  if(Result<> ioResult = featurePhasesStore.copyIntoBuffer(0, nonstd::span<int32>(featurePhases.data(), numFeatures)); ioResult.invalid())
  {
    return MergeResults(std::move(result), std::move(ioResult));
  }

  const auto& avgQuatsStore = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->avg_quats_array_path)->getDataStoreRef();
  std::vector<float32> avgQuats(numFeatures * 4);
  if(Result<> ioResult = avgQuatsStore.copyIntoBuffer(0, nonstd::span<float32>(avgQuats.data(), numFeatures * 4)); ioResult.invalid())
  {
    return MergeResults(std::move(result), std::move(ioResult));
  }

  // Face buffers keep workers outside DataStore access.
  const auto& faceLabelsStore = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->face_labels_array_path)->getDataStoreRef();
  auto numFacesResult = ResolveTupleCount(faceLabelsStore.getNumberOfTuples(), "face labels");
  if(numFacesResult.invalid())
  {
    return ConvertResult(std::move(numFacesResult));
  }
  const usize numFaces = numFacesResult.value();

  std::vector<int32> faceLabels(numFaces * 2);
  if(Result<> ioResult = faceLabelsStore.copyIntoBuffer(0, nonstd::span<int32>(faceLabels.data(), numFaces * 2)); ioResult.invalid())
  {
    return MergeResults(std::move(result), std::move(ioResult));
  }

  for(usize faceIdx = 0; faceIdx < numFaces; faceIdx++)
  {
    const int32 firstFeatureIdx = faceLabels[faceIdx * 2];
    const int32 secondFeatureIdx = faceLabels[faceIdx * 2 + 1];
    if(firstFeatureIdx <= 0 || secondFeatureIdx <= 0)
    {
      continue;
    }
    const int32 currentPhaseIdx = featurePhases[firstFeatureIdx];
    const int32 neighborFeaturePhaseIdx = featurePhases[secondFeatureIdx];
    if(currentPhaseIdx != neighborFeaturePhaseIdx)
    {
      continue;
    }
    if(currentPhaseIdx < 0 || static_cast<usize>(currentPhaseIdx) >= numCrystalStructures)
    {
      Result<> phaseError = MakeErrorResult(
          -93215,
          fmt::format("Feature Phases array '{}' has value {} at Feature index {}, referenced by face {}, but Crystal Structures array '{}' contains {} tuples. Valid Phase indices are in [0, {}).",
                      m_InputValues->feature_phases_array_path.toString(), currentPhaseIdx, firstFeatureIdx, faceIdx, m_InputValues->crystal_structures_array_path.toString(), numCrystalStructures,
                      numCrystalStructures));
      return MergeResults(std::move(result), std::move(phaseError));
    }
  }

  std::vector<float64> faceNormals;
  if(m_InputValues->find_coherence)
  {
    const auto& faceNormalsStore = m_DataStructure.getDataAs<Float64ArrayType>(m_InputValues->face_normals_array_path)->getDataStoreRef();
    faceNormals.resize(numFaces * 3);
    if(Result<> ioResult = faceNormalsStore.copyIntoBuffer(0, nonstd::span<float64>(faceNormals.data(), numFaces * 3)); ioResult.invalid())
    {
      return MergeResults(std::move(result), std::move(ioResult));
    }
  }

  std::vector<uint8> twinBoundariesOut(numFaces, 0);
  std::vector<float32> twinBoundaryIncoherenceOut;
  if(m_InputValues->find_coherence)
  {
    twinBoundaryIncoherenceOut.resize(numFaces, 180.0f);
  }

  const float32 angtol = m_InputValues->angle_tolerance;
  const float32 axistol = m_InputValues->axis_tolerance * constants::k_PiF / 180.0f;

  m_MessageHandler.sendInfoMessage("Computing Twin Boundaries");
  m_Throttle.reset(numFaces, "Computing Twin Boundaries");
  ParallelDataAlgorithm dataAlg;
  dataAlg.setRange(0, numFaces);

  std::atomic_bool hasNaN = false;
  if(m_InputValues->find_coherence)
  {
    dataAlg.execute(CalculateTwinBoundaryWithIncoherenceImpl(this, angtol, axistol, faceLabels, faceNormals, avgQuats, featurePhases, crystalStructures, twinBoundariesOut, twinBoundaryIncoherenceOut,
                                                             m_ShouldCancel, hasNaN));
  }
  else
  {
    dataAlg.execute(CalculateTwinBoundaryImpl(this, angtol, axistol, faceLabels, avgQuats, featurePhases, crystalStructures, twinBoundariesOut, m_ShouldCancel));
  }

  // MaskCompare has no bulk write API for twin-boundary flags.
  std::unique_ptr<mask_compare_utilities::MaskCompare> twinBoundaries;
  try
  {
    twinBoundaries = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_InputValues->twin_boundaries_array_path);
  } catch(const std::out_of_range& exception)
  {
    return MakeErrorResult(-93212, fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_InputValues->twin_boundaries_array_path.toString()));
  }

  for(usize i = 0; i < numFaces; i++)
  {
    if(twinBoundariesOut[i] != 0u)
    {
      twinBoundaries->setValue(i, true);
    }
  }

  if(m_InputValues->find_coherence)
  {
    auto& incoherenceStore = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->twin_boundary_incoherence_array_path)->getDataStoreRef();
    if(Result<> ioResult = incoherenceStore.copyFromBuffer(0, nonstd::span<const float32>(twinBoundaryIncoherenceOut.data(), numFaces)); ioResult.invalid())
    {
      return MergeResults(std::move(result), std::move(ioResult));
    }
  }

  if(m_InputValues->find_coherence && hasNaN.load())
  {
    return MakeWarningVoidResult(-93213, fmt::format("NaNs were detected in the normals array ({}). These values were marked false.", m_InputValues->face_normals_array_path.toString()));
  }

  return result;
}
