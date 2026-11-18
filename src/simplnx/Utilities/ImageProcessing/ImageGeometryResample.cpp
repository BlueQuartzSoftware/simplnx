#include "simplnx/Utilities/ImageProcessing/ImageGeometryResample.hpp"

#include "simplnx/Common/ScratchBuffer.hpp"
#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Actions/RenameDataAction.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"
#include "simplnx/Utilities/ParallelAlgorithmUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ParallelTaskAlgorithm.hpp"
#include "simplnx/Utilities/SamplingUtils.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

using namespace nx::core;

namespace
{
constexpr nx::core::int32 k_AxisConversionRepresentation = -86137;
constexpr nx::core::int32 k_InvalidPreparedSpacing = -86136;
constexpr nx::core::int32 k_InvalidPreparedOrigin = -86228;
constexpr nx::core::int32 k_PreparedCellCountTooLarge = -86229;
constexpr nx::core::int32 k_PreparedRowCountTooLarge = -86230;
constexpr nx::core::int32 k_PreparedArrayRowCountTooLarge = -86231;
constexpr nx::core::int32 k_PreparedArrayValueCountTooLarge = -86232;
constexpr nx::core::int32 k_PreparedArrayByteCountTooLarge = -86233;
constexpr nx::core::int32 k_PreparedAxisTooLarge = -86234;
constexpr nx::core::int32 k_ProvisionalProductWarning = -86131;
constexpr nx::core::int32 k_ProvisionalDimensionWarning = -86130;
constexpr nx::core::int32 k_ProvisionalSpacingWarning = -86129;
constexpr nx::core::int32 k_TupleProductRepresentation = -86128;
constexpr nx::core::int32 k_DimensionRepresentation = -86127;
constexpr nx::core::int32 k_DerivedSpacingRepresentation = -86126;

const std::string k_TempGeometryName = ".resampled_image_geometry";
constexpr ChoicesParameter::ValueType k_SpacingModeIndex = 0;
constexpr ChoicesParameter::ValueType k_ScalingModeIndex = 1;
constexpr ChoicesParameter::ValueType k_ExactDimensionsModeIndex = 2;

// Destination rows completed between shared-seam reports.
constexpr usize k_ProgressRowBatch = 256;

// This sentinel marks a destination position outside the source bounds.
constexpr usize k_InvalidAxisIndex = std::numeric_limits<usize>::max();

/**
 * @brief Resamples one cell-data array by nearest-source-cell lookup.
 * @tparam T Specifies the array value type.
 *
 * The algorithm reads and writes complete X rows. This keeps store access proportional to the row count.
 * The algorithm reuses a source row when consecutive destination rows have the same mapping. Buffers are bounded by one row.
 */
template <typename T>
class ResampleImageGeomArrayImpl
{
public:
  ResampleImageGeomArrayImpl(ResampleImageGeom* algorithm, const IDataArray& srcArray, IDataArray& destArray, const ImageGeom& srcImageGeom, const ImageGeom& destImageGeom,
                             const std::atomic_bool& shouldCancel, copy_from_array::ParallelTaskResult& taskResult)
  : m_AlgorithmPtr(algorithm)
  , m_SrcArray(srcArray)
  , m_DestArray(destArray)
  , m_SrcImageGeom(srcImageGeom)
  , m_DestImageGeom(destImageGeom)
  , m_ShouldCancel(shouldCancel)
  , m_TaskResult(taskResult)
  {
  }

  void operator()() const
  {
    const auto& srcDataStore = m_SrcArray.template getIDataStoreRefAs<AbstractDataStore<T>>();
    auto& destDataStore = m_DestArray.template getIDataStoreRefAs<AbstractDataStore<T>>();

    const SizeVec3Type srcDims = m_SrcImageGeom.getDimensions();
    const SizeVec3Type destDims = m_DestImageGeom.getDimensions();
    const FloatVec3Type srcOrigin = m_SrcImageGeom.getOrigin();
    const FloatVec3Type srcSpacing = m_SrcImageGeom.getSpacing();
    const FloatVec3Type destOrigin = m_DestImageGeom.getOrigin();
    const FloatVec3Type destSpacing = m_DestImageGeom.getSpacing();

    // Precompute the independent source-cell mapping for each axis.
    auto xResult = ResampleImageGeom::ComputeAxisSourceIndices(destDims[0], destOrigin[0], destSpacing[0], srcDims[0], srcOrigin[0], srcSpacing[0]);
    if(xResult.invalid())
    {
      m_TaskResult.store(ConvertResult(std::move(xResult)));
      return;
    }
    auto yResult = ResampleImageGeom::ComputeAxisSourceIndices(destDims[1], destOrigin[1], destSpacing[1], srcDims[1], srcOrigin[1], srcSpacing[1]);
    if(yResult.invalid())
    {
      m_TaskResult.store(ConvertResult(std::move(yResult)));
      return;
    }
    auto zResult = ResampleImageGeom::ComputeAxisSourceIndices(destDims[2], destOrigin[2], destSpacing[2], srcDims[2], srcOrigin[2], srcSpacing[2]);
    if(zResult.invalid())
    {
      m_TaskResult.store(ConvertResult(std::move(zResult)));
      return;
    }
    const auto& xIndices = xResult.value();
    const auto& yIndices = yResult.value();
    const auto& zIndices = zResult.value();

    const usize numComponents = m_DestArray.getNumberOfComponents();
    const usize destRowLength = destDims[0] * numComponents;
    const usize srcRowLength = srcDims[0] * numComponents;

    // Reuse row buffers so working memory is independent of the total cell count.
    ScratchBuffer<T> destRowBuffer(destRowLength);
    ScratchBuffer<T> srcRowBuffer(srcRowLength);

    // When every destination column maps to a source column the gather below overwrites the whole row,
    // so the row only needs to be zeroed when some column (or the whole row) has no source.
    const bool anyUnmappedX = std::ranges::find(xIndices, k_InvalidAxisIndex) != xIndices.end();

    bool haveCachedSrcRow = false;
    usize cachedYIndex = k_InvalidAxisIndex;
    usize cachedZIndex = k_InvalidAxisIndex;

    // Rows are too small a unit to enter the shared seam on. Batch them so the lock is taken once
    // per k_ProgressRowBatch rows, and flush whatever remains when this worker finishes.
    usize pendingRows = 0;

    for(usize z = 0; z < destDims[2]; z++)
    {
      if(m_ShouldCancel || m_TaskResult.shouldAbort())
      {
        return;
      }

      const usize zIndex = zIndices[z];
      for(usize y = 0; y < destDims[1]; y++)
      {
        const usize yIndex = yIndices[y];
        const bool rowHasSource = (zIndex != k_InvalidAxisIndex) && (yIndex != k_InvalidAxisIndex);

        if(!rowHasSource || anyUnmappedX)
        {
          // Matches the original per-voxel fillTuple(0) fallback for an out-of-bounds source lookup.
          std::fill_n(destRowBuffer.data(), destRowLength, static_cast<T>(0));
        }

        if(rowHasSource)
        {
          // Reuse the cached source row when upsampling maps consecutive destination rows to it.
          if(!haveCachedSrcRow || yIndex != cachedYIndex || zIndex != cachedZIndex)
          {
            const usize srcRowStart = ((srcDims[0] * srcDims[1] * zIndex) + (srcDims[0] * yIndex)) * numComponents;
            Result<> readResult = srcDataStore.copyIntoBuffer(srcRowStart, nonstd::span<T>(srcRowBuffer.data(), srcRowLength));
            if(readResult.invalid())
            {
              m_TaskResult.store(std::move(readResult));
              return;
            }
            cachedYIndex = yIndex;
            cachedZIndex = zIndex;
            haveCachedSrcRow = true;
          }

          // Gather mapped values in memory without per-voxel store access.
          for(usize x = 0; x < destDims[0]; x++)
          {
            const usize xIndex = xIndices[x];
            T* destTuplePtr = destRowBuffer.data() + (x * numComponents);
            if(xIndex != k_InvalidAxisIndex)
            {
              const T* srcTuplePtr = srcRowBuffer.data() + (xIndex * numComponents);
              std::copy_n(srcTuplePtr, numComponents, destTuplePtr);
            }
          }
        }

        // Bulk-write the fully assembled destination row in a single store access.
        const usize destRowStart = ((z * destDims[1] * destDims[0]) + (y * destDims[0])) * numComponents;
        Result<> writeResult = destDataStore.copyFromBuffer(destRowStart, nonstd::span<const T>(destRowBuffer.data(), destRowLength));
        if(writeResult.invalid())
        {
          m_TaskResult.store(std::move(writeResult));
          return;
        }

        pendingRows++;
        if(pendingRows >= k_ProgressRowBatch)
        {
          m_AlgorithmPtr->sendThreadSafeProgressMessage(pendingRows);
          pendingRows = 0;
        }
      }
    }

    if(pendingRows > 0)
    {
      m_AlgorithmPtr->sendThreadSafeProgressMessage(pendingRows);
    }
  }

private:
  ResampleImageGeom* m_AlgorithmPtr = nullptr;
  const IDataArray& m_SrcArray;
  IDataArray& m_DestArray;
  const ImageGeom& m_SrcImageGeom;
  const ImageGeom& m_DestImageGeom;
  const std::atomic_bool& m_ShouldCancel;
  copy_from_array::ParallelTaskResult& m_TaskResult;
};
} // namespace

// -----------------------------------------------------------------------------
// -----------------------------------------------------------------------------
Result<ResampledImageLayout> nx::core::ComputeResampledImageLayout(const ImageGeom& source, const ResampleImageGeomInputValues& inputValues)
{
  ResampledImageLayout layout;
  const auto sourceDimensions = source.getDimensions();
  const auto sourceSpacing = source.getSpacing();
  const float64 exclusiveBound = std::ldexp(1.0, std::numeric_limits<usize>::digits);
  usize product = 1;
  for(usize axis = 0; axis < 3; ++axis)
  {
    float32 spacing = 0;
    if(inputValues.resampling_mode == k_ScalingModeIndex)
    {
      spacing = sourceSpacing[axis] / (inputValues.scaling[axis] / 100);
    }
    else if(inputValues.resampling_mode == k_ExactDimensionsModeIndex)
    {
      spacing = sourceSpacing[axis] * static_cast<float32>(sourceDimensions[axis]) / static_cast<float32>(inputValues.exact_dimensions[axis]);
    }
    else
    {
      spacing = inputValues.spacing[axis];
    }
    if(inputValues.resampling_mode != k_SpacingModeIndex && (!std::isfinite(spacing) || spacing <= 0))
    {
      return MakeErrorResult<ResampledImageLayout>(k_DerivedSpacingRepresentation,
                                                   fmt::format("Image Geometry '{}' has invalid New Spacing on the {} axis ({}). The input spacing is {} and the input dimension is {}. Check Scale "
                                                               "Factor (percentages) ({}) or Exact Dimensions (pixels) ({}).",
                                                               inputValues.selected_image_geometry_path.toString(), "XYZ"[axis], spacing, sourceSpacing[axis], sourceDimensions[axis],
                                                               inputValues.resampling_mode == k_ScalingModeIndex ? inputValues.scaling[axis] : 100.0F,
                                                               inputValues.resampling_mode == k_ExactDimensionsModeIndex ? inputValues.exact_dimensions[axis] : uint64{0}));
    }
    layout.spacing[axis] = spacing;
    const float32 quotient = (sourceSpacing[axis] * static_cast<float32>(sourceDimensions[axis])) / spacing;
    if(!std::isfinite(quotient) || quotient < 0 || static_cast<float64>(quotient) >= exclusiveBound)
    {
      return MakeErrorResult<ResampledImageLayout>(k_DimensionRepresentation, fmt::format("Image Geometry '{}' cannot use the calculated cell count on the {} axis ({}). The count must be between 0 "
                                                                                          "and {} (exclusive). The input dimension is {}, the input spacing is {} and New Spacing is {}.",
                                                                                          inputValues.selected_image_geometry_path.toString(), "XYZ"[axis], quotient, exclusiveBound,
                                                                                          sourceDimensions[axis], sourceSpacing[axis], spacing));
    }
    layout.dimensions[axis] = std::max<usize>(1, static_cast<usize>(quotient));
  }
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(layout.dimensions[axis] > std::numeric_limits<usize>::max() / product)
    {
      return MakeErrorResult<ResampledImageLayout>(k_TupleProductRepresentation, fmt::format("Image Geometry '{}' would have too many cells after resampling: {}.",
                                                                                             inputValues.selected_image_geometry_path.toString(), StringUtilities::formatDimensions3D(layout.dimensions)));
    }
    product *= layout.dimensions[axis];
  }
  return {layout};
}

// -----------------------------------------------------------------------------
Result<std::vector<usize>> ResampleImageGeom::ComputeAxisSourceIndices(usize destDim, float64 destOrigin, float64 destSpacing, usize srcDim, float64 srcOrigin, float64 srcSpacing)
{
  std::vector<usize> indices(destDim, k_InvalidAxisIndex);
  const float64 sourceMaximum = static_cast<float64>(srcDim) * srcSpacing + srcOrigin;
  const float64 exclusiveBound = std::ldexp(1.0, std::numeric_limits<usize>::digits);
  for(usize index = 0; index < destDim; ++index)
  {
    const float64 coordinate = static_cast<float64>(index) * destSpacing + destOrigin;
    if(coordinate < srcOrigin || coordinate > sourceMaximum)
    {
      continue;
    }
    const float64 quotient = std::floor((coordinate - srcOrigin) / srcSpacing);
    if(!std::isfinite(quotient) || quotient < 0 || quotient >= exclusiveBound)
    {
      return MakeErrorResult<std::vector<usize>>(k_AxisConversionRepresentation,
                                                 fmt::format("Resampling axis conversion at destination index {} has coordinate {} and source quotient {}. The quotient must be finite, nonnegative "
                                                             "and below exclusive bound {} (source origin={}, spacing={}, dimension={}).",
                                                             index, coordinate, quotient, exclusiveBound, srcOrigin, srcSpacing, srcDim));
    }
    const usize sourceIndex = static_cast<usize>(quotient);
    if(sourceIndex < srcDim)
    {
      indices[index] = sourceIndex;
    }
  }
  return {std::move(indices)};
}

// -----------------------------------------------------------------------------
namespace
{
Result<> ValidatePreparedGeometry(const DataStructure& dataStructure, const ResampleImageGeomInputValues& inputValues)
{
  for(const auto& path : {inputValues.selected_image_geometry_path, inputValues.created_image_geometry_path})
  {
    const auto& geometry = dataStructure.getDataRefAs<ImageGeom>(path);
    const auto dimensions = geometry.getDimensions();
    const auto spacing = geometry.getSpacing();
    const auto origin = geometry.getOrigin();
    usize tuples = 1;
    for(usize axis = 0; axis < 3; ++axis)
    {
      if(!std::isfinite(spacing[axis]) || spacing[axis] <= 0)
      {
        return MakeErrorResult(k_InvalidPreparedSpacing,
                               fmt::format("Image Geometry '{}' has invalid spacing on the {} axis ({}). Use a geometry with finite, positive spacing.", path.toString(), "XYZ"[axis], spacing[axis]));
      }
      if(!std::isfinite(origin[axis]))
      {
        return MakeErrorResult(k_InvalidPreparedOrigin,
                               fmt::format("Image Geometry '{}' has an invalid origin on the {} axis ({}). Use a geometry with a finite origin.", path.toString(), "XYZ"[axis], origin[axis]));
      }
    }
    if(dimensions[0] == 0 || dimensions[1] == 0 || dimensions[2] == 0)
    {
      tuples = 0;
    }
    else
    {
      for(usize axis = 0; axis < 3; ++axis)
      {
        if(dimensions[axis] > std::numeric_limits<usize>::max() / tuples)
        {
          return MakeErrorResult(k_PreparedCellCountTooLarge,
                                 fmt::format("Image Geometry '{}' has too many cells ({}). Reduce the dimensions.", path.toString(), StringUtilities::formatDimensions3D(dimensions)));
        }
        tuples *= dimensions[axis];
      }
    }
    if(dimensions[2] != 0 && dimensions[1] > std::numeric_limits<usize>::max() / dimensions[2])
    {
      return MakeErrorResult(k_PreparedRowCountTooLarge, fmt::format("Image Geometry '{}' has too many rows (Y={}, Z={}). Reduce the dimensions.", path.toString(), dimensions[1], dimensions[2]));
    }
    const usize rows = dimensions[1] * dimensions[2];
    if(path == inputValues.created_image_geometry_path && rows != 0 && geometry.getCellDataRef().getSize() > std::numeric_limits<usize>::max() / rows)
    {
      return MakeErrorResult(k_PreparedArrayRowCountTooLarge,
                             fmt::format("Image Geometry '{}' has too many rows to copy ({} arrays, {} rows per array). Reduce the dimensions or the number of arrays.", path.toString(),
                                         geometry.getCellDataRef().getSize(), rows));
    }
    for(const auto& [identifier, object] : geometry.getCellDataRef())
    {
      const auto& array = dynamic_cast<const IDataArray&>(*object);
      const usize components = array.getNumberOfComponents();
      const usize elementBytes = GetDataTypeSize(array.getDataType());
      const usize maximum = std::numeric_limits<usize>::max();
      if(components != 0 && (tuples > maximum / components || dimensions[0] > maximum / components))
      {
        return MakeErrorResult(k_PreparedArrayValueCountTooLarge,
                               fmt::format("Array '{}' in Image Geometry '{}' has too many values ({} cells, {} cells per row, {} components per cell). Reduce the dimensions.", array.getName(),
                                           path.toString(), tuples, dimensions[0], components));
      }
      if(tuples * components > maximum / elementBytes || dimensions[0] * components > maximum / elementBytes)
      {
        return MakeErrorResult(k_PreparedArrayByteCountTooLarge,
                               fmt::format("Array '{}' in Image Geometry '{}' is too large ({} cells, {} cells per row, {} components per cell, {} bytes per value). Reduce the dimensions.",
                                           array.getName(), path.toString(), tuples, dimensions[0], components, elementBytes));
      }
    }
    if(path == inputValues.created_image_geometry_path &&
       (dimensions[0] > std::vector<usize>{}.max_size() || dimensions[1] > std::vector<usize>{}.max_size() || dimensions[2] > std::vector<usize>{}.max_size()))
    {
      return MakeErrorResult(k_PreparedAxisTooLarge, fmt::format("Image Geometry '{}' has too many cells on one axis ({}). The maximum per axis is {}. Reduce the dimensions.", path.toString(),
                                                                 StringUtilities::formatDimensions3D(dimensions), std::vector<usize>{}.max_size()));
    }
  }
  return {};
}

} // namespace

IFilter::PreflightResult nx::core::PreflightImageGeometryResample(const DataStructure& dataStructure, const ResampleImageGeomInputValues& inputValues)
{
  ResampleImageGeomInputValues resolvedValues = inputValues;
  DataPath destImagePath = inputValues.created_image_geometry_path;
  const DataPath& srcImagePath = inputValues.selected_image_geometry_path;

  Result<OutputActions> resultOutputActions;
  std::vector<IFilter::PreflightValue> preflightUpdatedValues;

  const auto& srcImageGeom = dataStructure.getDataRefAs<ImageGeom>(srcImagePath);
  const auto srcOrigin = srcImageGeom.getOrigin().toContainer<std::vector<float32>>();
  auto layoutResult = ComputeResampledImageLayout(srcImageGeom, inputValues);
  ResampledImageLayout layout;
  if(layoutResult.invalid())
  {
    const auto& error = layoutResult.errors().front();
    const int32 warningCode = error.code == k_DerivedSpacingRepresentation ? k_ProvisionalSpacingWarning :
                              error.code == k_DimensionRepresentation      ? k_ProvisionalDimensionWarning :
                                                                             k_ProvisionalProductWarning;
    resultOutputActions.warnings().push_back({warningCode, fmt::format("{} The preview uses one cell per axis. The filter calculates the final dimensions and spacing when it runs.", error.message)});
  }
  else
  {
    layout = layoutResult.value();
  }
  resolvedValues.spacing = layout.spacing.toContainer<std::vector<float32>>();
  std::vector<usize> geometryDimensions = layout.dimensions.toContainer<std::vector<usize>>();
  std::vector<usize> dataArrayShape = {geometryDimensions[2], geometryDimensions[1], geometryDimensions[0]};
  std::vector<DataPath> ignorePaths;

  if(inputValues.remove_original_image_geom)
  {
    auto tempPathVector = srcImagePath.getPathVector();
    std::string tempName = "." + tempPathVector.back();
    tempPathVector.back() = tempName;
    const DataPath tempPath(tempPathVector);
    resultOutputActions.value().appendDeferredAction(std::make_unique<RenameDataAction>(srcImagePath, tempName));
    resultOutputActions.value().appendDeferredAction(std::make_unique<DeleteDataAction>(tempPath));

    tempPathVector = srcImagePath.getPathVector();
    tempName = k_TempGeometryName;
    tempPathVector.back() = tempName;
    destImagePath = DataPath({tempPathVector});
  }

  const AttributeMatrix* selectedCellDataPtr = srcImageGeom.getCellData();
  if(selectedCellDataPtr == nullptr)
  {
    return IFilter::MakePreflightErrorResult(-5851, fmt::format("'{}' must have cell data attribute matrix", srcImagePath.toString()));
  }
  const std::string cellDataName = selectedCellDataPtr->getName();
  ignorePaths.push_back(srcImagePath.createChildPath(cellDataName));

  resultOutputActions.value().appendAction(std::make_unique<CreateImageGeometryAction>(
      destImagePath, geometryDimensions, srcOrigin, CreateImageGeometryAction::OriginType{resolvedValues.spacing[0], resolvedValues.spacing[1], resolvedValues.spacing[2]}, cellDataName,
      srcImageGeom.getUnits()));

  const DataPath newCellAttributeMatrixPath = destImagePath.createChildPath(cellDataName);
  for(const auto& [identifier, object] : *selectedCellDataPtr)
  {
    const auto& srcArray = dynamic_cast<const IDataArray&>(*object);
    const DataType dataType = srcArray.getDataType();
    ShapeType componentShape = srcArray.getIDataStoreRef().getComponentShape();
    const DataPath dataArrayPath = newCellAttributeMatrixPath.createChildPath(srcArray.getName());
    resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(dataType, dataArrayShape, std::move(componentShape), dataArrayPath));
  }

  preflightUpdatedValues.push_back(
      {"Input Geometry Info", geometry_helpers::description::GenerateGeometryInfo(srcImageGeom.getDimensions(), srcImageGeom.getSpacing(), srcImageGeom.getOrigin(), srcImageGeom.getUnits())});
  preflightUpdatedValues.push_back(
      {"Resampled Image Geometry Info", geometry_helpers::description::GenerateGeometryInfo(geometryDimensions, resolvedValues.spacing, srcOrigin, srcImageGeom.getUnits())});

  // The cleared Feature AM keeps its source shape until optional renumbering.
  if(inputValues.clear_feature_attribute_matrix)
  {
    const DataPath& cellFeatureAttributeMatrixPath = inputValues.cell_feature_attribute_matrix;
    const auto* srcCellFeatureDataPtr = dataStructure.getDataAs<AttributeMatrix>(cellFeatureAttributeMatrixPath);
    if(srcCellFeatureDataPtr == nullptr)
    {
      return IFilter::MakePreflightErrorResult(-55502, fmt::format("Could not find the selected Attribute Matrix '{}'", cellFeatureAttributeMatrixPath.toString()));
    }
    auto featureAmResult = ValidateFeatureAttributeMatrixInGeometry(dataStructure, srcImagePath, cellFeatureAttributeMatrixPath, -55503, "Feature Attribute Matrix");
    if(featureAmResult.invalid())
    {
      featureAmResult.errors().front().message += " Select an Attribute Matrix that is a direct child of the geometry, or turn off 'Clear Feature Attribute Matrix'.";
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(featureAmResult))};
    }
    auto elementDataResult = ValidateFeatureAttributeMatrixNotElementData(dataStructure, cellFeatureAttributeMatrixPath);
    if(elementDataResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(elementDataResult))};
    }
    if(inputValues.renumber_features && !IsChildOfAttributeMatrix(dataStructure, inputValues.feature_ids_array_path, *selectedCellDataPtr))
    {
      return IFilter::MakePreflightErrorResult(
          -55505, fmt::format("**Cell Feature Ids** DataArray '{}' must be in the Cell Attribute Matrix '{}' of the selected Image Geometry '{}'. Select the DataArray from that Attribute Matrix.",
                              inputValues.feature_ids_array_path.toString(), srcImagePath.createChildPath(cellDataName).toString(), srcImagePath.toString()));
    }

    ignorePaths.push_back(cellFeatureAttributeMatrixPath);
    const DataPath destCellFeatureAttributeMatrixPath = destImagePath.createChildPath(cellFeatureAttributeMatrixPath.getTargetName());
    resultOutputActions.value().appendAction(std::make_unique<CreateAttributeMatrixAction>(destCellFeatureAttributeMatrixPath, srcCellFeatureDataPtr->getShape()));

    std::string clearedList;
    for(const auto& [identifier, object] : *srcCellFeatureDataPtr)
    {
      clearedList += "\n" + cellFeatureAttributeMatrixPath.createChildPath(object->getName()).toString();
    }
    std::string message = fmt::format("The Feature Attribute Matrix '{}' is recreated in the resampled geometry with no arrays.", cellFeatureAttributeMatrixPath.toString());
    if(!clearedList.empty())
    {
      message += fmt::format(" Its values describe the original geometry and are not copied. Recompute any of the following Data Arrays:\n{}", clearedList);
    }
    if(inputValues.renumber_features)
    {
      message += "\n\nFeature Ids are renumbered.\nThe Attribute Matrix is resized to the number of features remaining after the resample.";
    }
    preflightUpdatedValues.push_back({"Cleared Feature Data", std::move(message)});
  }
  else if(inputValues.report_uncleared_feature_data)
  {
    preflightUpdatedValues.push_back({"Feature Data Not Cleared", "Attribute Matrices other than the Cell Attribute Matrix are copied to the resampled geometry unchanged. If one of them holds "
                                                                  "Feature data, its values describe the original geometry and are not valid for the resampled geometry."});
  }

  auto childPaths = GetAllChildDataPaths(dataStructure, srcImagePath, DataObject::Type::DataObject, ignorePaths);
  if(childPaths.has_value())
  {
    AppendUnchangedAttributeMatricesWarning(dataStructure, childPaths.value(), ignorePaths, "resampled geometry", resultOutputActions);
    for(const auto& childPath : childPaths.value())
    {
      const DataPath copiedChildPath = childPath.rebase(srcImagePath, destImagePath).value();
      AppendCopyDataObjectAction(dataStructure, resultOutputActions.value(), childPath, copiedChildPath,
                                 inputValues.clear_feature_attribute_matrix ? inputValues.cell_feature_attribute_matrix : DataPath{});
    }
  }

  if(inputValues.remove_original_image_geom)
  {
    resultOutputActions.value().appendDeferredAction(std::make_unique<RenameDataAction>(destImagePath, srcImagePath.getTargetName()));
    AppendDataObjectModifications(dataStructure, resultOutputActions.value().modified_actions, srcImageGeom.getCellDataPath(), {});
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

// -----------------------------------------------------------------------------
ResampleImageGeom::ResampleImageGeom(DataStructure& dataStructure, const IFilter::MessageHandler& msgHandler, const std::atomic_bool& shouldCancel, ResampleImageGeomInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(msgHandler)
, m_Throttle(msgHandler)
{
}

// -----------------------------------------------------------------------------
ResampleImageGeom::~ResampleImageGeom() noexcept = default;

// -----------------------------------------------------------------------------
const std::atomic_bool& ResampleImageGeom::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ResampleImageGeom::operator()()
{
  auto preparedResult = ValidatePreparedGeometry(m_DataStructure, *m_InputValues);
  if(preparedResult.invalid())
  {
    return preparedResult;
  }

  const auto& selectedImageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->selected_image_geometry_path);

  auto& destImageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->created_image_geometry_path);
  const auto& srcCellDataAM = selectedImageGeom.getCellDataRef();
  auto& destCellDataAM = destImageGeom.getCellDataRef();

  usize totalArrays = srcCellDataAM.getSize();
  const SizeVec3Type destDims = destImageGeom.getDimensions();
  m_Throttle.reset(totalArrays * destDims[1] * destDims[2], "Resampling cell arrays");

  // Declared before the task runner so the runner's destructor joins every worker while this holder is still alive.
  copy_from_array::ParallelTaskResult taskResult;
  ParallelTaskAlgorithm taskRunner;
  taskRunner.setParallelizationEnabled(true);

  for(const auto& [dataId, oldDataObject] : srcCellDataAM)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    const auto& oldDataArray = dynamic_cast<const IDataArray&>(*oldDataObject);
    const std::string srcName = oldDataArray.getName();
    auto& newDataArray = dynamic_cast<IDataArray&>(destCellDataAM.at(srcName));
    {
      const std::lock_guard<std::mutex> guard(m_ProgressMessageMutex);
      m_MessageHandler.sendInfoMessage(fmt::format("Resampling Data Array: '{}'", srcName));
    }

    ExecuteParallelFunction<ResampleImageGeomArrayImpl>(oldDataArray.getDataType(), taskRunner, this, oldDataArray, newDataArray, selectedImageGeom, destImageGeom, m_ShouldCancel, taskResult);
  }

  taskRunner.wait();
  Result<> arrayResult = taskResult.takeResult();
  if(arrayResult.invalid())
  {
    return arrayResult;
  }

  if(m_ShouldCancel)
  {
    return {};
  }

  // Validate Feature Ids against the source AM before compacting the resampled data.
  DataPath cellFeatureAMPath = m_InputValues->cell_feature_attribute_matrix;
  auto destImagePath = m_InputValues->created_image_geometry_path;
  DataPath featureIdsArrayPath = m_InputValues->feature_ids_array_path;

  if(m_InputValues->clear_feature_attribute_matrix && m_InputValues->renumber_features)
  {
    const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(featureIdsArrayPath);
    auto validateNumFeatResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, cellFeatureAMPath, featureIds, false, m_MessageHandler);
    if(validateNumFeatResult.invalid())
    {
      return validateNumFeatResult;
    }

    DataPath destCellFeatureAMPath = destImagePath.createChildPath(cellFeatureAMPath.getTargetName());
    // Renumber resampled Feature Ids and resize the empty destination Feature AM.
    DataPath destFeatureIdsPath = destImagePath.createChildPath(srcCellDataAM.getName()).createChildPath(featureIdsArrayPath.getTargetName());
    return sampling::RenumberFeatures(m_DataStructure, destImagePath, destCellFeatureAMPath, featureIdsArrayPath, destFeatureIdsPath, m_MessageHandler, m_ShouldCancel);
  }

  return {};
}

void ResampleImageGeom::sendThreadSafeProgressMessage(usize completedRows)
{
  std::lock_guard<std::mutex> guard(m_ProgressMessageMutex);
  m_Throttle.incrementPercent(completedRows);
}

Result<> nx::core::ResampleImageGeometry(DataStructure& dataStructure, const ResampleImageGeomInputValues& inputValues, const IFilter::MessageHandler& messageHandler,
                                         const std::atomic_bool& shouldCancel)
{
  ResampleImageGeomInputValues resolvedValues = inputValues;
  auto layout = ComputeResampledImageLayout(dataStructure.getDataRefAs<ImageGeom>(inputValues.selected_image_geometry_path), inputValues);
  if(layout.invalid())
  {
    return ConvertResult(std::move(layout));
  }
  resolvedValues.spacing = layout.value().spacing.toContainer<std::vector<float32>>();

  const auto* cellDataGroupPtr = dataStructure.getDataRefAs<ImageGeom>(resolvedValues.selected_image_geometry_path).getCellData();
  resolvedValues.cell_data_group_path = resolvedValues.selected_image_geometry_path.createChildPath(cellDataGroupPtr->getName());

  if(resolvedValues.remove_original_image_geom)
  {
    auto tempPathVector = resolvedValues.selected_image_geometry_path.getPathVector();
    tempPathVector.back() = k_TempGeometryName;
    resolvedValues.created_image_geometry_path = DataPath({tempPathVector});
  }

  return ResampleImageGeom(dataStructure, messageHandler, shouldCancel, &resolvedValues)();
}
