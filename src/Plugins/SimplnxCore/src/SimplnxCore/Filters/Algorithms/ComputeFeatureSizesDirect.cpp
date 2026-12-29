#include "ComputeFeatureSizesDirect.hpp"

#include "ComputeFeatureSizes.hpp"

#include "simplnx/Common/Numbers.hpp"
#include "simplnx/Common/Range.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <tbb/combinable.h>

#include <algorithm>
#include <cmath>

using namespace nx::core;

namespace
{
// This error reports a feature count that cannot fit in the int32 output array.
constexpr int32 k_BadFeatureCount = -78231;
// NumElements stores int32 values.
constexpr uint64 k_MaxVoxelCount = std::numeric_limits<int32>::max();
// Equivalent spherical diameter uses d = 2*cbrt(V/(4*pi/3)).
constexpr float64 k_ESDVolumeDenominator = (4.0 * nx::core::numbers::k_PiV<float64>) / 3.0;
// Equivalent circular diameter uses d = 2*sqrt(A/pi).
constexpr float64 k_ECDAreaDenominator = nx::core::numbers::k_PiV<float64>;

/**
 * @brief Defines thread-local feature voxel counts.
 */
using FeatureVoxelCountsTType = tbb::combinable<std::vector<uint64>>;
/**
 * @brief Defines thread-local feature volume sums.
 */
using FeatureVolumesTType = tbb::combinable<std::vector<float64>>;

/**
 * @class ImageSummationImpl
 * @brief Counts ImageGeom voxels for each feature.
 *
 * Workers use private count vectors. The caller controls parallel scheduling.
 */
class ImageSummationImpl
{
public:
  /**
   * @brief Initializes an ImageGeom count worker.
   * @param voxelCounts Receives thread-local feature counts.
   * @param dims Supplies ImageGeom dimensions.
   * @param featureIds Supplies Feature IDs.
   * @param shouldCancel Signals cancellation between Z slices.
   * @pre All arguments outlive the worker execution.
   */
  ImageSummationImpl(FeatureVoxelCountsTType& voxelCounts, const SizeVec3Type& dims, const Int32AbstractDataStoreType& featureIds, const std::atomic_bool& shouldCancel)
  : m_VoxelCounts(voxelCounts)
  , m_Dims(dims)
  , m_FeatureIds(featureIds)
  , m_ShouldCancel(shouldCancel)
  {
  }

  /**
   * @brief Counts features in one Z-slice interval.
   * @param start Identifies the first Z slice.
   * @param end Identifies one past the last Z slice.
   */
  void convert(const usize start, const usize end) const
  {
    std::vector<uint64>& threadLocalVoxelCounts = m_VoxelCounts.local();
    for(usize zIndex = start; zIndex < end; zIndex++)
    {
      if(m_ShouldCancel)
      {
        return;
      }
      const int64 zStride = static_cast<int64>(m_Dims[0] * m_Dims[1] * zIndex);
      for(usize yIndex = 0; yIndex < m_Dims[1]; yIndex++)
      {
        const int64 yStride = static_cast<int64>(m_Dims[0] * yIndex);
        for(usize xIndex = 0; xIndex < m_Dims[0]; xIndex++)
        {
          const int64 voxelIdx = static_cast<int64>(zStride + yStride + xIndex);
          threadLocalVoxelCounts[m_FeatureIds.getValue(voxelIdx)]++;
        }
      }
    }
  }

  /**
   * @brief Counts features in an assigned Z range.
   * @param range Identifies the Z-slice interval.
   */
  void operator()(const Range& range) const
  {
    convert(range.min(), range.max());
  }

private:
  FeatureVoxelCountsTType& m_VoxelCounts;
  const SizeVec3Type& m_Dims;
  const Int32AbstractDataStoreType& m_FeatureIds;
  const std::atomic_bool& m_ShouldCancel;
};

/**
 * @brief Computes ImageGeom feature sizes with direct feature access.
 * @param imageGeom Supplies dimensions, spacing, and optional element sizes.
 * @param volumes Receives feature area or volume.
 * @param equivalentDiameters Receives equivalent circular or spherical diameter.
 * @param numElements Receives voxel counts.
 * @param featureIds Supplies Feature IDs.
 * @param saveElementSizes True to retain generated element sizes.
 * @param messageHandler Supplies progress messages.
 * @param shouldCancel Signals cancellation between Z slices or features.
 * @return Success, or an element-size or feature-count error.
 *
 * requireStoresInMemory() only disables parallel scheduling for a nonresident Feature ID store.
 * It does not pin or synchronize store access.
 */
Result<> ProcessImageGeom(ImageGeom& imageGeom, Float32AbstractDataStoreType& volumes, Float32AbstractDataStoreType& equivalentDiameters, Int32AbstractDataStoreType& numElements,
                          const Int32AbstractDataStoreType& featureIds, const bool saveElementSizes, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
{
  ThrottledMessageHandler progressThrottle(messageHandler);

  const usize numFeatures = volumes.getNumberOfTuples();
  SizeVec3Type dims = imageGeom.getDimensions();

  std::vector<uint64> featureVoxelCounts(numFeatures, 0);

  messageHandler.sendInfoMessage("Finding Voxel Counts...");
  // Count each feature with thread-local Z-slice accumulators.
  FeatureVoxelCountsTType threadLocalVoxelCounts([numFeatures] { return std::vector<uint64>(numFeatures, 0); });
  ParallelDataAlgorithm dataAlg;
  dataAlg.setRange(0, dims[2]);
  // A nonresident Feature ID store disables parallel scheduling. This does not pin or synchronize access.
  IParallelAlgorithm::AlgorithmStoresType algStores;
  algStores.push_back(&featureIds);
  dataAlg.requireStoresInMemory(algStores);
  dataAlg.execute(ImageSummationImpl(threadLocalVoxelCounts, dims, featureIds, shouldCancel));

  if(shouldCancel)
  {
    return {};
  }

  // Reduce thread-local counts after all Z ranges complete.
  threadLocalVoxelCounts.combine_each([&](const std::vector<uint64>& localCounts) { std::ranges::transform(localCounts, featureVoxelCounts, featureVoxelCounts.begin(), std::plus{}); });

  if(shouldCancel)
  {
    return {};
  }

  // A flat axis selects the ImageGeom area calculation.
  if(std::ranges::count(imageGeom.getActiveAxes(), true) == 2)
  {
    messageHandler.sendInfoMessage("Singular image detected. Proceeding with 2D calculations...");
    // Preflight permits one unit dimension. More unit dimensions do not identify a unique area plane.
    const float64 voxelArea = imageGeom.getCellMeasure();

    messageHandler.sendInfoMessage("Feature Level: Storing Voxel Counts and Calculating Area and ECD...");
    for(usize featureIdx = 1; featureIdx < numFeatures; featureIdx++)
    {
      if(shouldCancel)
      {
        return {};
      }

      if(featureVoxelCounts[featureIdx] > k_MaxVoxelCount)
      {
        return MakeErrorResult(k_BadFeatureCount, fmt::format("Feature {} contains more voxels ({}) than the 32-bit integer limit ({}).", featureIdx, featureVoxelCounts[featureIdx], k_MaxVoxelCount));
      }

      progressThrottle.updatePercent(" - Calculating", featureIdx, numFeatures);

      numElements.setValue(featureIdx, static_cast<int32>(featureVoxelCounts[featureIdx]));

      const float64 newArea = static_cast<float64>(featureVoxelCounts[featureIdx]) * voxelArea;
      volumes.setValue(featureIdx, static_cast<float32>(newArea));

      equivalentDiameters.setValue(featureIdx, static_cast<float32>(2.0 * std::sqrt(newArea / k_ECDAreaDenominator)));
    }
  }
  else
  {
    messageHandler.sendInfoMessage("Image Stack detected. Proceeding with 3D calculations...");

    const FloatVec3Type spacing = imageGeom.getSpacing();
    const float64 voxelVolume = spacing[0] * spacing[1] * spacing[2];

    messageHandler.sendInfoMessage("Feature Level: Storing Voxel Counts and Calculating Volume and ESD...");
    for(usize featureIdx = 1; featureIdx < numFeatures; featureIdx++)
    {
      if(shouldCancel)
      {
        return {};
      }

      if(featureVoxelCounts[featureIdx] > k_MaxVoxelCount)
      {
        return MakeErrorResult(k_BadFeatureCount, fmt::format("Feature {} contains more voxels ({}) than the 32-bit integer limit ({}).", featureIdx, featureVoxelCounts[featureIdx], k_MaxVoxelCount));
      }

      progressThrottle.updatePercent(" - Calculating", featureIdx, numFeatures);

      numElements.setValue(featureIdx, static_cast<int32>(featureVoxelCounts[featureIdx]));

      const float64 newVolume = static_cast<float64>(featureVoxelCounts[featureIdx]) * voxelVolume;
      volumes.setValue(featureIdx, static_cast<float32>(newVolume));

      equivalentDiameters.setValue(featureIdx, static_cast<float32>(2.0 * std::cbrt(newVolume / k_ESDVolumeDenominator)));
    }
  }

  if(saveElementSizes)
  {
    messageHandler.sendInfoMessage("Calculating Element Sizes...");
    return imageGeom.findElementSizes(false);
  }

  return {};
}

/**
 * @class RectGridSummationImpl
 * @brief Counts RectGrid cells and sums their areas or volumes.
 * @tparam CellSizeFunctorT Supplies one cell area or volume from the flat cell index and the X, Y, and Z indices.
 *
 * Workers use thread-local counts, sums, and Kahan compensators.
 */
template <typename CellSizeFunctorT>
class RectGridSummationImpl
{
public:
  /**
   * @brief Initializes a RectGrid summation worker.
   * @param voxelCounts Receives thread-local feature counts.
   * @param volumes Receives thread-local feature area or volume sums.
   * @param dims Supplies RectGrid dimensions.
   * @param featureIds Supplies Feature IDs.
   * @param cellSizeFunctor Supplies cell areas or volumes.
   * @param shouldCancel Signals cancellation between Z slices.
   * @pre All arguments outlive the worker execution.
   */
  RectGridSummationImpl(FeatureVoxelCountsTType& voxelCounts, FeatureVolumesTType& volumes, const SizeVec3Type& dims, const Int32AbstractDataStoreType& featureIds,
                        const CellSizeFunctorT& cellSizeFunctor, const std::atomic_bool& shouldCancel)
  : m_VoxelCounts(voxelCounts)
  , m_Volumes(volumes)
  , m_Dims(dims)
  , m_FeatureIds(featureIds)
  , m_CellSizeFunctor(cellSizeFunctor)
  , m_ShouldCancel(shouldCancel)
  {
  }

  /**
   * @brief Sums one Z-slice interval.
   * @param start Identifies the first Z slice.
   * @param end Identifies one past the last Z slice.
   */
  void convert(const usize start, const usize end) const
  {
    std::vector<uint64>& threadLocalVoxelCounts = m_VoxelCounts.local();
    std::vector<float64>& threadLocalVolumes = m_Volumes.local();

    // Kahan compensation retains low-order area or volume contributions.
    std::vector<float64> featureCompensators(threadLocalVolumes.size(), 0.0);
    for(usize zIndex = start; zIndex < end; zIndex++)
    {
      if(m_ShouldCancel)
      {
        return;
      }
      const int64 zStride = static_cast<int64>(m_Dims[0] * m_Dims[1] * zIndex);
      for(usize yIndex = 0; yIndex < m_Dims[1]; yIndex++)
      {
        const int64 yStride = static_cast<int64>(m_Dims[0] * yIndex);
        for(usize xIndex = 0; xIndex < m_Dims[0]; xIndex++)
        {
          const int64 voxelIdx = static_cast<int64>(zStride + yStride + xIndex);
          const int32 voxelFeatureId = m_FeatureIds.getValue(voxelIdx);
          threadLocalVoxelCounts[voxelFeatureId]++;

          const float64 value = m_CellSizeFunctor(voxelIdx, xIndex, yIndex, zIndex) - featureCompensators[voxelFeatureId];
          const float64 volSum = threadLocalVolumes[voxelFeatureId] + value;
          featureCompensators[voxelFeatureId] = (volSum - threadLocalVolumes[voxelFeatureId]) - value;
          threadLocalVolumes[voxelFeatureId] = volSum;
        }
      }
    }
  }

  /**
   * @brief Sums an assigned Z range.
   * @param range Identifies the Z-slice interval.
   */
  void operator()(const Range& range) const
  {
    convert(range.min(), range.max());
  }

private:
  FeatureVoxelCountsTType& m_VoxelCounts;
  FeatureVolumesTType& m_Volumes;
  const SizeVec3Type& m_Dims;
  const Int32AbstractDataStoreType& m_FeatureIds;
  const CellSizeFunctorT& m_CellSizeFunctor;
  const std::atomic_bool& m_ShouldCancel;
};

/**
 * @brief Sums RectGrid cell sizes for each feature and stores the feature outputs.
 * @tparam CellSizeFunctorT Supplies one cell area or volume from the flat cell index and the X, Y, and Z indices.
 * @tparam EquivalentDiameterFunctorT Calculates one equivalent diameter from a feature area or volume.
 * @param dims Supplies RectGrid dimensions.
 * @param cellSizeFunctor Supplies cell areas or volumes. Workers call it concurrently.
 * @param equivalentDiameterFunctor Calculates equivalent diameters.
 * @param volumes Receives feature areas or volumes.
 * @param equivalentDiameters Receives equivalent circular or spherical diameters.
 * @param numElements Receives voxel counts.
 * @param featureIds Supplies Feature IDs.
 * @param messageHandler Supplies progress messages.
 * @param shouldCancel Signals cancellation between Z slices or features.
 * @return Success, or a feature-count error.
 *
 * requireStoresInMemory() considers Feature IDs only. It does not pin or synchronize Feature IDs
 * or the data that cellSizeFunctor reads.
 */
template <typename CellSizeFunctorT, typename EquivalentDiameterFunctorT>
Result<> SumRectGridFeatures(const SizeVec3Type& dims, const CellSizeFunctorT& cellSizeFunctor, const EquivalentDiameterFunctorT& equivalentDiameterFunctor, Float32AbstractDataStoreType& volumes,
                             Float32AbstractDataStoreType& equivalentDiameters, Int32AbstractDataStoreType& numElements, const Int32AbstractDataStoreType& featureIds,
                             const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
{
  ThrottledMessageHandler progressThrottle(messageHandler);

  const usize numFeatures = volumes.getNumberOfTuples();
  std::vector<uint64> featureVoxelCounts(numFeatures, 0);
  std::vector<float64> featureVolumes(numFeatures, 0.0);

  // Count each feature and sum cell sizes with thread-local Z ranges.
  FeatureVoxelCountsTType threadLocalVoxelCounts([numFeatures] { return std::vector<uint64>(numFeatures, 0); });
  FeatureVolumesTType threadLocalVolumes([numFeatures] { return std::vector<float64>(numFeatures, 0); });
  ParallelDataAlgorithm dataAlg;
  dataAlg.setRange(0, dims[2]);
  // The scheduling guard includes Feature IDs only. It does not pin or synchronize element sizes.
  IParallelAlgorithm::AlgorithmStoresType algStores;
  algStores.push_back(&featureIds);
  dataAlg.requireStoresInMemory(algStores);
  dataAlg.execute(RectGridSummationImpl<CellSizeFunctorT>(threadLocalVoxelCounts, threadLocalVolumes, dims, featureIds, cellSizeFunctor, shouldCancel));

  if(shouldCancel)
  {
    return {};
  }

  // Reduce thread-local voxel counts after all Z ranges complete.
  threadLocalVoxelCounts.combine_each([&](const std::vector<uint64>& localCounts) { std::ranges::transform(localCounts, featureVoxelCounts, featureVoxelCounts.begin(), std::plus{}); });
  // Combine thread-local sums with Kahan compensation.
  std::vector<float64> featureCompensators(numFeatures, 0.0);
  threadLocalVolumes.combine_each([&](const std::vector<float64>& localVolumes) {
    for(usize featureIdx = 0; featureIdx < localVolumes.size(); featureIdx++)
    {
      const float64 value = localVolumes[featureIdx] - featureCompensators[featureIdx];
      const float64 volSum = featureVolumes[featureIdx] + value;
      featureCompensators[featureIdx] = (volSum - featureVolumes[featureIdx]) - value;
      featureVolumes[featureIdx] = volSum;
    }
  });

  if(shouldCancel)
  {
    return {};
  }

  messageHandler.sendInfoMessage("Feature Level: Storing Voxel Counts and Calculating Equivalent Diameters...");
  for(usize featureIdx = 1; featureIdx < numFeatures; featureIdx++)
  {
    if(shouldCancel)
    {
      return {};
    }

    progressThrottle.updatePercent(" - Calculating", featureIdx, numFeatures);

    if(featureVoxelCounts[featureIdx] > k_MaxVoxelCount)
    {
      return MakeErrorResult(k_BadFeatureCount, fmt::format("Feature {} contains more voxels ({}) than the 32-bit integer limit ({}).", featureIdx, featureVoxelCounts[featureIdx], k_MaxVoxelCount));
    }

    numElements.setValue(featureIdx, static_cast<int32>(featureVoxelCounts[featureIdx]));
    volumes.setValue(featureIdx, static_cast<float32>(featureVolumes[featureIdx]));
    equivalentDiameters.setValue(featureIdx, static_cast<float32>(equivalentDiameterFunctor(featureVolumes[featureIdx])));
  }

  return {};
}

/**
 * @brief Computes RectGrid feature sizes with direct feature access.
 * @param rectGridGeom Supplies dimensions, bounds, and generated element sizes.
 * @param volumes Receives feature area or volume.
 * @param equivalentDiameters Receives equivalent circular or spherical diameters.
 * @param numElements Receives voxel counts.
 * @param featureIds Supplies Feature IDs.
 * @param saveElementSizes True to retain generated element sizes.
 * @param messageHandler Supplies progress messages.
 * @param shouldCancel Signals cancellation between Z slices or features.
 * @return Success, or a bounds, element-size, or feature-count error.
 *
 * A grid with one flat axis uses cell areas from the bounds of the two active axes. A 3D grid uses the
 * element sizes array.
 */
Result<> ProcessRectGridGeom(RectGridGeom& rectGridGeom, Float32AbstractDataStoreType& volumes, Float32AbstractDataStoreType& equivalentDiameters, Int32AbstractDataStoreType& numElements,
                             const Int32AbstractDataStoreType& featureIds, const bool saveElementSizes, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
{
  const SizeVec3Type dims = rectGridGeom.getDimensions();

  if(std::ranges::count(rectGridGeom.getActiveAxes(), true) == 2)
  {
    messageHandler.sendInfoMessage("Single-layer grid detected. Proceeding with 2D calculations...");
    auto factorsResult = rectGridGeom.getCellMeasureFactors();
    if(factorsResult.invalid())
    {
      return ConvertResult(std::move(factorsResult));
    }
    const auto& factors = factorsResult.value();

    messageHandler.sendInfoMessage("Cell Level: Finding Voxel Counts and Summing Areas...");
    Result<> result = SumRectGridFeatures(
        dims, [&factors](usize /*voxelIdx*/, usize xIndex, usize yIndex, usize zIndex) { return factors[0][xIndex] * (factors[1][yIndex] * factors[2][zIndex]); },
        [](float64 featureArea) { return 2.0 * std::sqrt(featureArea / k_ECDAreaDenominator); }, volumes, equivalentDiameters, numElements, featureIds, messageHandler, shouldCancel);
    result = MergeResults(ConvertResult(std::move(factorsResult)), std::move(result));
    if(result.invalid() || shouldCancel || !saveElementSizes)
    {
      return result;
    }

    // The saved element sizes are 3D cell volumes, also for a 2D grid.
    messageHandler.sendInfoMessage("Calculating Element Sizes...");
    return MergeResults(std::move(result), rectGridGeom.findElementSizes(false));
  }

  messageHandler.sendInfoMessage("Finding Element Sizes...");
  Result<> result = rectGridGeom.findElementSizes(false);
  if(result.invalid())
  {
    return result;
  }

  const Float32AbstractDataStoreType& elemSizes = rectGridGeom.getElementSizes()->getDataStoreRef();

  messageHandler.sendInfoMessage("Cell Level: Finding Voxel Counts and Summing Volumes...");
  result = MergeResults(std::move(result), SumRectGridFeatures(
                                               dims, [&elemSizes](usize voxelIdx, usize /*xIndex*/, usize /*yIndex*/, usize /*zIndex*/) { return static_cast<float64>(elemSizes.getValue(voxelIdx)); },
                                               [](float64 featureVolume) { return 2.0 * std::cbrt(featureVolume / k_ESDVolumeDenominator); }, volumes, equivalentDiameters, numElements, featureIds,
                                               messageHandler, shouldCancel));
  if(result.invalid() || shouldCancel)
  {
    return result;
  }

  if(!saveElementSizes)
  {
    messageHandler.sendInfoMessage("Cleaning Up Element Sizes...");
    rectGridGeom.deleteElementSizes();
  }

  return result;
}
} // namespace

ComputeFeatureSizesDirect::ComputeFeatureSizesDirect(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                     const ComputeFeatureSizesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ComputeFeatureSizesDirect::operator()()
{
  const IFilter::MessageHandler& messageHandler = m_MessageHandler;

  const bool saveElementSizes = m_InputValues->save_element_sizes;

  messageHandler.sendInfoMessage("Validating Feature Ids and Feature Attribute Matrix...");
  const DataPath featureIdsArrayPath = m_InputValues->feature_ids_path;
  const auto* featureIdsArrayPtr = m_DataStructure.getDataAs<Int32ArrayType>(featureIdsArrayPath);
  {
    const DataPath featureAttributeMatrixPath = m_InputValues->feature_attribute_matrix_path;
    Result<> validateNumFeatResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, featureAttributeMatrixPath, *featureIdsArrayPtr, false, m_MessageHandler);
    if(validateNumFeatResult.invalid())
    {
      return validateNumFeatResult;
    }
  }

  const DataPath geomPath = m_InputValues->input_image_geometry_path;
  auto& geom = m_DataStructure.getDataRefAs<IGeometry>(geomPath);
  const auto& featureIds = featureIdsArrayPtr->getDataStoreRef();

  const DataPath featureAttributeMatrixPath = m_InputValues->feature_attribute_matrix_path;
  const DataPath volumesPath = featureAttributeMatrixPath.createChildPath(m_InputValues->volumes_name);
  const DataPath equivDiamPath = featureAttributeMatrixPath.createChildPath(m_InputValues->equivalent_diameters_name);
  const DataPath numElementsPath = featureAttributeMatrixPath.createChildPath(m_InputValues->num_elements_name);

  auto& volumes = m_DataStructure.getDataAs<Float32ArrayType>(volumesPath)->getDataStoreRef();
  auto& equivalentDiameters = m_DataStructure.getDataAs<Float32ArrayType>(equivDiamPath)->getDataStoreRef();
  auto& numElements = m_DataStructure.getDataAs<Int32ArrayType>(numElementsPath)->getDataStoreRef();

  const IGeometry::Type geomType = geom.getGeomType();
  if(geomType == IGeometry::Type::Image)
  {
    messageHandler.sendInfoMessage("Beginning Processing Features in Image Geometry...");
    auto& imageGeom = dynamic_cast<ImageGeom&>(geom);
    return ProcessImageGeom(imageGeom, volumes, equivalentDiameters, numElements, featureIds, saveElementSizes, messageHandler, m_ShouldCancel);
  }
  if(geomType == IGeometry::Type::RectGrid)
  {
    messageHandler.sendInfoMessage("Beginning Processing Features in Rectilinear Grid Geometry...");
    auto& rectGridGeom = dynamic_cast<RectGridGeom&>(geom);
    return ProcessRectGridGeom(rectGridGeom, volumes, equivalentDiameters, numElements, featureIds, saveElementSizes, messageHandler, m_ShouldCancel);
  }

  return {};
}
