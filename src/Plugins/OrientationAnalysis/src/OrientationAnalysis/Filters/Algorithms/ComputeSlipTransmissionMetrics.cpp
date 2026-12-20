#include "ComputeSlipTransmissionMetrics.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>
#include <EbsdLib/EbsdLibVersion.h>
#include <EbsdLib/LaueOps/LaueOps.h>
#include <EbsdLib/Orientation/Quaternion.hpp>

#include <array>

using namespace nx::core;

// -----------------------------------------------------------------------------
ComputeSlipTransmissionMetrics::ComputeSlipTransmissionMetrics(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                               ComputeSlipTransmissionMetricsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& ComputeSlipTransmissionMetrics::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ComputeSlipTransmissionMetrics::operator()()
{
  const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();

  const auto& avgQuatsArrayRef = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->avg_quats_array_path);
  const auto& featurePhasesArrayRef = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_phases_array_path);
  const auto& crystalStructuresArrayRef = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);

  auto totalFeaturesResult = ResolveTupleCount(featurePhasesArrayRef.getNumberOfTuples(), featurePhasesArrayRef.getName());
  if(totalFeaturesResult.invalid())
  {
    return ConvertResult(std::move(totalFeaturesResult));
  }
  const usize totalFeatures = totalFeaturesResult.value();
  auto numCrystalStructuresResult = ResolveTupleCount(crystalStructuresArrayRef.getNumberOfTuples(), crystalStructuresArrayRef.getName());
  if(numCrystalStructuresResult.invalid())
  {
    return ConvertResult(std::move(numCrystalStructuresResult));
  }
  const usize numCrystalStructures = numCrystalStructuresResult.value();

  auto& neighborList = m_DataStructure.getDataRefAs<Int32NeighborListType>(m_InputValues->neighbor_list_array_path);

  // NeighborList entries index the Feature-level arrays, which preflight requires to have equal tuple counts.
  Result<> validateResult = ValidateNeighborListToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->feature_phases_array_path, neighborList, m_MessageHandler, &m_ShouldCancel);
  if(validateResult.invalid())
  {
    return validateResult;
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  std::vector<std::vector<float32>> f1Lists(totalFeatures);
  std::vector<std::vector<float32>> f1sPtLists(totalFeatures);
  std::vector<std::vector<float32>> f7Lists(totalFeatures);
  std::vector<std::vector<float32>> mPrimeLists(totalFeatures);

  std::array<float64, 3> ld = {0.0, 0.0, 1.0};

  bool emitLaueClassWarning = false;

  for(usize featureIdx = 1; featureIdx < totalFeatures; featureIdx++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    const usize listLength = neighborList[featureIdx].size();
    f1Lists[featureIdx].assign(listLength, 0.0F);
    f1sPtLists[featureIdx].assign(listLength, 0.0F);
    f7Lists[featureIdx].assign(listLength, 0.0F);
    mPrimeLists[featureIdx].assign(listLength, 0.0F);
    for(usize neighborIdx = 0; neighborIdx < listLength; neighborIdx++)
    {
      const int32 neighborFeatureIdx = neighborList[featureIdx][neighborIdx];
      const ebsdlib::QuatD q1(avgQuatsArrayRef[featureIdx * 4], avgQuatsArrayRef[featureIdx * 4 + 1], avgQuatsArrayRef[featureIdx * 4 + 2], avgQuatsArrayRef[featureIdx * 4 + 3]);
      const ebsdlib::QuatD q2(avgQuatsArrayRef[static_cast<usize>(neighborFeatureIdx) * 4], avgQuatsArrayRef[neighborFeatureIdx * 4 + 1], avgQuatsArrayRef[neighborFeatureIdx * 4 + 2],
                              avgQuatsArrayRef[neighborFeatureIdx * 4 + 3]);

      const int32 currentPhaseIdx = featurePhasesArrayRef[featureIdx];
      const int32 neighborFeaturePhaseIdx = featurePhasesArrayRef[neighborFeatureIdx];

      float32 mPrime = 0.0F;
      float32 f1 = 0.0F;
      float32 f1sPt = 0.0F;
      float32 f7 = 0.0F;

      // Positive phase indices must be valid before the crystal structures are read.
      if(currentPhaseIdx > 0 || neighborFeaturePhaseIdx > 0)
      {
        if(currentPhaseIdx > 0 && static_cast<usize>(currentPhaseIdx) >= numCrystalStructures)
        {
          return MakeErrorResult(
              -94742, fmt::format("Feature Phases array '{}' has value {} at Feature index {}, but Crystal Structures array '{}' contains {} tuples. Valid positive Phase indices are in [1, {}).",
                                  m_InputValues->feature_phases_array_path.toString(), currentPhaseIdx, featureIdx, m_InputValues->crystal_structures_array_path.toString(), numCrystalStructures,
                                  numCrystalStructures));
        }
        if(neighborFeaturePhaseIdx > 0 && static_cast<usize>(neighborFeaturePhaseIdx) >= numCrystalStructures)
        {
          return MakeErrorResult(
              -94742,
              fmt::format("Feature Phases array '{}' has value {} at neighbor Feature index {}, but Crystal Structures array '{}' contains {} tuples. Valid positive Phase indices are in [1, {}).",
                          m_InputValues->feature_phases_array_path.toString(), neighborFeaturePhaseIdx, neighborFeatureIdx, m_InputValues->crystal_structures_array_path.toString(),
                          numCrystalStructures, numCrystalStructures));
        }
      }

      if(currentPhaseIdx > 0 && neighborFeaturePhaseIdx > 0)
      {
        const uint32 currentLaueIndex = crystalStructuresArrayRef[currentPhaseIdx];
        const uint32 neighborLaueIndex = crystalStructuresArrayRef[neighborFeaturePhaseIdx];
        if(currentLaueIndex == neighborLaueIndex && currentLaueIndex >= orientationOps.size())
        {
          return MakeErrorResult(-94743, fmt::format("Crystal Structures array '{}' has value {} at Phase index {}, but only {} Laue operations are available. Valid Laue indices are in [0, {}).",
                                                     m_InputValues->crystal_structures_array_path.toString(), currentLaueIndex, currentPhaseIdx, orientationOps.size(), orientationOps.size()));
        }
        if(currentLaueIndex == ebsdlib::CrystalStructure::Cubic_High && neighborLaueIndex == ebsdlib::CrystalStructure::Cubic_High)
        {
          mPrime = static_cast<float32>(orientationOps[currentLaueIndex]->getmPrime(q1, q2, ld.data()));
          f1 = static_cast<float32>(orientationOps[currentLaueIndex]->getF1(q1, q2, ld.data(), true));
          f1sPt = static_cast<float32>(orientationOps[currentLaueIndex]->getF1spt(q1, q2, ld.data(), true));
          f7 = static_cast<float32>(orientationOps[currentLaueIndex]->getF7(q1, q2, ld.data(), true));
        }
        else
        {
          emitLaueClassWarning = true;
        }
      }
      mPrimeLists[featureIdx][neighborIdx] = mPrime;
      f1Lists[featureIdx][neighborIdx] = f1;
      f1sPtLists[featureIdx][neighborIdx] = f1sPt;
      f7Lists[featureIdx][neighborIdx] = f7;
    }
  }

  auto& f1L = m_DataStructure.getDataRefAs<Float32NeighborListType>(m_InputValues->f1_list_array_name);
  auto& f1sptL = m_DataStructure.getDataRefAs<Float32NeighborListType>(m_InputValues->f1spt_list_array_name);
  auto& f7L = m_DataStructure.getDataRefAs<Float32NeighborListType>(m_InputValues->f7_list_array_name);
  auto& mPrimeL = m_DataStructure.getDataRefAs<Float32NeighborListType>(m_InputValues->m_prime_list_array_name);

  f1L.setLists(f1Lists);
  f1sptL.setLists(f1sPtLists);
  f7L.setLists(f7Lists);
  mPrimeL.setLists(mPrimeLists);

  // for(usize i = 1; i < totalFeatures; i++)
  //{
  //   Float32NeighborList::SharedVectorType f1L(new std::vector<float32>(F1Lists[i]));
  //   F1L.setList(static_cast<int32>(i), f1L);

  //  Float32NeighborList::SharedVectorType f1sptL(new std::vector<float32>(F1sPtLists[i]));
  //  F1sptL.setList(static_cast<int32>(i), f1sptL);

  //  Float32NeighborList::SharedVectorType f7L(new std::vector<float32>(F7Lists[i]));
  //  F7L.setList(static_cast<int32>(i), f7L);

  //  Float32NeighborList::SharedVectorType primeL(new std::vector<float32>(mPrimeLists[i]));
  //  mPrimeL.setList(static_cast<int32>(i), primeL);
  //}

  if(emitLaueClassWarning)
  {
    return MakeWarningVoidResult(-94739, "A Phase other than Cubic m-3m is being analyzed. This filter only works on Cubic m-3m Laue classes. Those Phases have a result of 0.0.");
  }

  return {};
}
