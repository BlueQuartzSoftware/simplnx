#include "ComputeGBCD.hpp"

#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <EbsdLib/Core/Orientation.hpp>
#include <EbsdLib/LaueOps/LaueOps.h>
#include <EbsdLib/Orientation/OrientationFwd.hpp>

#include <algorithm>
#include <array>
#include <cmath>

using LaueOpsShPtrType = std::shared_ptr<ebsdlib::LaueOps>;
using LaueOpsContainerType = std::vector<LaueOpsShPtrType>;

using namespace nx::core;
namespace
{
const usize k_NumMisoReps = 576ULL * 4;
}
/**
 * @class CalculateGBCDImpl
 * @brief Computes GBCD bin indices for one triangle chunk.
 *
 * The worker receives local feature, ensemble, label, and normal buffers. It
 * does not access a DataStore.
 */
class CalculateGBCDImpl
{
  usize m_NumBinPerTriangle;
  const int32* m_Labels;
  const float64* m_Normals;
  const int32* m_PhasesCache;
  const float32* m_EulersCache;
  const uint32* m_CrystalStructuresCache;

  SizeGBCD& m_SizeGBCD;
  LaueOpsContainerType m_OrientationOps;

public:
  CalculateGBCDImpl() = delete;
  CalculateGBCDImpl(const CalculateGBCDImpl&) = default;

  CalculateGBCDImpl(usize numMisoReps, const int32* labels, const float64* normals, const float32* eulersCache, const int32* phasesCache, const uint32* crystalStructuresCache, SizeGBCD& sizeGBCD)
  : m_NumBinPerTriangle(numMisoReps)
  , m_Labels(labels)
  , m_Normals(normals)
  , m_PhasesCache(phasesCache)
  , m_EulersCache(eulersCache)
  , m_CrystalStructuresCache(crystalStructuresCache)
  , m_SizeGBCD(sizeGBCD)
  {
    m_OrientationOps = ebsdlib::LaueOps::GetAllOrientationOps();
  }

  CalculateGBCDImpl(CalculateGBCDImpl&&) = default;                // Move Constructor Not Implemented
  CalculateGBCDImpl& operator=(const CalculateGBCDImpl&) = delete; // Copy Assignment Not Implemented
  CalculateGBCDImpl& operator=(CalculateGBCDImpl&&) = delete;      // Move Assignment Not Implemented
  virtual ~CalculateGBCDImpl() = default;

  void generate(usize start, usize end) const
  {
    std::vector<int32>& gbcdBins = m_SizeGBCD.m_gbcd_bins;
    std::vector<bool>& hemiCheck = m_SizeGBCD.m_gbcd_hemi_check; // Definitely do NOT want a raw pointer to vector<bool> because that done in bits, not bytes.

    int32 feature1 = 0;
    int32 feature2 = 0;
    int32 inversion = 1;
    std::array<float32, 3> g1ea = {0.0f, 0.0f, 0.0f};
    std::array<float32, 3> g2ea = {0.0f, 0.0f, 0.0f};
    // float32 g1[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}, g2[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
    //  float32 g1s[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}, g2s[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
    //  float32 sym1[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}, sym2[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
    //  float32 g2t[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}, dg[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
    std::array<float32, 3> eulerMis = {0.0f, 0.0f, 0.0f};
    ebsdlib::Matrix3X1<float32> normal;     // = {0.0f, 0.0f, 0.0f};
    ebsdlib::Matrix3X1<float32> xstl1Norm1; // {0.0f, 0.0f, 0.0f};
    std::array<float32, 2> sqCoord = {0.0f, 0.0f};
    std::array<float32, 2> sqCoordInv = {0.0f, 0.0f};

    for(usize triangleIndex = start; triangleIndex < end; triangleIndex++)
    {
      usize minGbcdBinIndex = triangleIndex * m_NumBinPerTriangle;

      int32 symCounter = 0;
      feature1 = m_Labels[2 * triangleIndex];
      feature2 = m_Labels[2 * triangleIndex + 1];

      if(feature1 < 0 || feature2 < 0)
      {
        continue;
      }

      normal[0] = static_cast<float32>(m_Normals[3 * triangleIndex]);
      normal[1] = static_cast<float32>(m_Normals[3 * triangleIndex + 1]);
      normal[2] = static_cast<float32>(m_Normals[3 * triangleIndex + 2]);

      if(m_PhasesCache[feature1] == m_PhasesCache[feature2] && m_PhasesCache[feature1] > 0)
      {
        uint32 laueClass1 = m_CrystalStructuresCache[m_PhasesCache[feature1]];
        for(int32 q = 0; q < 2; q++)
        {
          if(q == 1)
          {
            int32 temp = feature1;
            feature1 = feature2;
            feature2 = temp;
            normal[0] = -normal[0];
            normal[1] = -normal[1];
            normal[2] = -normal[2];
          }
          for(int32 m = 0; m < 3; m++)
          {
            g1ea[m] = m_EulersCache[3 * feature1 + m];
            g2ea[m] = m_EulersCache[3 * feature2 + m];
          }

          ebsdlib::Matrix3X3<float32> g1 = ebsdlib::EulerFType(g1ea.data()).toOrientationMatrix().toGMatrix();
          ebsdlib::Matrix3X3<float32> g2 = ebsdlib::EulerFType(g2ea.data()).toOrientationMatrix().toGMatrix();

          int32 nSym = static_cast<int32>(m_OrientationOps[laueClass1]->getNumSymOps());
          for(int32 j = 0; j < nSym; j++)
          {
            ebsdlib::Matrix3X3<float32> sym1 = m_OrientationOps[laueClass1]->getMatSymOpF(j);
            ebsdlib::Matrix3X3<float32> g1s = sym1 * g1;
            xstl1Norm1 = g1s * normal;
            bool nhCheck = getSquareCoord(xstl1Norm1.data(), sqCoord);
            bool nhCheckInv = !nhCheck;
            if(inversion == 1)
            {
              sqCoordInv[0] = -sqCoord[0];
              sqCoordInv[1] = -sqCoord[1];
              nhCheckInv = !nhCheck;
            }

            for(int32 k = 0; k < nSym; k++)
            {
              ebsdlib::Matrix3X3<float32> sym2 = m_OrientationOps[laueClass1]->getMatSymOpF(k);
              ebsdlib::Matrix3X3<float32> g2s = sym2 * g2;
              ebsdlib::Matrix3X3<float32> g2t = g2s.transpose();
              ebsdlib::Matrix3X3<float32> dg = g1s * g2t;
              ebsdlib::OrientationMatrixFType om(dg);

              ebsdlib::EulerFType eu = om.toEuler();
              eu.copyTo(eulerMis.data());

              if(eulerMis[0] < nx::core::constants::k_PiOver2D && eulerMis[1] < nx::core::constants::k_PiOver2D && eulerMis[2] < nx::core::constants::k_PiOver2D)
              {
                eulerMis[1] = cosf(eulerMis[1]);
                int32 gbcdIndex = GBCDIndex(m_SizeGBCD.m_gbcd_deltas, m_SizeGBCD.m_gbcd_sizes, m_SizeGBCD.m_gbcd_limits, eulerMis.data(), sqCoord);
                if(gbcdIndex != -1)
                {
                  const usize kGbcdBinIndex = minGbcdBinIndex + symCounter;
                  hemiCheck[kGbcdBinIndex] = nhCheck;
                  gbcdBins[kGbcdBinIndex] = gbcdIndex;
                }
                symCounter++;
                if(inversion == 1)
                {
                  gbcdIndex = GBCDIndex(m_SizeGBCD.m_gbcd_deltas, m_SizeGBCD.m_gbcd_sizes, m_SizeGBCD.m_gbcd_limits, eulerMis.data(), sqCoordInv);
                  if(gbcdIndex != -1)
                  {
                    const usize kGbcdBinIndex = minGbcdBinIndex + symCounter;
                    hemiCheck[kGbcdBinIndex] = nhCheckInv;
                    gbcdBins[kGbcdBinIndex] = gbcdIndex;
                  }
                  symCounter++;
                }
              }
              else
              {
                symCounter += 2;
              }
            }
          }
        }
      }
    }
  }

  void operator()(const Range& range) const
  {
    generate(range.min(), range.max());
  }

  static int32 GBCDIndex(const std::vector<float32>& gbcdDelta, const std::vector<int32>& gbcdSz, const std::vector<float32>& gbcdLimits, const float32* eulerN, const std::array<float32, 2>& sqCoord)
  {
    constexpr usize k_GBCDParamCount = 5;
    int32 gbcdIndex = 0;
    int32 index[k_GBCDParamCount] = {0, 0, 0, 0, 0};
    int32 flagGood = 1;

    std::array<float32, k_GBCDParamCount> misEulerNorm = {eulerN[0], eulerN[1], eulerN[2], sqCoord[0], sqCoord[1]};

    for(int32 i = 0; i < k_GBCDParamCount; i++)
    {
      if(misEulerNorm[i] < gbcdLimits[i])
      {
        flagGood = 0;
      }
      if(misEulerNorm[i] > gbcdLimits[i + k_GBCDParamCount])
      {
        flagGood = 0;
      }
    }

    if(flagGood == 0)
    {
      return -1;
    }

    const int32 kN1 = gbcdSz[0];
    const int32 kN1N2 = kN1 * (gbcdSz[1]);
    const int32 kN1N2N3 = kN1N2 * (gbcdSz[2]);
    const int32 kN1N2N3N4 = kN1N2N3 * (gbcdSz[3]);

    for(usize i = 0; i < k_GBCDParamCount; i++)
    {
      index[i] = static_cast<int32>((misEulerNorm[i] - gbcdLimits[i]) / gbcdDelta[i]);
      index[i] = std::min(index[i], gbcdSz[i] - 1);
      index[i] = std::max(index[i], 0);
    }

    gbcdIndex = index[0] + kN1 * index[1] + kN1N2 * index[2] + kN1N2N3 * index[3] + kN1N2N3N4 * index[4];

    return gbcdIndex;
  }

  /**
   * @brief Maps a crystal normal to a square coordinate.
   * @tparam T Specifies the floating-point coordinate type.
   * @param crystalNormal Provides the crystal normal.
   * @param sqCoord Receives the square coordinate.
   * @return True if the coordinate is in the northern hemisphere.
   */
  template <typename T>
  bool getSquareCoord(T* crystalNormal, std::array<T, 2>& sqCoord) const
  {
    bool nhCheck = false;
    T adjust = 1.0;
    if(crystalNormal[2] >= 0.0)
    {
      adjust = -1.0;
      nhCheck = true;
    }
    if(fabs(crystalNormal[0]) >= fabs(crystalNormal[1]))
    {
      sqCoord[0] = (crystalNormal[0] / fabs(crystalNormal[0])) * sqrt(2.0 * 1.0 * (1.0 + (crystalNormal[2] * adjust))) * (nx::core::constants::k_SqrtPiD / 2.0);
      sqCoord[1] =
          (crystalNormal[0] / fabs(crystalNormal[0])) * sqrt(2.0 * 1.0 * (1.0 + (crystalNormal[2] * adjust))) * ((2.0 / nx::core::constants::k_SqrtPiD) * atanf(crystalNormal[1] / crystalNormal[0]));
    }
    else
    {
      sqCoord[0] =
          (crystalNormal[1] / fabs(crystalNormal[1])) * sqrtf(2.0 * 1.0 * (1.0 + (crystalNormal[2] * adjust))) * ((2.0f / nx::core::constants::k_SqrtPiD) * atanf(crystalNormal[0] / crystalNormal[1]));
      sqCoord[1] = (crystalNormal[1] / fabs(crystalNormal[1])) * sqrtf(2.0 * 1.0 * (1.0 + (crystalNormal[2] * adjust))) * (nx::core::constants::k_SqrtPiD / 2.0);
    }
    return nhCheck;
  }
};

SizeGBCD::SizeGBCD(usize faceChunkSize, usize numMisoReps, float32 gbcdRes)
: m_gbcd_deltas(std::vector<float32>(5, 0))
, m_gbcd_limits(std::vector<float32>(10, 0))
, m_gbcd_sizes(std::vector<int32>(5, 0))
, m_gbcd_hemi_check(std::vector<bool>(faceChunkSize * numMisoReps, false))
, m_face_chunk_size(faceChunkSize)
, m_num_miso_reps(numMisoReps)
{
  initializeBinsWithValue(0);

  // Original Ranges from Dave R.
  // m_GBCDlimits[0] = 0.0f;
  // m_GBCDlimits[1] = cosf(1.0f*m_pi);
  // m_GBCDlimits[2] = 0.0f;
  // m_GBCDlimits[3] = 0.0f;
  // m_GBCDlimits[4] = cosf(1.0f*m_pi);
  // m_GBCDlimits[5] = 2.0f*m_pi;
  // m_GBCDlimits[6] = cosf(0.0f);
  // m_GBCDlimits[7] = 2.0f*m_pi;
  // m_GBCDlimits[8] = 2.0f*m_pi;
  // m_GBCDlimits[9] = cosf(0.0f);

  m_gbcd_limits[0] = 0.0f;
  m_gbcd_limits[1] = 0.0f;
  m_gbcd_limits[2] = 0.0f;
  m_gbcd_limits[3] = 0.0f;
  m_gbcd_limits[4] = 0.0f;
  m_gbcd_limits[5] = constants::k_PiOver2D;
  m_gbcd_limits[6] = 1.0f;
  m_gbcd_limits[7] = constants::k_PiOver2D;
  m_gbcd_limits[8] = 1.0f;
  m_gbcd_limits[9] = constants::k_2PiD;

  float32 binSize = static_cast<float32>(gbcdRes * constants::k_PiOver180D);
  float32 binSize2 = static_cast<float32>(binSize * (2.0 / constants::k_PiD));
  m_gbcd_deltas[0] = binSize;
  m_gbcd_deltas[1] = binSize2;
  m_gbcd_deltas[2] = binSize;
  m_gbcd_deltas[3] = binSize2;
  m_gbcd_deltas[4] = binSize;

  m_gbcd_sizes[0] = static_cast<int32>(std::lround((m_gbcd_limits[5] - m_gbcd_limits[0]) / m_gbcd_deltas[0]));
  m_gbcd_sizes[1] = static_cast<int32>(std::lround((m_gbcd_limits[6] - m_gbcd_limits[1]) / m_gbcd_deltas[1]));
  m_gbcd_sizes[2] = static_cast<int32>(std::lround((m_gbcd_limits[7] - m_gbcd_limits[2]) / m_gbcd_deltas[2]));
  m_gbcd_sizes[3] = static_cast<int32>(std::lround((m_gbcd_limits[8] - m_gbcd_limits[3]) / m_gbcd_deltas[3]));
  m_gbcd_sizes[4] = static_cast<int32>(std::lround((m_gbcd_limits[9] - m_gbcd_limits[4]) / m_gbcd_deltas[4]));

  // The square projection defines the last two GBCD dimensions.
  float32 totalNormalBins = static_cast<float32>(m_gbcd_sizes[3] * m_gbcd_sizes[4]);
  m_gbcd_sizes[3] = static_cast<int32>(std::lround(std::sqrt(totalNormalBins)));
  m_gbcd_sizes[4] = static_cast<int32>(std::lround(std::sqrt(totalNormalBins)));
  m_gbcd_limits[3] = -sqrtf(constants::k_PiOver2D);
  m_gbcd_limits[4] = -sqrtf(constants::k_PiOver2D);
  m_gbcd_limits[8] = sqrtf(constants::k_PiOver2D);
  m_gbcd_limits[9] = sqrtf(constants::k_PiOver2D);
  m_gbcd_deltas[3] = (m_gbcd_limits[8] - m_gbcd_limits[3]) / float32(m_gbcd_sizes[3]);
  m_gbcd_deltas[4] = (m_gbcd_limits[9] - m_gbcd_limits[4]) / float32(m_gbcd_sizes[4]);
}

void SizeGBCD::initializeBinsWithValue(int32 value)
{
  m_gbcd_bins = std::vector<int32>(m_face_chunk_size * m_num_miso_reps, value);
}

ComputeGBCD::ComputeGBCD(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ComputeGBCDInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& ComputeGBCD::getCancel()
{
  return m_ShouldCancel;
}

Result<> ComputeGBCD::operator()()
{
  auto& eulerAngles = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->feature_euler_angles_array_path);
  auto& phases = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_phases_array_path);
  auto& crystalStructures = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
  auto& faceLabels = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->surface_mesh_face_labels_array_path);
  auto& faceNormals = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->surface_mesh_face_normals_array_path);
  auto& faceAreas = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->surface_mesh_face_areas_array_path);

  auto& gbcd = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->gbcd_array_name);

  // Nonnegative Face Labels index the Feature-level arrays, which preflight requires to have equal tuple counts.
  Result<> validateResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->feature_phases_array_path, faceLabels, true, m_MessageHandler, &m_ShouldCancel);
  if(validateResult.invalid())
  {
    return validateResult;
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  // Triangle labels access feature data in random order.
  const usize numEulerElements = eulerAngles.getSize();
  std::vector<float32> eulersCache(numEulerElements);
  if(Result<> ioResult = eulerAngles.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(eulersCache.data(), numEulerElements)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  const usize numPhaseElements = phases.getSize();
  std::vector<int32> phasesCache(numPhaseElements);
  if(Result<> ioResult = phases.getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(phasesCache.data(), numPhaseElements)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  auto totalPhasesResult = ResolveTupleCount(crystalStructures.getNumberOfTuples(), crystalStructures.getName());
  if(totalPhasesResult.invalid())
  {
    return ConvertResult(std::move(totalPhasesResult));
  }
  const usize totalPhases = totalPhasesResult.value();
  std::vector<uint32> crystalStructuresCache(totalPhases);
  if(Result<> ioResult = crystalStructures.getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint32>(crystalStructuresCache.data(), totalPhases)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }
  const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();
  auto totalFacesResult = ResolveTupleCount(faceLabels.getNumberOfTuples(), faceLabels.getName());
  if(totalFacesResult.invalid())
  {
    return ConvertResult(std::move(totalFacesResult));
  }
  const usize totalFaces = totalFacesResult.value();
  usize triangleChunkSize = 50000;

  triangleChunkSize = std::min(totalFaces, triangleChunkSize);
  SizeGBCD sizeGbcd(triangleChunkSize, k_NumMisoReps, m_InputValues->gbcd_res);
  int32 totalGBCDBins = sizeGbcd.m_gbcd_sizes[0] * sizeGbcd.m_gbcd_sizes[1] * sizeGbcd.m_gbcd_sizes[2] * sizeGbcd.m_gbcd_sizes[3] * sizeGbcd.m_gbcd_sizes[4] * 2;

  const IFilter::MessageHandler& messageHandler = m_MessageHandler;

  std::vector<float64> totalFaceArea(totalPhases, 0.0);
  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(totalFaces, "Calculating GBCD (Phase 1/2)");

  // Pre-allocate chunk buffers for triangle-level arrays (reused each iteration)
  const auto& labelsStore = faceLabels.getDataStoreRef();
  const auto& normalsStore = faceNormals.getDataStoreRef();
  const auto& areasStore = faceAreas.getDataStoreRef();
  std::vector<int32> labelsBuf(triangleChunkSize * 2);
  std::vector<float64> normalsBuf(triangleChunkSize * 3);
  std::vector<float64> areasBuf(triangleChunkSize);

  // The accumulator holds every phase, even when the output is stored on disk.
  const usize gbcdTotalElements = gbcd.getSize();
  std::vector<float64> gbcdBuf(gbcdTotalElements, 0.0);

  for(usize i = 0; i < totalFaces; i = i + triangleChunkSize)
  {
    if(getCancel())
    {
      return {};
    }

    if(i + triangleChunkSize >= totalFaces)
    {
      triangleChunkSize = totalFaces - i;
    }
    sizeGbcd.initializeBinsWithValue(-1);
    sizeGbcd.m_gbcd_hemi_check.assign(sizeGbcd.m_gbcd_hemi_check.size(), false);

    // Bulk-read this chunk of triangle data (labels, normals, areas).
    // The parallel worker indexes these local buffers from zero.
    if(Result<> ioResult = labelsStore.copyIntoBuffer(i * 2, nonstd::span<int32>(labelsBuf.data(), triangleChunkSize * 2)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
    if(Result<> ioResult = normalsStore.copyIntoBuffer(i * 3, nonstd::span<float64>(normalsBuf.data(), triangleChunkSize * 3)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
    if(Result<> ioResult = areasStore.copyIntoBuffer(i, nonstd::span<float64>(areasBuf.data(), triangleChunkSize)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }

    for(usize chunkFaceIdx = 0; chunkFaceIdx < triangleChunkSize; chunkFaceIdx++)
    {
      const int32 firstFeatureIdx = labelsBuf[chunkFaceIdx * 2];
      const int32 secondFeatureIdx = labelsBuf[chunkFaceIdx * 2 + 1];
      if(firstFeatureIdx < 0 || secondFeatureIdx < 0)
      {
        continue;
      }
      const int32 currentPhaseIdx = phasesCache[firstFeatureIdx];
      const int32 neighborFeaturePhaseIdx = phasesCache[secondFeatureIdx];
      if(currentPhaseIdx <= 0 || currentPhaseIdx != neighborFeaturePhaseIdx)
      {
        continue;
      }
      if(static_cast<usize>(currentPhaseIdx) >= totalPhases)
      {
        return MakeErrorResult(
            -75000,
            fmt::format(
                "Feature Phases array '{}' has value {} at Feature index {}, referenced by face {}, but Crystal Structures array '{}' contains {} tuples. Valid positive Phase indices are in [1, {}).",
                m_InputValues->feature_phases_array_path.toString(), currentPhaseIdx, firstFeatureIdx, i + chunkFaceIdx, m_InputValues->crystal_structures_array_path.toString(), totalPhases,
                totalPhases));
      }
      const uint32 currentLaueIndex = crystalStructuresCache[currentPhaseIdx];
      if(currentLaueIndex >= orientationOps.size())
      {
        return MakeErrorResult(-75001, fmt::format("Crystal Structures array '{}' has value {} at Phase index {}, but only {} Laue operations are available. Valid Laue indices are in [0, {}).",
                                                   m_InputValues->crystal_structures_array_path.toString(), currentLaueIndex, currentPhaseIdx, orientationOps.size(), orientationOps.size()));
      }
    }

    ParallelDataAlgorithm parallelTask;
    parallelTask.setRange(0, triangleChunkSize);
    parallelTask.execute(CalculateGBCDImpl(k_NumMisoReps, labelsBuf.data(), normalsBuf.data(), eulersCache.data(), phasesCache.data(), crystalStructuresCache.data(), sizeGbcd));

    if(getCancel())
    {
      return {};
    }

    for(usize j = 0; j < triangleChunkSize; j++)
    {
      float64 area = areasBuf[j];
      int32 feature = labelsBuf[2 * j];
      if(feature < 0)
      {
        continue;
      }
      int32 phase = phasesCache[feature];
      for(usize k = 0; k < k_NumMisoReps; k++)
      {
        usize gbcdBinIdx = (j * k_NumMisoReps) + k;

        if(sizeGbcd.m_gbcd_bins[gbcdBinIdx] >= 0)
        {
          int32 hemisphere = 0;
          if(!sizeGbcd.m_gbcd_hemi_check[gbcdBinIdx])
          {
            hemisphere = 1;
          }
          // At 2 degrees, the phase 2 offset exceeds int32 even though each phase fits.
          const usize phaseOffset = static_cast<usize>(phase) * static_cast<usize>(totalGBCDBins);
          const usize gbcdIdx = phaseOffset + (2 * sizeGbcd.m_gbcd_bins[gbcdBinIdx] + hemisphere);
          gbcdBuf[gbcdIdx] += area;
          totalFaceArea[phase] += area;
        }
      }
    }
    progressThrottle.updatePercent(std::min(i + triangleChunkSize, totalFaces));
  }

  progressThrottle.reset(gbcdTotalElements, "Normalizing GBCD (Phase 2/2)");

  // Normalize the GBCD histogram to MRD (multiples of random distribution)
  // in the local buffer, then bulk-write the final result to the DataStore.
  for(usize i = 0; i < totalPhases; i++)
  {
    const usize kPhaseShift = i * static_cast<usize>(totalGBCDBins);
    const float64 kMrdFactor = static_cast<float64>(totalGBCDBins) / totalFaceArea[i];
    for(usize j = 0; j < static_cast<usize>(totalGBCDBins); j++)
    {
      gbcdBuf[kPhaseShift + j] *= kMrdFactor;
    }
    if(i + 1 < totalPhases)
    {
      progressThrottle.updatePercent((i + 1) * static_cast<usize>(totalGBCDBins));
    }
  }
  // Single bulk-write of the normalized GBCD histogram to the output DataStore
  if(Result<> ioResult = gbcd.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float64>(gbcdBuf.data(), gbcdTotalElements)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  progressThrottle.updatePercent(gbcdTotalElements);
  return {};
}
