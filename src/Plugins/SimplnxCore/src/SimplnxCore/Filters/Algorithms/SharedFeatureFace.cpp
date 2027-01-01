#include "SharedFeatureFace.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Range.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"

#include <fmt/format.h>
#include <nonstd/span.hpp>
#include <utility>

#include <algorithm>
#include <atomic>
#include <map>
#include <random>
#include <vector>

using namespace nx::core;

namespace
{
//------------------------------------------------------------------------------
uint64 ConvertToUInt64(uint32 highWord, uint32 lowWord)
{
  return ((uint64)highWord << 32) | lowWord;
}

//------------------------------------------------------------------------------
class SharedFeatureFaceImpl
{
public:
  SharedFeatureFaceImpl(const std::vector<std::pair<int32, int32>>& faceLabelVector, Int32AbstractDataStoreType& surfaceMeshFeatureFaceLabels,
                        Int32AbstractDataStoreType& surfaceMeshFeatureFaceNumTriangles, const std::map<uint64, int32>& faceSizeMap, const std::atomic_bool& shouldCancel)
  : m_FaceLabelVector(faceLabelVector)
  , m_SurfaceMeshFeatureFaceLabels(surfaceMeshFeatureFaceLabels)
  , m_SurfaceMeshFeatureFaceNumTriangles(surfaceMeshFeatureFaceNumTriangles)
  , m_FaceSizeMap(faceSizeMap)
  , m_ShouldCancel(shouldCancel)
  {
  }
  ~SharedFeatureFaceImpl() = default;

  SharedFeatureFaceImpl(const SharedFeatureFaceImpl&) = default;
  SharedFeatureFaceImpl(SharedFeatureFaceImpl&&) noexcept = default;
  SharedFeatureFaceImpl& operator=(const SharedFeatureFaceImpl&) = delete;
  SharedFeatureFaceImpl& operator=(SharedFeatureFaceImpl&&) noexcept = delete;

  void operator()(const Range& range) const
  {
    for(usize i = range.min(); i < range.max(); i++)
    {
      const auto& faceLabelMapEntry = m_FaceLabelVector[i];
      // get feature face labels
      m_SurfaceMeshFeatureFaceLabels[2 * i + 0] = faceLabelMapEntry.first;
      m_SurfaceMeshFeatureFaceLabels[2 * i + 1] = faceLabelMapEntry.second;

      // get feature triangle count
      // Worker threads share the map, so only read it. Row 0 is the reserved (0,0) boundary, which has no
      // entry unless a triangle uses that pair; a missing entry has no triangles.
      const uint64 faceId64 = ConvertToUInt64(faceLabelMapEntry.first, faceLabelMapEntry.second);
      const auto faceSizeIter = m_FaceSizeMap.find(faceId64);
      m_SurfaceMeshFeatureFaceNumTriangles[i] = faceSizeIter == m_FaceSizeMap.end() ? 0 : faceSizeIter->second;
      if(m_ShouldCancel)
      {
        break;
      }
    }
  }

private:
  const std::vector<std::pair<int32, int32>>& m_FaceLabelVector;
  Int32AbstractDataStoreType& m_SurfaceMeshFeatureFaceLabels;
  Int32AbstractDataStoreType& m_SurfaceMeshFeatureFaceNumTriangles;
  const std::map<uint64, int32>& m_FaceSizeMap;
  const std::atomic_bool& m_ShouldCancel;
};

using SeedGeneratorType = std::mt19937_64;
using Int64DistributionType = std::uniform_int_distribution<int64>;
// -----------------------------------------------------------------------------
SeedGeneratorType InitializeStaticVoxelSeedGenerator(Int64DistributionType& distribution, const int64 rangeMin, const int64 rangeMax)
{
  SeedGeneratorType generator(SeedGeneratorType::default_seed);
  distribution = std::uniform_int_distribution<int64>(rangeMin, rangeMax);

  return generator;
}

// -----------------------------------------------------------------------------
void RandomizeFaceIds(nx::core::Int32ArrayType& featureIds, uint64 totalFeatures, Int64DistributionType& distribution)
{
  // Generate an even distribution of numbers between the min and max range
  const int64 rangeMin = 1;
  const int64 rangeMax = static_cast<int64>(totalFeatures - 1);
  auto generator = InitializeStaticVoxelSeedGenerator(distribution, rangeMin, rangeMax);

  DataStructure tmpStructure;
  auto* rndNumbersPtr = Int64ArrayType::CreateWithStore<DataStore<int64>>(tmpStructure, std::string("_INTERNAL_USE_ONLY_NewFeatureIds"), std::vector<usize>{totalFeatures}, std::vector<usize>{1});
  auto* rndStorePtr = rndNumbersPtr->getDataStore();

  for(int64 i = 0; i < totalFeatures; ++i)
  {
    rndStorePtr->setValue(i, i);
  }

  int64 r = 0;
  int64 temp = 0;

  //--- Shuffle elements by randomly exchanging each with one other.
  for(int64 i = 1; i < totalFeatures; i++)
  {
    r = distribution(generator); // Random remaining position.
    if(r >= totalFeatures)
    {
      continue;
    }
    temp = rndStorePtr->getValue(i);
    rndStorePtr->setValue(i, rndStorePtr->getValue(r));
    rndStorePtr->setValue(r, temp);
  }

  // Now adjust all the GrainId values for each Voxel
  auto* featureIdsStorePtr = featureIds.getDataStore();
  uint64 totalPoints = RequireTupleCount(featureIds.getNumberOfTuples());
  for(int64 i = 0; i < totalPoints; ++i)
  {
    featureIdsStorePtr->setValue(i, static_cast<int32>(rndStorePtr->getValue(featureIdsStorePtr->getValue(i))));
  }
}

Result<> ComputeSharedFeatureFacesInBlocks(DataStructure& dataStructure, const SharedFeatureFaceInputValues& inputValues, usize totalPoints, const Int32ArrayType& faceLabels,
                                           Int32ArrayType& featureFaceIds, const std::atomic_bool& shouldCancel)
{
  Result<> result;
  std::map<uint64, int32> faceSizeMap;
  std::map<uint64, int32> faceIdMap;
  int32 index = 1;
  std::vector<std::pair<int32, int32>> faceLabelVector;
  faceLabelVector.emplace_back(0, 0);

  constexpr usize k_PreferredTransferBytes = usize{3} * 1024 * 1024;
  auto& faceIdsStore = featureFaceIds.getDataStoreRef();
  if(totalPoints != 0)
  {
    // Cap complete triangles before multiplying; both label values and the ID share this grant.
    constexpr usize k_BytesPerTriangle = 3 * sizeof(int32);
    const usize requestedBytes = std::min(k_PreferredTransferBytes / k_BytesPerTriangle, totalPoints) * k_BytesPerTriangle;
    auto reservation = CacheMemoryBudgetManager::Instance().reserveWorkingMemory(requestedBytes);
    const usize bufferTriangles = static_cast<usize>(reservation.sizeBytes() / k_BytesPerTriangle);
    if(bufferTriangles == 0)
    {
      return MakeErrorResult(-12919, fmt::format("Cannot allocate shared face input buffers for '{}' and '{}': requested {} bytes but received {}. At least {} bytes are required. "
                                                 "Release other working memory or increase the cache budget and retry.",
                                                 inputValues.face_labels_array_path.toString(), inputValues.feature_face_ids_array_path.toString(), requestedBytes, reservation.sizeBytes(),
                                                 k_BytesPerTriangle));
    }
    reservation.shrinkTo(bufferTriangles * k_BytesPerTriangle);
    std::vector<int32> faceLabelsBuffer(bufferTriangles * 2);
    std::vector<int32> faceIdsBuffer(bufferTriangles);
    for(usize start = 0; start < totalPoints;)
    {
      const usize count = std::min(bufferTriangles, totalPoints - start);
      result = MergeResults(std::move(result), faceLabels.getDataStoreRef().copyIntoBuffer(start * 2, nonstd::span<int32>(faceLabelsBuffer.data(), count * 2)));
      if(result.invalid())
      {
        return MergeResults(std::move(result), MakeErrorResult(-12910, fmt::format("Error reading face labels for shared feature faces at triangle {} ({} triangles).", start, count)));
      }

      // Keep signed label ordering, unsigned key conversion and first-encounter IDs.
      for(usize triangleIndex = 0; triangleIndex < count; ++triangleIndex)
      {
        uint32 high = 0;
        uint32 low = 0;
        const int32 fl0 = faceLabelsBuffer[triangleIndex * 2];
        const int32 fl1 = faceLabelsBuffer[(triangleIndex * 2) + 1];
        if(fl0 < fl1)
        {
          high = fl0;
          low = fl1;
        }
        else
        {
          high = fl1;
          low = fl0;
        }
        const uint64 faceId64 = ConvertToUInt64(high, low);
        if(faceSizeMap.find(faceId64) == faceSizeMap.end())
        {
          faceSizeMap[faceId64] = 1;
          faceIdMap[faceId64] = index;
          faceIdsBuffer[triangleIndex] = index;
          faceLabelVector.emplace_back(high, low);
          ++index;
        }
        else
        {
          faceSizeMap[faceId64]++;
          faceIdsBuffer[triangleIndex] = faceIdMap[faceId64];
        }
      }
      // Every ID in this span is assigned; any suffix beyond the geometry is untouched.
      result = MergeResults(std::move(result), faceIdsStore.copyFromBuffer(start, nonstd::span<const int32>(faceIdsBuffer.data(), count)));
      if(result.invalid())
      {
        return MergeResults(std::move(result), MakeErrorResult(-12911, fmt::format("Error writing shared feature face IDs at triangle {} ({} triangles).", start, count)));
      }
      start += count;
    }
  }
  // Match the in-core cancellation point after assigning every triangle ID.
  if(shouldCancel)
  {
    return result;
  }

  // Triangle buffers and their grant are released before output resizing can request working memory.
  auto& faceFeatureAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(inputValues.grain_boundary_attribute_matrix_path);
  const ShapeType tDims = {static_cast<usize>(index)};
  // Preserve the in-core resize sequence and its GCC false-positive suppression.
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 15 && (__GNUC__ > 12 || (__GNUC__ == 12 && __GNUC_MINOR__ >= 4))
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
  result = MergeResults(std::move(result), faceFeatureAttrMat.resizeTuples(tDims));
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 15 && (__GNUC__ > 12 || (__GNUC__ == 12 && __GNUC_MINOR__ >= 4))
#pragma GCC diagnostic pop
#endif
  if(result.invalid())
  {
    return result;
  }

  auto& featureFaceLabels = dataStructure.getDataRefAs<Int32ArrayType>(inputValues.feature_face_labels_array_path).getDataStoreRef();
  auto& featureFaceNumTriangles = dataStructure.getDataRefAs<Int32ArrayType>(inputValues.feature_face_num_triangles_array_path).getDataStoreRef();
  result = MergeResults(std::move(result), featureFaceLabels.resizeTuples(tDims));
  if(result.invalid())
  {
    return result;
  }
  result = MergeResults(std::move(result), featureFaceNumTriangles.resizeTuples(tDims));
  if(result.invalid())
  {
    return result;
  }

  {
    // Each admitted row holds both labels and its count. Cap rows before multiplying to keep byte arithmetic bounded.
    constexpr usize k_MetadataBytesPerRow = 3 * sizeof(int32);
    constexpr usize k_PreferredMetadataRows = 262144;
    const usize requestedBytes = std::min(k_PreferredMetadataRows, faceLabelVector.size()) * k_MetadataBytesPerRow;
    auto reservation = CacheMemoryBudgetManager::Instance().reserveWorkingMemory(requestedBytes);
    const usize blockRows = static_cast<usize>(reservation.sizeBytes() / k_MetadataBytesPerRow);
    if(blockRows == 0)
    {
      return MergeResults(std::move(result),
                          MakeErrorResult(-12918, fmt::format("Cannot allocate shared face metadata buffers for '{}': requested {} bytes but received {}. At least {} bytes are required. "
                                                              "Release other working memory or increase the cache budget and retry.",
                                                              inputValues.grain_boundary_attribute_matrix_path.toString(), requestedBytes, reservation.sizeBytes(), k_MetadataBytesPerRow)));
    }
    reservation.shrinkTo(blockRows * k_MetadataBytesPerRow);
    std::vector<int32> metadataBuffer(blockRows * 3);
    const nonstd::span<int32> metadataValues(metadataBuffer.data(), metadataBuffer.size());
    const auto& countsByFace = faceSizeMap;
    const auto& labelsByFace = faceLabelVector;
    for(usize start = 0; start < faceLabelVector.size();)
    {
      const usize count = std::min(blockRows, faceLabelVector.size() - start);
      const auto featureLabelsBuffer = metadataValues.first(count * 2);
      const auto featureCountsBuffer = metadataValues.subspan(blockRows * 2, count);
      // Pre-read both arrays so cancellation preserves every row that the fill loop does not compute.
      result = MergeResults(std::move(result), featureFaceLabels.copyIntoBuffer(start * 2, featureLabelsBuffer));
      if(result.invalid())
      {
        return MergeResults(std::move(result), MakeErrorResult(-12912, fmt::format("Error reading shared feature face labels '{}' at row {} ({} rows).",
                                                                                   inputValues.feature_face_labels_array_path.toString(), start, count)));
      }
      result = MergeResults(std::move(result), featureFaceNumTriangles.copyIntoBuffer(start, featureCountsBuffer));
      if(result.invalid())
      {
        return MergeResults(std::move(result), MakeErrorResult(-12913, fmt::format("Error reading shared feature face triangle counts '{}' at row {} ({} rows).",
                                                                                   inputValues.feature_face_num_triangles_array_path.toString(), start, count)));
      }

      // Workers use stable resident buffers and read-only lookups. Existing cancellation permits one serial row before publication.
      ParallelDataAlgorithm dataAlg;
      dataAlg.setParallelizationEnabled(!shouldCancel.load());
      dataAlg.setRange(0, count);
      dataAlg.execute([&labelsByFace, &countsByFace, &featureLabelsBuffer, &featureCountsBuffer, &shouldCancel, start](const Range& range) {
        for(usize row = range.min(); row < range.max(); ++row)
        {
          const auto& labels = labelsByFace[start + row];
          featureLabelsBuffer[row * 2] = labels.first;
          featureLabelsBuffer[(row * 2) + 1] = labels.second;
          const auto found = countsByFace.find(ConvertToUInt64(labels.first, labels.second));
          featureCountsBuffer[row] = found == countsByFace.end() ? 0 : found->second;
          if(shouldCancel)
          {
            break;
          }
        }
      });

      // Publish both arrays before honoring cancellation; earlier successful writes are not rolled back after an I/O error.
      result = MergeResults(std::move(result), featureFaceLabels.copyFromBuffer(start * 2, featureLabelsBuffer));
      if(result.invalid())
      {
        return MergeResults(std::move(result), MakeErrorResult(-12914, fmt::format("Error writing shared feature face labels '{}' at row {} ({} rows).",
                                                                                   inputValues.feature_face_labels_array_path.toString(), start, count)));
      }
      result = MergeResults(std::move(result), featureFaceNumTriangles.copyFromBuffer(start, featureCountsBuffer));
      if(result.invalid())
      {
        return MergeResults(std::move(result), MakeErrorResult(-12915, fmt::format("Error writing shared feature face triangle counts '{}' at row {} ({} rows).",
                                                                                   inputValues.feature_face_num_triangles_array_path.toString(), start, count)));
      }
      start += count;
      if(shouldCancel)
      {
        break;
      }
    }
  }

  if(inputValues.should_randomize_feature_ids)
  {
    // Match RandomizeFaceIds' seed, int64 distribution and swap order exactly.
    const uint64 totalFeatures = index;
    Int64DistributionType distribution;
    auto generator = InitializeStaticVoxelSeedGenerator(distribution, 1, static_cast<int64>(totalFeatures - 1));
    std::vector<int64> rndNumbers(totalFeatures);
    for(int64 i = 0; i < totalFeatures; ++i)
    {
      rndNumbers[i] = i;
    }
    for(int64 i = 1; i < totalFeatures; ++i)
    {
      const int64 r = distribution(generator);
      if(r >= totalFeatures)
      {
        continue;
      }
      const int64 temp = rndNumbers[i];
      rndNumbers[i] = rndNumbers[r];
      rndNumbers[r] = temp;
    }

    // The original randomization visits the entire ID array, even if it has more
    // tuples than the geometry. Read each block before applying the permutation.
    auto totalIdsResult = ResolveTupleCount(featureFaceIds.getNumberOfTuples(), featureFaceIds.getName());
    if(totalIdsResult.invalid())
    {
      return ConvertResult(std::move(totalIdsResult));
    }
    const usize totalIds = totalIdsResult.value();
    const usize requestedBytes = std::min(k_PreferredTransferBytes / sizeof(int32), totalIds) * sizeof(int32);
    auto reservation = CacheMemoryBudgetManager::Instance().reserveWorkingMemory(requestedBytes);
    const usize bufferIds = static_cast<usize>(reservation.sizeBytes() / sizeof(int32));
    if(totalIds != 0 && bufferIds == 0)
    {
      return MergeResults(std::move(result),
                          MakeErrorResult(-12920, fmt::format("Cannot allocate the shared face randomization buffer for '{}': requested {} bytes but received {}. At least {} bytes are required. "
                                                              "Release other working memory or increase the cache budget and retry.",
                                                              inputValues.feature_face_ids_array_path.toString(), requestedBytes, reservation.sizeBytes(), sizeof(int32))));
    }
    reservation.shrinkTo(bufferIds * sizeof(int32));
    std::vector<int32> faceIdsBuffer(bufferIds);
    for(usize start = 0; start < totalIds;)
    {
      const usize count = std::min(bufferIds, totalIds - start);
      result = MergeResults(std::move(result), faceIdsStore.copyIntoBuffer(start, nonstd::span<int32>(faceIdsBuffer.data(), count)));
      if(result.invalid())
      {
        return MergeResults(std::move(result), MakeErrorResult(-12916, fmt::format("Error reading shared feature face IDs for randomization at tuple {} ({} tuples).", start, count)));
      }
      for(usize i = 0; i < count; ++i)
      {
        faceIdsBuffer[i] = static_cast<int32>(rndNumbers[faceIdsBuffer[i]]);
      }
      result = MergeResults(std::move(result), faceIdsStore.copyFromBuffer(start, nonstd::span<const int32>(faceIdsBuffer.data(), count)));
      if(result.invalid())
      {
        return MergeResults(std::move(result), MakeErrorResult(-12917, fmt::format("Error writing randomized shared feature face IDs at tuple {} ({} tuples).", start, count)));
      }
      start += count;
    }
  }
  return result;
}

} // namespace

// -----------------------------------------------------------------------------
SharedFeatureFace::SharedFeatureFace(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, SharedFeatureFaceInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& SharedFeatureFace::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> SharedFeatureFace::operator()()
{

  const auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry_path);
  usize totalPoints = triangleGeom.getNumberOfFaces();

  const Int32ArrayType& surfaceMeshFaceLabels = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->face_labels_array_path);

  auto& surfaceMeshFeatureFaceIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_face_ids_array_path);

  const bool usesOutOfCoreStore = AnyOutOfCore({&surfaceMeshFaceLabels, &surfaceMeshFeatureFaceIds, m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_face_labels_array_path),
                                                m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_face_num_triangles_array_path)});
  const bool useOutOfCoreAlgorithm = !ForceInCoreAlgorithm() && (usesOutOfCoreStore || ForceOocAlgorithm());
  RecordAlgorithmPathExecution(useOutOfCoreAlgorithm ? AlgorithmPath::OutOfCore : AlgorithmPath::InCore, usesOutOfCoreStore);
  if(useOutOfCoreAlgorithm)
  {
    return ComputeSharedFeatureFacesInBlocks(m_DataStructure, *m_InputValues, totalPoints, surfaceMeshFaceLabels, surfaceMeshFeatureFaceIds, m_ShouldCancel);
  }

  std::map<uint64, int32> faceSizeMap;
  std::map<uint64, int32> faceIdMap; // This maps a unique 64-bit integer to an increasing 32-bit integer
  int32 index = 1;

  std::vector<std::pair<int32, int32>> faceLabelVector;
  faceLabelVector.emplace_back(0, 0);

  // Loop through all the Triangles and figure out how many triangles we have in each one.
  for(usize t = 0; t < totalPoints; ++t)
  {
    uint32 high = 0;
    uint32 low = 0;
    const int32 fl0 = surfaceMeshFaceLabels[t * 2];
    const int32 fl1 = surfaceMeshFaceLabels[(t * 2) + 1];
    if(fl0 < fl1)
    {
      high = fl0;
      low = fl1;
    }
    else
    {
      high = fl1;
      low = fl0;
    }
    const uint64 faceId64 = ConvertToUInt64(high, low);
    if(faceSizeMap.find(faceId64) == faceSizeMap.end())
    {
      faceSizeMap[faceId64] = 1;
      faceIdMap[faceId64] = index;
      surfaceMeshFeatureFaceIds[t] = index;
      faceLabelVector.emplace_back(high, low);
      ++index;
    }
    else
    {
      faceSizeMap[faceId64]++;
      surfaceMeshFeatureFaceIds[t] = faceIdMap[faceId64];
    }
  }
  if(m_ShouldCancel)
  {
    return {};
  }
  // resize + update pointers
  // Grain Boundary Attribute Matrix
  auto& faceFeatureAttrMat = m_DataStructure.getDataRefAs<AttributeMatrix>(m_InputValues->grain_boundary_attribute_matrix_path);
  const ShapeType tDims = {static_cast<usize>(index)};
  // This line has a Wstringop-overflow warning starting in gcc 12.4 in release configuration
  // This is a false positive that eventually disappears in gcc 15
  // Likely related to https://gcc.gnu.org/bugzilla/show_bug.cgi?id=94335
  // Minimum reproducible example: https://godbolt.org/z/qTr8hPo1e
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 15 && (__GNUC__ > 12 || (__GNUC__ == 12 && __GNUC_MINOR__ >= 4))
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
  Result<> resizeResult = faceFeatureAttrMat.resizeTuples(tDims);
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 15 && (__GNUC__ > 12 || (__GNUC__ == 12 && __GNUC_MINOR__ >= 4))
#pragma GCC diagnostic pop
#endif
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  auto& surfaceMeshFeatureFaceLabels = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_face_labels_array_path)->getDataStoreRef();
  auto& surfaceMeshFeatureFaceNumTriangles = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_face_num_triangles_array_path)->getDataStoreRef();
  resizeResult = surfaceMeshFeatureFaceLabels.resizeTuples(tDims);
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = surfaceMeshFeatureFaceNumTriangles.resizeTuples(tDims);
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  // For smaller data sets having data parallelization ON actually runs slower due to
  // all the overhead of the threads. We are just going to turn this off for
  // now until we hit a large data set that is better suited for parallelization
  // Allow data-based parallelization
  ParallelDataAlgorithm dataAlg;
  dataAlg.setParallelizationEnabled(true);
  dataAlg.setRange(0, index);
  dataAlg.execute(SharedFeatureFaceImpl(faceLabelVector, surfaceMeshFeatureFaceLabels, surfaceMeshFeatureFaceNumTriangles, faceSizeMap, m_ShouldCancel));

  if(m_InputValues->should_randomize_feature_ids)
  {
    const int64 rangeMin = 0;
    const auto rangeMax = static_cast<int64>(RequireTupleCount(surfaceMeshFeatureFaceNumTriangles.getNumberOfTuples()) - 1);
    Int64DistributionType distribution;
    InitializeStaticVoxelSeedGenerator(distribution, rangeMin, rangeMax);
    ::RandomizeFaceIds(surfaceMeshFeatureFaceIds, index, distribution);
  }
  return {};
}
