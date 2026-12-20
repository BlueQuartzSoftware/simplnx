#include "ComputeGBCDPoleFigureScanline.hpp"

#include "ComputeGBCDPoleFigureDirect.hpp" // for ComputeGBCDPoleFigureInputValues

#include "OrientationAnalysis/utilities/OrientationUtilities.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/ParallelData2DAlgorithm.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <EbsdLib/Core/Orientation.hpp>
#include <EbsdLib/LaueOps/LaueOps.h>
#include <EbsdLib/Orientation/OrientationFwd.hpp>
#include <utility>

using namespace nx::core;

namespace
{
/**
 * @class ComputeGBCDPoleFigureImpl
 * @brief Computes one cached GBCD pole-figure page.
 *
 * Each parallel range reads immutable local metadata and phase data. It writes a disjoint page
 * range. It does not access a DataArray or DataStore.
 */
class ComputeGBCDPoleFigureImpl
{
private:
  float64* m_PoleFigure;
  std::array<int32, 2> m_Dimensions;
  ebsdlib::LaueOps::Pointer m_OrientOps;
  const std::vector<float32>& m_GbcdDeltas;
  const std::vector<float32>& m_GbcdLimits;
  const std::vector<int32>& m_GbcdSizes;
  const float64* m_Gbcd;
  int32 m_PhaseOfInterest = 0;
  const std::vector<float32>& m_MisorientationRotation;
  std::array<float64, 3> m_NormalizedAxis = {};
  usize m_OutputOffset = 0;

public:
  ComputeGBCDPoleFigureImpl(float64* poleFigurePtr, const std::array<int32, 2>& dimensions, ebsdlib::LaueOps::Pointer orientOps, const std::vector<float32>& gbcdDeltasArray,
                            const std::vector<float32>& gbcdLimitsArray, const std::vector<int32>& gbcdSizesArray, const float64* gbcdPtr, int32 phaseOfInterest,
                            const std::vector<float32>& misorientationRotation, const std::array<float64, 3>& normalizedAxis, usize outputOffset)
  : m_PoleFigure(poleFigurePtr)
  , m_Dimensions(dimensions)
  , m_OrientOps(std::move(orientOps))
  , m_GbcdDeltas(gbcdDeltasArray)
  , m_GbcdLimits(gbcdLimitsArray)
  , m_GbcdSizes(gbcdSizesArray)
  , m_Gbcd(gbcdPtr)
  , m_PhaseOfInterest(phaseOfInterest)
  , m_MisorientationRotation(misorientationRotation)
  , m_NormalizedAxis(normalizedAxis)
  , m_OutputOffset(outputOffset)
  {
  }
  ~ComputeGBCDPoleFigureImpl() = default;

  ComputeGBCDPoleFigureImpl(const ComputeGBCDPoleFigureImpl&) = default;
  ComputeGBCDPoleFigureImpl(ComputeGBCDPoleFigureImpl&&) noexcept = default;
  ComputeGBCDPoleFigureImpl& operator=(const ComputeGBCDPoleFigureImpl&) = delete;
  ComputeGBCDPoleFigureImpl& operator=(ComputeGBCDPoleFigureImpl&&) noexcept = delete;

  void generate(usize xStart, usize xEnd, usize yStart, usize yEnd) const
  {
    ebsdlib::Matrix3X1<float32> vec = {0.0f, 0.0f, 0.0f};
    ebsdlib::Matrix3X1<float32> vec2 = {0.0f, 0.0f, 0.0f};
    ebsdlib::Matrix3X1<float32> rotNormal = {0.0f, 0.0f, 0.0f};
    ebsdlib::Matrix3X1<float32> rotNormal2 = {0.0f, 0.0f, 0.0f};
    std::array<float32, 2> sqCoord = {0.0f, 0.0f};
    ebsdlib::Matrix3X3<float32> dg1;
    ebsdlib::Matrix3X3<float32> dg2;
    ebsdlib::Matrix3X3<float32> sym1;
    ebsdlib::Matrix3X3<float32> sym2;
    ebsdlib::Matrix3X3<float32> sym2t;

    float32 misAngle = m_MisorientationRotation[0] * nx::core::constants::k_PiOver180F;
    const std::array<float64, 3>& normAxis = m_NormalizedAxis;
    ebsdlib::Matrix3X3<float32> dg =
        ebsdlib::AxisAngleFType(static_cast<float32>(normAxis[0]), static_cast<float32>(normAxis[1]), static_cast<float32>(normAxis[2]), misAngle).toOrientationMatrix().toGMatrix();
    ebsdlib::Matrix3X3<float32> dgt = dg.transpose();

    int32 nSym = static_cast<int32>(m_OrientOps->getNumSymOps());

    int32 xPoints = m_Dimensions[0];
    int32 yPoints = m_Dimensions[1];
    int32 xPointsHalf = xPoints / 2;
    int32 yPointsHalf = yPoints / 2;
    float32 xRes = 2.0f / float32(xPoints);
    float32 yRes = 2.0f / float32(yPoints);
    // The middle pixel of an odd grid lies at zero. On an even grid zero lies between pixels.
    const float32 xCenterOffset = xPoints % 2 == 0 ? xRes * 0.5F : 0.0F;
    const float32 yCenterOffset = yPoints % 2 == 0 ? yRes * 0.5F : 0.0F;
    bool nhCheck = false;
    int32 hemisphere = 0;

    int32 shift1 = m_GbcdSizes[0];
    int32 shift2 = m_GbcdSizes[0] * m_GbcdSizes[1];
    int32 shift3 = m_GbcdSizes[0] * m_GbcdSizes[1] * m_GbcdSizes[2];
    int32 shift4 = m_GbcdSizes[0] * m_GbcdSizes[1] * m_GbcdSizes[2] * m_GbcdSizes[3];

    for(int32 k = static_cast<int32>(yStart); k < yEnd; k++)
    {
      for(int32 l = static_cast<int32>(xStart); l < xEnd; l++)
      {
        const float32 x = static_cast<float32>(l - xPointsHalf) * xRes + xCenterOffset;
        const float32 y = static_cast<float32>(k - yPointsHalf) * yRes + yCenterOffset;

        if((x * x + y * y) <= 1.0)
        {
          float64 sum = 0.0;
          int32 count = 0;
          vec[2] = -((x * x + y * y) - 1) / ((x * x + y * y) + 1);
          vec[0] = x * (1 + vec[2]);
          vec[1] = y * (1 + vec[2]);
          vec2 = dgt * vec;

          for(int32 i = 0; i < nSym; i++)
          {
            sym1 = m_OrientOps->getMatSymOpF(i);
            for(int32 j = 0; j < nSym; j++)
            {
              sym2 = m_OrientOps->getMatSymOpF(j);
              sym2t = sym2.transpose();
              dg1 = dg * sym2t;
              dg2 = sym1 * dg1;

              ebsdlib::EulerFType misEuler1 = ebsdlib::OrientationMatrixFType(dg2).toEuler();
              if(misEuler1[0] < nx::core::constants::k_PiOver2F && misEuler1[1] < nx::core::constants::k_PiOver2F && misEuler1[2] < nx::core::constants::k_PiOver2F)
              {
                misEuler1[1] = cosf(misEuler1[1]);
                auto location1 = static_cast<int32>((misEuler1[0] - m_GbcdLimits[0]) / m_GbcdDeltas[0]);
                auto location2 = static_cast<int32>((misEuler1[1] - m_GbcdLimits[1]) / m_GbcdDeltas[1]);
                auto location3 = static_cast<int32>((misEuler1[2] - m_GbcdLimits[2]) / m_GbcdDeltas[2]);
                rotNormal = sym1 * vec;
                nhCheck = GetSquareCoord(rotNormal.data(), sqCoord.data());
                auto location4 = static_cast<int32>((sqCoord[0] - m_GbcdLimits[3]) / m_GbcdDeltas[3]);
                auto location5 = static_cast<int32>((sqCoord[1] - m_GbcdLimits[4]) / m_GbcdDeltas[4]);
                if(location1 >= 0 && location2 >= 0 && location3 >= 0 && location4 >= 0 && location5 >= 0 && location1 < m_GbcdSizes[0] && location2 < m_GbcdSizes[1] && location3 < m_GbcdSizes[2] &&
                   location4 < m_GbcdSizes[3] && location5 < m_GbcdSizes[4])
                {
                  hemisphere = 0;
                  if(!nhCheck)
                  {
                    hemisphere = 1;
                  }
                  sum += m_Gbcd[2 * ((location5 * shift4) + (location4 * shift3) + (location3 * shift2) + (location2 * shift1) + location1) + hemisphere];
                  count++;
                }
              }

              dg1 = dgt * sym2;
              dg2 = sym1 * dg1;
              misEuler1 = ebsdlib::OrientationMatrixFType(dg2).toEuler();
              if(misEuler1[0] < nx::core::constants::k_PiOver2D && misEuler1[1] < nx::core::constants::k_PiOver2F && misEuler1[2] < nx::core::constants::k_PiOver2F)
              {
                misEuler1[1] = cosf(misEuler1[1]);
                auto location1 = static_cast<int32>((misEuler1[0] - m_GbcdLimits[0]) / m_GbcdDeltas[0]);
                auto location2 = static_cast<int32>((misEuler1[1] - m_GbcdLimits[1]) / m_GbcdDeltas[1]);
                auto location3 = static_cast<int32>((misEuler1[2] - m_GbcdLimits[2]) / m_GbcdDeltas[2]);
                rotNormal2 = sym1 * vec2;
                nhCheck = GetSquareCoord(rotNormal2.data(), sqCoord.data());
                auto location4 = static_cast<int32>((sqCoord[0] - m_GbcdLimits[3]) / m_GbcdDeltas[3]);
                auto location5 = static_cast<int32>((sqCoord[1] - m_GbcdLimits[4]) / m_GbcdDeltas[4]);
                if(location1 >= 0 && location2 >= 0 && location3 >= 0 && location4 >= 0 && location5 >= 0 && location1 < m_GbcdSizes[0] && location2 < m_GbcdSizes[1] && location3 < m_GbcdSizes[2] &&
                   location4 < m_GbcdSizes[3] && location5 < m_GbcdSizes[4])
                {
                  hemisphere = 0;
                  if(!nhCheck)
                  {
                    hemisphere = 1;
                  }
                  sum += m_Gbcd[2 * ((location5 * shift4) + (location4 * shift3) + (location3 * shift2) + (location2 * shift1) + location1) + hemisphere];
                  count++;
                }
              }
            }
          }
          if(count > 0)
          {
            m_PoleFigure[(static_cast<usize>(k) * static_cast<usize>(xPoints)) + static_cast<usize>(l) - m_OutputOffset] = sum / float32(count);
          }
        }
      }
    }
  }

  void operator()(const Range2D& r) const
  {
    generate(r.minCol(), r.maxCol(), r.minRow(), r.maxRow());
  }

private:
  static bool GetSquareCoord(float32* crystalNormal, float32* sqCoord)
  {
    bool nhCheck = false;
    float32 adjust = 1.0;
    if(crystalNormal[2] >= 0.0)
    {
      adjust = -1.0;
      nhCheck = true;
    }
    // The north and south poles map to the center of their respective Lambert squares.
    if(crystalNormal[0] == 0.0F && crystalNormal[1] == 0.0F)
    {
      sqCoord[0] = 0.0F;
      sqCoord[1] = 0.0F;
      return nhCheck;
    }
    if(fabsf(crystalNormal[0]) >= fabsf(crystalNormal[1]))
    {
      sqCoord[0] = (crystalNormal[0] / fabsf(crystalNormal[0])) * sqrtf(2.0f * 1.0f * (1.0f + (crystalNormal[2] * adjust))) * (nx::core::constants::k_SqrtPiF / 2.0f);
      sqCoord[1] = (crystalNormal[0] / fabsf(crystalNormal[0])) * sqrtf(2.0f * 1.0f * (1.0f + (crystalNormal[2] * adjust))) *
                   ((2.0f / nx::core::constants::k_SqrtPiF) * atanf(crystalNormal[1] / crystalNormal[0]));
    }
    else
    {
      sqCoord[0] = (crystalNormal[1] / fabsf(crystalNormal[1])) * sqrtf(2.0f * 1.0f * (1.0f + (crystalNormal[2] * adjust))) *
                   ((2.0f / nx::core::constants::k_SqrtPiF) * atanf(crystalNormal[0] / crystalNormal[1]));
      sqCoord[1] = (crystalNormal[1] / fabsf(crystalNormal[1])) * sqrtf(2.0f * 1.0f * (1.0f + (crystalNormal[2] * adjust))) * (nx::core::constants::k_SqrtPiF / 2.0f);
    }
    return nhCheck;
  }
};

} // namespace

// -----------------------------------------------------------------------------
ComputeGBCDPoleFigureScanline::ComputeGBCDPoleFigureScanline(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                             ComputeGBCDPoleFigureInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& ComputeGBCDPoleFigureScanline::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ComputeGBCDPoleFigureScanline::operator()()
{
  const std::vector<float32>& misorientationRotation = m_InputValues->misorientation_rotation;
  const std::optional<std::array<float64, 3>> normalizedAxis = orientation_utilities::NormalizeDirection(misorientationRotation[1], misorientationRotation[2], misorientationRotation[3]);
  if(!normalizedAxis.has_value())
  {
    // Preflight already rejects this axis. Return the same error in case execute runs without it.
    return ComputeGBCDPoleFigureDirect::ValidateMisorientationAxis(misorientationRotation);
  }

  auto& gbcd = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->gbcd_array_path);
  auto& crystalStructures = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
  DataPath cellIntensityArrayPath = m_InputValues->image_geometry_path.createChildPath(m_InputValues->cell_attribute_matrix_name).createChildPath(m_InputValues->cell_intensity_array_name);
  auto& poleFigure = m_DataStructure.getDataRefAs<Float64ArrayType>(cellIntensityArrayPath);

  // Cache the small ensemble array before parallel page calculations.
  const usize numCrystalStructures = crystalStructures.getSize();
  auto crystalStructuresCache = std::make_unique<uint32[]>(numCrystalStructures);
  if(Result<> result = crystalStructures.getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint32>(crystalStructuresCache.get(), numCrystalStructures)); result.invalid())
  {
    return result;
  }

  const int32 phaseIdx = m_InputValues->phase_of_interest;
  auto numGbcdPhasesResult = ResolveTupleCount(gbcd.getNumberOfTuples(), gbcd.getName());
  if(numGbcdPhasesResult.invalid())
  {
    return ConvertResult(std::move(numGbcdPhasesResult));
  }
  const usize numGbcdPhases = numGbcdPhasesResult.value();
  if(phaseIdx <= 0 || static_cast<usize>(phaseIdx) >= numGbcdPhases || static_cast<usize>(phaseIdx) >= numCrystalStructures)
  {
    return MakeErrorResult(-34643,
                           fmt::format("Phase of Interest {} cannot index GBCD array '{}' with {} tuples and Crystal Structures array '{}' with {} tuples. Valid Phase indices must be positive and "
                                       "present in both arrays.",
                                       phaseIdx, m_InputValues->gbcd_array_path.toString(), numGbcdPhases, m_InputValues->crystal_structures_array_path.toString(), numCrystalStructures));
  }
  const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();
  const uint32 currentLaueIndex = crystalStructuresCache[phaseIdx];
  if(currentLaueIndex >= orientationOps.size())
  {
    return MakeErrorResult(-34644, fmt::format("Crystal Structures array '{}' has value {} at Phase index {}, but only {} Laue operations are available. Valid Laue indices are in [0, {}).",
                                               m_InputValues->crystal_structures_array_path.toString(), currentLaueIndex, phaseIdx, orientationOps.size(), orientationOps.size()));
  }

  std::vector<float32> gbcdDeltas(5, 0);
  std::vector<float32> gbcdLimits(10, 0);
  std::vector<int32> gbcdSizes(5, 0);

  // These limits define the five-dimensional GBCD parameter domain.
  gbcdLimits[0] = 0.0f;
  gbcdLimits[1] = 0.0f;
  gbcdLimits[2] = 0.0f;
  gbcdLimits[3] = 0.0f;
  gbcdLimits[4] = 0.0f;
  gbcdLimits[5] = constants::k_PiOver2D;
  gbcdLimits[6] = 1.0f;
  gbcdLimits[7] = constants::k_PiOver2D;
  gbcdLimits[8] = 1.0f;
  gbcdLimits[9] = constants::k_2PiD;

  // Boundary-normal coordinates use the Lambert equal-area square.
  gbcdLimits[3] = -sqrtf(constants::k_PiOver2D);
  gbcdLimits[4] = -sqrtf(constants::k_PiOver2D);
  gbcdLimits[8] = sqrtf(constants::k_PiOver2D);
  gbcdLimits[9] = sqrtf(constants::k_PiOver2D);

  ShapeType cDims = gbcd.getComponentShape();

  gbcdSizes[0] = static_cast<int32>(cDims[0]);
  gbcdSizes[1] = static_cast<int32>(cDims[1]);
  gbcdSizes[2] = static_cast<int32>(cDims[2]);
  gbcdSizes[3] = static_cast<int32>(cDims[3]);
  gbcdSizes[4] = static_cast<int32>(cDims[4]);

  gbcdDeltas[0] = (gbcdLimits[5] - gbcdLimits[0]) / static_cast<float32>(gbcdSizes[0]);
  gbcdDeltas[1] = (gbcdLimits[6] - gbcdLimits[1]) / static_cast<float32>(gbcdSizes[1]);
  gbcdDeltas[2] = (gbcdLimits[7] - gbcdLimits[2]) / static_cast<float32>(gbcdSizes[2]);
  gbcdDeltas[3] = (gbcdLimits[8] - gbcdLimits[3]) / static_cast<float32>(gbcdSizes[3]);
  gbcdDeltas[4] = (gbcdLimits[9] - gbcdLimits[4]) / static_cast<float32>(gbcdSizes[4]);

  int64 totalGbcdBins = static_cast<int64>(gbcdSizes[0]) * gbcdSizes[1] * gbcdSizes[2] * gbcdSizes[3] * gbcdSizes[4] * 2;

  // Read only the contiguous phase slice required by this pole figure.
  const usize phaseOffset = static_cast<usize>(m_InputValues->phase_of_interest) * static_cast<usize>(totalGbcdBins);
  auto gbcdPhaseCache = std::make_unique<float64[]>(static_cast<usize>(totalGbcdBins));
  if(Result<> result = gbcd.getDataStoreRef().copyIntoBuffer(phaseOffset, nonstd::span<float64>(gbcdPhaseCache.get(), static_cast<usize>(totalGbcdBins))); result.invalid())
  {
    return result;
  }

  const ebsdlib::LaueOps::Pointer& orientOps = orientationOps[currentLaueIndex];

  int32 xPoints = m_InputValues->output_image_dimension;
  int32 yPoints = m_InputValues->output_image_dimension;

  // A full-width row band bounds staging memory and gives each worker a disjoint page range.
  constexpr usize k_TargetPagePixels = 131072;
  const usize xPointCount = static_cast<usize>(xPoints);
  const usize yPointCount = static_cast<usize>(yPoints);
  const usize rowsPerPage = std::max<usize>(1, k_TargetPagePixels / xPointCount);
  auto poleFigurePage = std::make_unique<float64[]>(rowsPerPage * xPointCount);

  ThrottledMessageHandler progressThrottle(m_MessageHandler);
  m_MessageHandler.sendInfoMessage("Computing GBCD Pole Figure Rows");
  progressThrottle.reset(yPointCount, "Computing GBCD Pole Figure Rows");
  for(usize yOffset = 0; yOffset < yPointCount; yOffset += rowsPerPage)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    const usize rowCount = std::min(rowsPerPage, yPointCount - yOffset);
    const usize pageSize = rowCount * xPointCount;
    const usize outputOffset = yOffset * xPointCount;
    std::fill_n(poleFigurePage.get(), pageSize, 0.0);

    ParallelData2DAlgorithm dataAlg;
    dataAlg.setRange(0, xPoints, yOffset, yOffset + rowCount);
    dataAlg.execute(ComputeGBCDPoleFigureImpl(poleFigurePage.get(), {xPoints, yPoints}, orientOps, gbcdDeltas, gbcdLimits, gbcdSizes, gbcdPhaseCache.get(), 0, m_InputValues->misorientation_rotation,
                                              *normalizedAxis, outputOffset));

    if(Result<> result = poleFigure.getDataStoreRef().copyFromBuffer(outputOffset, nonstd::span<const float64>(poleFigurePage.get(), pageSize)); result.invalid())
    {
      return result;
    }
    progressThrottle.updateCount(yOffset + rowCount);
  }

  return {};
}
