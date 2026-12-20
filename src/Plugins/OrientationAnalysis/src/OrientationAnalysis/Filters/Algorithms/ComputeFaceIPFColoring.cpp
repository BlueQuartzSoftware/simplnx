#include "ComputeFaceIPFColoring.hpp"
#include "OrientationTupleLookup.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/RgbColor.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>
#include <EbsdLib/LaueOps/CubicLowOps.h>
#include <EbsdLib/LaueOps/CubicOps.h>
#include <EbsdLib/LaueOps/HexagonalLowOps.h>
#include <EbsdLib/LaueOps/HexagonalOps.h>
#include <EbsdLib/LaueOps/LaueOps.h>
#include <EbsdLib/LaueOps/MonoclinicOps.h>
#include <EbsdLib/LaueOps/OrthoRhombicOps.h>
#include <EbsdLib/LaueOps/TetragonalLowOps.h>
#include <EbsdLib/LaueOps/TetragonalOps.h>
#include <EbsdLib/LaueOps/TriclinicOps.h>
#include <EbsdLib/LaueOps/TrigonalLowOps.h>
#include <EbsdLib/LaueOps/TrigonalOps.h>
#include <fmt/format.h>

#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
constexpr usize k_ValidationChunkTuples = 65536;

/**
 * @brief Validates positive Feature Phases referenced by either side of a face.
 * @param faceLabelsArrayRef Identifies the two Features adjacent to each face.
 * @param featurePhasesArrayRef Maps Feature indices to Phase indices.
 * @param crystalStructuresArrayRef Defines the valid Phase-index range.
 * @param inputValues Provides DataPaths for error diagnostics.
 * @return Success, or an error for invalid Phase indices or bulk I/O.
 */
Result<> ValidateReferencedFeaturePhases(const Int32ArrayType& faceLabelsArrayRef, const Int32ArrayType& featurePhasesArrayRef, const UInt32ArrayType& crystalStructuresArrayRef,
                                         const ComputeFaceIPFColoringInputValues& inputValues)
{
  auto numFeaturesResult = ResolveTupleCount(featurePhasesArrayRef.getNumberOfTuples(), featurePhasesArrayRef.getName());
  if(numFeaturesResult.invalid())
  {
    return ConvertResult(std::move(numFeaturesResult));
  }
  const usize numFeatures = numFeaturesResult.value();
  std::vector<int32> featurePhasesCache(numFeatures);
  if(Result<> readResult = featurePhasesArrayRef.getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(featurePhasesCache.data(), featurePhasesCache.size())); readResult.invalid())
  {
    return readResult;
  }

  auto numCrystalStructuresResult = ResolveTupleCount(crystalStructuresArrayRef.getNumberOfTuples(), crystalStructuresArrayRef.getName());
  if(numCrystalStructuresResult.invalid())
  {
    return ConvertResult(std::move(numCrystalStructuresResult));
  }
  const usize numCrystalStructures = numCrystalStructuresResult.value();
  const auto& faceLabelsStoreRef = faceLabelsArrayRef.getDataStoreRef();
  auto numFacesResult = ResolveTupleCount(faceLabelsArrayRef.getNumberOfTuples(), faceLabelsArrayRef.getName());
  if(numFacesResult.invalid())
  {
    return ConvertResult(std::move(numFacesResult));
  }
  const usize numFaces = numFacesResult.value();
  std::vector<int32> faceLabelsBuffer(k_ValidationChunkTuples * 2);
  for(usize faceOffset = 0; faceOffset < numFaces; faceOffset += k_ValidationChunkTuples)
  {
    const usize faceCount = std::min(k_ValidationChunkTuples, numFaces - faceOffset);
    if(Result<> readResult = faceLabelsStoreRef.copyIntoBuffer(faceOffset * 2, nonstd::span<int32>(faceLabelsBuffer.data(), faceCount * 2)); readResult.invalid())
    {
      return readResult;
    }

    for(usize chunkFaceIdx = 0; chunkFaceIdx < faceCount; chunkFaceIdx++)
    {
      for(usize faceSideIdx = 0; faceSideIdx < 2; faceSideIdx++)
      {
        const int32 featureIdx = faceLabelsBuffer[chunkFaceIdx * 2 + faceSideIdx];
        if(featureIdx <= 0)
        {
          continue;
        }
        const int32 currentPhaseIdx = featurePhasesCache[featureIdx];
        if(currentPhaseIdx > 0 && static_cast<usize>(currentPhaseIdx) >= numCrystalStructures)
        {
          return MakeErrorResult(-24341, fmt::format("Feature Phases array '{}' has value {} at Feature index {}, referenced by face {} side {}, but Crystal Structures array '{}' contains {} tuples. "
                                                     "Valid positive Phase indices are in [1, {}).",
                                                     inputValues.feature_phases_array_path.toString(), currentPhaseIdx, featureIdx, faceOffset + chunkFaceIdx, faceSideIdx,
                                                     inputValues.crystal_structures_array_path.toString(), numCrystalStructures, numCrystalStructures));
        }
      }
    }
  }
  return {};
}
} // namespace

/**
 * @class CalculateFaceIPFColorsImpl
 * @brief Calculates IPF colors for a contiguous range of surface-mesh faces.
 */
class CalculateFaceIPFColorsImpl
{
  const Int32ArrayType& m_FaceLabels;
  const Int32ArrayType& m_FeaturePhases;
  const Float64ArrayType& m_FaceNormals;
  const Float32ArrayType& m_FeatureEulerAngles;
  const UInt32ArrayType& m_CrystalStructures;
  UInt8ArrayType& m_FirstColors;
  UInt8ArrayType& m_SecondColors;
  ebsdlib::ColorKeyKind m_ColorKey;

public:
  CalculateFaceIPFColorsImpl(const Int32ArrayType& faceLabels, const Int32ArrayType& featurePhases, const Float64ArrayType& faceNormals, const Float32ArrayType& featureEulerAngles,
                             const UInt32ArrayType& crystalStructures, UInt8ArrayType& firstColors, UInt8ArrayType& secondColors, ebsdlib::ColorKeyKind colorKey)
  : m_FaceLabels(faceLabels)
  , m_FeaturePhases(featurePhases)
  , m_FaceNormals(faceNormals)
  , m_FeatureEulerAngles(featureEulerAngles)
  , m_CrystalStructures(crystalStructures)
  , m_FirstColors(firstColors)
  , m_SecondColors(secondColors)
  , m_ColorKey(colorKey)
  {
  }
  virtual ~CalculateFaceIPFColorsImpl() = default;

  CalculateFaceIPFColorsImpl(const CalculateFaceIPFColorsImpl&) = default;
  CalculateFaceIPFColorsImpl(CalculateFaceIPFColorsImpl&&) noexcept = default;
  CalculateFaceIPFColorsImpl& operator=(const CalculateFaceIPFColorsImpl&) = delete;
  CalculateFaceIPFColorsImpl& operator=(CalculateFaceIPFColorsImpl&&) noexcept = delete;

  void generate(usize start, usize end) const
  {
    const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();

    std::array<double, 3> refDir = {0.0, 0.0, 0.0};
    std::array<double, 3> dEuler = {0.0, 0.0, 0.0};
    RgbaType argb = 0x00000000;

    int32 firstFeatureIdx = 0;
    int32 secondFeatureIdx = 0;
    int32 firstFeaturePhaseIdx = 0;
    int32 secondFeaturePhaseIdx = 0;
    for(usize faceIdx = start; faceIdx < end; faceIdx++)
    {
      firstFeatureIdx = m_FaceLabels[2 * faceIdx];
      secondFeatureIdx = m_FaceLabels[2 * faceIdx + 1];
      if(firstFeatureIdx > 0)
      {
        firstFeaturePhaseIdx = m_FeaturePhases[firstFeatureIdx];
      }
      else
      {
        firstFeaturePhaseIdx = 0;
      }

      if(secondFeatureIdx > 0)
      {
        secondFeaturePhaseIdx = m_FeaturePhases[secondFeatureIdx];
      }
      else
      {
        secondFeaturePhaseIdx = 0;
      }

      if(firstFeaturePhaseIdx > 0)
      {
        const uint32 currentLaueIndex = m_CrystalStructures[firstFeaturePhaseIdx];
        if(currentLaueIndex < orientationOps.size())
        {
          dEuler[0] = m_FeatureEulerAngles[3ULL * firstFeatureIdx];
          dEuler[1] = m_FeatureEulerAngles[3 * firstFeatureIdx + 1];
          dEuler[2] = m_FeatureEulerAngles[3 * firstFeatureIdx + 2];
          refDir[0] = m_FaceNormals[3 * faceIdx];
          refDir[1] = m_FaceNormals[(3 * faceIdx) + 1];
          refDir[2] = m_FaceNormals[(3 * faceIdx) + 2];

          argb = orientationOps[currentLaueIndex]->generateIPFColor(dEuler.data(), refDir.data(), false, m_ColorKey);
          m_FirstColors[3 * faceIdx] = rgb_color::DRed(argb);
          m_FirstColors[(3 * faceIdx) + 1] = rgb_color::DGreen(argb);
          m_FirstColors[(3 * faceIdx) + 2] = rgb_color::DBlue(argb);
        }
      }
      else // A face side without a positive Phase receives black.
      {
        m_FirstColors[3 * faceIdx] = 0;
        m_FirstColors[(3 * faceIdx) + 1] = 0;
        m_FirstColors[(3 * faceIdx) + 2] = 0;
      }

      // The second face side uses the opposite normal direction.
      if(secondFeaturePhaseIdx > 0)
      {
        const uint32 currentLaueIndex = m_CrystalStructures[secondFeaturePhaseIdx];
        if(currentLaueIndex < orientationOps.size())
        {
          dEuler[0] = m_FeatureEulerAngles[3ULL * secondFeatureIdx];
          dEuler[1] = m_FeatureEulerAngles[3 * secondFeatureIdx + 1];
          dEuler[2] = m_FeatureEulerAngles[3 * secondFeatureIdx + 2];
          refDir[0] = -m_FaceNormals[3 * faceIdx];
          refDir[1] = -m_FaceNormals[(3 * faceIdx) + 1];
          refDir[2] = -m_FaceNormals[(3 * faceIdx) + 2];

          argb = orientationOps[currentLaueIndex]->generateIPFColor(dEuler.data(), refDir.data(), false, m_ColorKey);
          m_SecondColors[3 * faceIdx] = rgb_color::DRed(argb);
          m_SecondColors[(3 * faceIdx) + 1] = rgb_color::DGreen(argb);
          m_SecondColors[(3 * faceIdx) + 2] = rgb_color::DBlue(argb);
        }
      }
      else
      {
        m_SecondColors[3 * faceIdx] = 0;
        m_SecondColors[(3 * faceIdx) + 1] = 0;
        m_SecondColors[(3 * faceIdx) + 2] = 0;
      }
    }
  }

  /**
   * @brief Processes a face range through the parallel-algorithm interface.
   * @param range Identifies the half-open face range.
   */
  void operator()(const Range& range) const
  {
    generate(range.min(), range.max());
  }
};

namespace
{
Result<> CalculateFaceIPFColorsInBlocks(const Int32ArrayType& faceLabels, const Int32ArrayType& phases, const Float64ArrayType& faceNormals, const Float32ArrayType& eulerAngles,
                                        const UInt32ArrayType& structures, UInt8ArrayType& firstColors, UInt8ArrayType& secondColors, const ComputeFaceIPFColoringInputValues& inputValues,
                                        const std::atomic_bool& shouldCancel)
{
  auto numTrianglesResult = ResolveTupleCount(faceLabels.getNumberOfTuples(), faceLabels.getName());
  if(numTrianglesResult.invalid())
  {
    return ConvertResult(std::move(numTrianglesResult));
  }
  const usize numTriangles = numTrianglesResult.value();
  if(shouldCancel || numTriangles == 0)
  {
    return {};
  }
  using namespace orientation::detail;
  constexpr usize k_FaceBytes = (2 * sizeof(int32)) + (3 * sizeof(float64)) + (6 * sizeof(uint8));
  auto planResult = PlanLookups({.face_count = numTriangles,
                                 .feature_count = RequireTupleCount(phases.getNumberOfTuples()),
                                 .ensemble_count = RequireTupleCount(structures.getNumberOfTuples()),
                                 .orientation_components = 3,
                                 .face_bytes = k_FaceBytes},
                                -24359);
  if(planResult.invalid())
  {
    return ConvertResult(std::move(planResult));
  }
  // This owner precedes every buffer, so the reservation outlives their payloads.
  auto plan = std::move(planResult.value());
  const usize bufferTriangles = plan.face_capacity;
  const bool wholeTables = plan.cache_whole_tables;
  Result<> result;
  std::vector<int32> featurePhases(wholeTables ? phases.getSize() : bufferTriangles * 2);
  std::vector<float32> featureEulerAngles(wholeTables ? eulerAngles.getSize() : bufferTriangles * 6);
  std::vector<uint32> crystalStructures(wholeTables ? structures.getSize() : bufferTriangles * 2);
  std::vector<usize> lookupOrder(wholeTables ? 0 : bufferTriangles * 2);
  std::vector<int32> phasePage(plan.page_capacity);
  std::vector<float32> eulerPage(plan.page_capacity * 3);
  std::vector<uint32> structurePage(plan.page_capacity);
  if(wholeTables)
  {
    result = MergeResults(std::move(result), ReadLookupTable<int32>(phases.getDataStoreRef(), featurePhases, -24350, inputValues.feature_phases_array_path));
    if(result.invalid())
    {
      return result;
    }
    result = MergeResults(std::move(result), ReadLookupTable<float32>(eulerAngles.getDataStoreRef(), featureEulerAngles, -24351, inputValues.feature_euler_angles_array_path));
    if(result.invalid())
    {
      return result;
    }
    result = MergeResults(std::move(result), ReadLookupTable<uint32>(structures.getDataStoreRef(), crystalStructures, -24352, inputValues.crystal_structures_array_path));
    if(result.invalid())
    {
      return result;
    }
  }

  std::vector<int32> faceLabelsBuffer(bufferTriangles * 2);
  std::vector<float64> faceNormalsBuffer(bufferTriangles * 3);
  std::vector<uint8> firstColorsBuffer(bufferTriangles * 3);
  std::vector<uint8> secondColorsBuffer(bufferTriangles * 3);
  const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();
  for(usize start = 0; start < numTriangles;)
  {
    if(shouldCancel)
    {
      return result;
    }
    const usize count = std::min(bufferTriangles, numTriangles - start);
    result = MergeResults(std::move(result), faceLabels.getDataStoreRef().copyIntoBuffer(start * 2, nonstd::span<int32>(faceLabelsBuffer.data(), count * 2)));
    if(result.invalid())
    {
      return MergeResults(std::move(result), MakeErrorResult(-24353, fmt::format("Error reading face labels for face IPF coloring at triangle {} ({} triangles).", start, count)));
    }
    result = MergeResults(std::move(result), faceNormals.getDataStoreRef().copyIntoBuffer(start * 3, nonstd::span<float64>(faceNormalsBuffer.data(), count * 3)));
    if(result.invalid())
    {
      return MergeResults(std::move(result), MakeErrorResult(-24354, fmt::format("Error reading face normals for face IPF coloring at triangle {} ({} triangles).", start, count)));
    }
    // Unsupported Laue indices leave the existing output unchanged in the in-core path.
    result = MergeResults(std::move(result), firstColors.getDataStoreRef().copyIntoBuffer(start * 3, nonstd::span<uint8>(firstColorsBuffer.data(), count * 3)));
    if(result.invalid())
    {
      return MergeResults(std::move(result), MakeErrorResult(-24355, fmt::format("Error reading first face IPF colors at triangle {} ({} triangles).", start, count)));
    }
    result = MergeResults(std::move(result), secondColors.getDataStoreRef().copyIntoBuffer(start * 3, nonstd::span<uint8>(secondColorsBuffer.data(), count * 3)));
    if(result.invalid())
    {
      return MergeResults(std::move(result), MakeErrorResult(-24356, fmt::format("Error reading second face IPF colors at triangle {} ({} triangles).", start, count)));
    }

    if(!wholeTables)
    {
      const nonstd::span<const int32> labels(faceLabelsBuffer.data(), count * 2);
      result = MergeResults(std::move(result),
                            GatherLookupTuples<int32, 1>(phases.getDataStoreRef(), labels, lookupOrder, featurePhases, phasePage, shouldCancel, -24350, inputValues.feature_phases_array_path));
      if(result.invalid() || shouldCancel)
      {
        return result;
      }
      result = MergeResults(std::move(result), GatherLookupTuples<float32, 3>(eulerAngles.getDataStoreRef(), labels, lookupOrder, featureEulerAngles, eulerPage, shouldCancel, -24351,
                                                                              inputValues.feature_euler_angles_array_path, true));
      if(result.invalid() || shouldCancel)
      {
        return result;
      }
      result = MergeResults(std::move(result), GatherLookupTuples<uint32, 1>(structures.getDataStoreRef(), {featurePhases.data(), count * 2}, lookupOrder, crystalStructures, structurePage,
                                                                             shouldCancel, -24352, inputValues.crystal_structures_array_path));
      if(result.invalid() || shouldCancel)
      {
        return result;
      }
    }

    // Preserve the in-core color calculations, including the opposite second-side normal.

    std::array<double, 3> refDir{};
    std::array<double, 3> dEuler{};
    RgbaType argb = 0x00000000;

    int32 firstFeatureIdx = 0;
    int32 secondFeatureIdx = 0;
    int32 firstFeaturePhaseIdx = 0;
    int32 secondFeaturePhaseIdx = 0;
    for(usize faceIdx = 0; faceIdx < count; faceIdx++)
    {
      firstFeatureIdx = faceLabelsBuffer[2 * faceIdx];
      secondFeatureIdx = faceLabelsBuffer[(2 * faceIdx) + 1];
      if(firstFeatureIdx > 0)
      {
        firstFeaturePhaseIdx = featurePhases[wholeTables ? static_cast<usize>(firstFeatureIdx) : 2 * faceIdx];
      }
      else
      {
        firstFeaturePhaseIdx = 0;
      }

      if(secondFeatureIdx > 0)
      {
        secondFeaturePhaseIdx = featurePhases[wholeTables ? static_cast<usize>(secondFeatureIdx) : (2 * faceIdx) + 1];
      }
      else
      {
        secondFeaturePhaseIdx = 0;
      }

      if(firstFeaturePhaseIdx > 0)
      {
        const uint32 currentLaueIndex = crystalStructures[wholeTables ? static_cast<usize>(firstFeaturePhaseIdx) : 2 * faceIdx];
        if(currentLaueIndex < orientationOps.size())
        {
          const usize firstEuler = 3 * (wholeTables ? static_cast<usize>(firstFeatureIdx) : 2 * faceIdx);
          dEuler[0] = featureEulerAngles[firstEuler];
          dEuler[1] = featureEulerAngles[firstEuler + 1];
          dEuler[2] = featureEulerAngles[firstEuler + 2];
          refDir[0] = faceNormalsBuffer[3 * faceIdx];
          refDir[1] = faceNormalsBuffer[(3 * faceIdx) + 1];
          refDir[2] = faceNormalsBuffer[(3 * faceIdx) + 2];

          argb = orientationOps[currentLaueIndex]->generateIPFColor(dEuler.data(), refDir.data(), false, inputValues.color_key);
          firstColorsBuffer[3 * faceIdx] = rgb_color::DRed(argb);
          firstColorsBuffer[(3 * faceIdx) + 1] = rgb_color::DGreen(argb);
          firstColorsBuffer[(3 * faceIdx) + 2] = rgb_color::DBlue(argb);
        }
      }
      else // A face side without a positive Phase receives black.
      {
        firstColorsBuffer[3 * faceIdx] = 0;
        firstColorsBuffer[(3 * faceIdx) + 1] = 0;
        firstColorsBuffer[(3 * faceIdx) + 2] = 0;
      }

      // The second face side uses the opposite normal direction.
      if(secondFeaturePhaseIdx > 0)
      {
        const uint32 currentLaueIndex = crystalStructures[wholeTables ? static_cast<usize>(secondFeaturePhaseIdx) : (2 * faceIdx) + 1];
        if(currentLaueIndex < orientationOps.size())
        {
          const usize secondEuler = 3 * (wholeTables ? static_cast<usize>(secondFeatureIdx) : (2 * faceIdx) + 1);
          dEuler[0] = featureEulerAngles[secondEuler];
          dEuler[1] = featureEulerAngles[secondEuler + 1];
          dEuler[2] = featureEulerAngles[secondEuler + 2];
          refDir[0] = -faceNormalsBuffer[3 * faceIdx];
          refDir[1] = -faceNormalsBuffer[(3 * faceIdx) + 1];
          refDir[2] = -faceNormalsBuffer[(3 * faceIdx) + 2];

          argb = orientationOps[currentLaueIndex]->generateIPFColor(dEuler.data(), refDir.data(), false, inputValues.color_key);
          secondColorsBuffer[3 * faceIdx] = rgb_color::DRed(argb);
          secondColorsBuffer[(3 * faceIdx) + 1] = rgb_color::DGreen(argb);
          secondColorsBuffer[(3 * faceIdx) + 2] = rgb_color::DBlue(argb);
        }
      }
      else
      {
        secondColorsBuffer[3 * faceIdx] = 0;
        secondColorsBuffer[(3 * faceIdx) + 1] = 0;
        secondColorsBuffer[(3 * faceIdx) + 2] = 0;
      }
    }
    result = MergeResults(std::move(result), firstColors.getDataStoreRef().copyFromBuffer(start * 3, nonstd::span<const uint8>(firstColorsBuffer.data(), count * 3)));
    if(result.invalid())
    {
      return MergeResults(std::move(result), MakeErrorResult(-24357, fmt::format("Error writing first face IPF colors at triangle {} ({} triangles).", start, count)));
    }
    result = MergeResults(std::move(result), secondColors.getDataStoreRef().copyFromBuffer(start * 3, nonstd::span<const uint8>(secondColorsBuffer.data(), count * 3)));
    if(result.invalid())
    {
      return MergeResults(std::move(result), MakeErrorResult(-24358, fmt::format("Error writing second face IPF colors at triangle {} ({} triangles).", start, count)));
    }
    start += count;
  }
  return result;
}
} // namespace

// -----------------------------------------------------------------------------
ComputeFaceIPFColoring::ComputeFaceIPFColoring(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                               ComputeFaceIPFColoringInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> ComputeFaceIPFColoring::operator()()
{
  auto& faceLabelsArrayRef = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->surface_mesh_face_labels_array_path);
  auto& faceNormalsArrayRef = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->surface_mesh_face_normals_array_path);
  auto& featureEulerAnglesArrayRef = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->feature_euler_angles_array_path);
  auto& featurePhasesArrayRef = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_phases_array_path);
  auto& crystalStructuresArrayRef = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
  DataPath firstIpfColorsArrayPath = m_InputValues->surface_mesh_face_labels_array_path.replaceName(m_InputValues->first_face_ipf_colors_array_name);
  auto& firstIpfColorsArrayRef = m_DataStructure.getDataRefAs<UInt8ArrayType>(firstIpfColorsArrayPath);
  DataPath secondIpfColorsArrayPath = m_InputValues->surface_mesh_face_labels_array_path.replaceName(m_InputValues->second_face_ipf_colors_array_name);
  auto& secondIpfColorsArrayRef = m_DataStructure.getDataRefAs<UInt8ArrayType>(secondIpfColorsArrayPath);
  const int64 numTriangles = static_cast<int64>(RequireTupleCount(faceLabelsArrayRef.getNumberOfTuples()));

  if(Result<> validationResult = ValidateReferencedFeaturePhases(faceLabelsArrayRef, featurePhasesArrayRef, crystalStructuresArrayRef, *m_InputValues); validationResult.invalid())
  {
    return validationResult;
  }

  const bool usesOutOfCoreStore =
      AnyOutOfCore({&faceLabelsArrayRef, &faceNormalsArrayRef, &featureEulerAnglesArrayRef, &featurePhasesArrayRef, &crystalStructuresArrayRef, &firstIpfColorsArrayRef, &secondIpfColorsArrayRef});
  const bool useOutOfCoreAlgorithm = !ForceInCoreAlgorithm() && (usesOutOfCoreStore || ForceOocAlgorithm());
  RecordAlgorithmPathExecution(useOutOfCoreAlgorithm ? AlgorithmPath::OutOfCore : AlgorithmPath::InCore, usesOutOfCoreStore);
  if(useOutOfCoreAlgorithm)
  {
    return CalculateFaceIPFColorsInBlocks(faceLabelsArrayRef, featurePhasesArrayRef, faceNormalsArrayRef, featureEulerAnglesArrayRef, crystalStructuresArrayRef, firstIpfColorsArrayRef,
                                          secondIpfColorsArrayRef, *m_InputValues, m_ShouldCancel);
  }

  typename IParallelAlgorithm::AlgorithmArraysType algArrays;
  algArrays.push_back(&faceLabelsArrayRef);
  algArrays.push_back(&faceNormalsArrayRef);
  algArrays.push_back(&featureEulerAnglesArrayRef);
  algArrays.push_back(&featurePhasesArrayRef);
  algArrays.push_back(&crystalStructuresArrayRef);
  algArrays.push_back(&firstIpfColorsArrayRef);
  algArrays.push_back(&secondIpfColorsArrayRef);

  ParallelDataAlgorithm parallelTask;
  parallelTask.setRange(0, numTriangles);
  parallelTask.requireArraysInMemory(algArrays);
  // DataArray and DataStore access is not thread-safe, including distinct-index writes.
  // Keep parallelization disabled to match ComputeFeatureFaceMisorientation.
  parallelTask.setParallelizationEnabled(false);
  parallelTask.execute(CalculateFaceIPFColorsImpl(faceLabelsArrayRef, featurePhasesArrayRef, faceNormalsArrayRef, featureEulerAnglesArrayRef, crystalStructuresArrayRef, firstIpfColorsArrayRef,
                                                  secondIpfColorsArrayRef, m_InputValues->color_key));

  return {};
}
