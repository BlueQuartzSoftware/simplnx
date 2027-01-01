#include "ReadH5OinaData.hpp"

#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/ProgressEstimator.hpp"

#include "H5Support/H5Lite.h"
#include "H5Support/H5Utilities.h"
#include "OrientationAnalysis/utilities/EbsdLibFileIdHandle.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
// The nine datasets H5OINAReader reads out of a scan's Data group, paired with the
// number of components each one carries per scan point.
const std::vector<std::pair<std::string, usize>> k_RequiredDataSets = {
    {ebsdlib::H5OINA::BandContrast, 1},         {ebsdlib::H5OINA::BandSlope, 1}, {ebsdlib::H5OINA::Bands, 1}, {ebsdlib::H5OINA::Error, 1}, {ebsdlib::H5OINA::Euler, 3},
    {ebsdlib::H5OINA::MeanAngularDeviation, 1}, {ebsdlib::H5OINA::Phase, 1},     {ebsdlib::H5OINA::X, 1},     {ebsdlib::H5OINA::Y, 1},
};

/**
 * @brief Confirms that every Data dataset of a scan holds exactly as many elements as
 * the Image Geometry expects.
 *
 * H5OINAReader sizes its buffers to whatever extent each dataset actually has, while
 * the geometry and the destination arrays are sized from the header's X Cells and
 * Y Cells. If a file's datasets are shorter than the header claims, copying
 * totalPoints elements out of those buffers reads past their end.
 *
 * No reader API exposes the sizes the reader actually allocated, so the extents are
 * re-probed from the file with H5Lite. That is the file's extents as of this call
 * rather than the buffer sizes themselves; the two agree unless the file changed
 * between H5OINAReader::readFile() and this call. A dataset LONGER than the header
 * describes is rejected as well as a shorter one: the reader would size its buffers
 * to the longer extent and the extra rows would be silently dropped, which is not a
 * result a caller can distinguish from a correct import.
 */
Result<> ValidateDataSetExtents(const std::filesystem::path& filePath, const std::string& scanName, usize totalPoints)
{
  const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
  hid_t fileId = H5Support::H5Utilities::openFile(filePath.string(), true);
  if(fileId < 0)
  {
    return MakeErrorResult(
        -34971, fmt::format("The file '{}' could not be reopened to verify the extents of scan '{}'. The file may have been moved or changed since preflight.", filePath.string(), scanName));
  }
  const hdf5::EbsdLibFileIdHandle fileIdHandle{fileId};

  const std::string dataGroupPath = fmt::format("/{}/{}/{}", scanName, ebsdlib::H5OINA::EBSD, ebsdlib::H5OINA::Data);
  for(const auto& [dataSetName, componentCount] : k_RequiredDataSets)
  {
    const std::string dataSetPath = fmt::format("{}/{}", dataGroupPath, dataSetName);
    std::vector<hsize_t> dims;
    H5T_class_t classType = H5T_NO_CLASS;
    usize typeSize = 0;
    if(H5Support::H5Lite::getDatasetInfo(fileId, dataSetPath, dims, classType, typeSize) < 0)
    {
      // A missing dataset is fatal inside H5OINAReader, which has already run by the
      // time this is called, so there is nothing to add here.
      continue;
    }
    usize elementCount = 1;
    for(const hsize_t dim : dims)
    {
      elementCount *= static_cast<usize>(dim);
    }
    const usize expectedCount = totalPoints * componentCount;
    if(elementCount != expectedCount)
    {
      return MakeErrorResult(-34971, fmt::format("The dataset '{}' of scan '{}' in '{}' holds {} element(s), but the {} scan point(s) described by the scan's header require {}. The file is "
                                                 "malformed or was changed after preflight.",
                                                 dataSetPath, scanName, filePath.string(), elementCount, totalPoints, expectedCount));
    }
  }
  return {};
}

template <typename T>
Result<> CopyRawData(const ReadH5DataInputValues* inputValues, usize count, DataStructure& dataStructure, ebsdlib::H5OINAReader& reader, const std::string& name, usize offset,
                     const std::atomic_bool& shouldCancel)
{
  using ArrayType = DataArray<T>;
  auto& dataRef = dataStructure.getDataRefAs<ArrayType>(inputValues->cell_attribute_matrix_path.createChildPath(name));
  const auto* rawDataPtr = static_cast<const T*>(reader.getPointerByName(name));
  constexpr usize k_ValuesPerBatch = 65536;
  for(usize localOffset = 0; localOffset < count; localOffset += k_ValuesPerBatch)
  {
    if(shouldCancel)
    {
      return {};
    }
    const usize batchCount = std::min(k_ValuesPerBatch, count - localOffset);
    Result<> result = dataRef.getDataStoreRef().copyFromBuffer(offset + localOffset, nonstd::span<const T>(rawDataPtr + localOffset, batchCount));
    if(result.invalid())
    {
      return result;
    }
  }
  return {};
}

/**
 * @brief Adds the EDAX phi2 correction to hexagonal points in one scan.
 * @tparam T Phase-array value type: int32 or uint8.
 * @param inputValues Provides cell and ensemble paths.
 * @param totalPoints Number of tuples in the scan.
 * @param tupleOffset First scan tuple in the stacked geometry.
 * @param dataStructure Contains the phase and Euler arrays.
 * @param shouldCancel Requests cancellation between batches.
 * @return Valid result after completion or cancellation; otherwise the first store I/O error.
 * @pre Phase indices are validated against the ensemble array.
 */
template <typename T>
Result<> ConvertHexEulerAngle(const ReadH5DataInputValues* inputValues, usize totalPoints, usize tupleOffset, DataStructure& dataStructure, const std::atomic_bool& shouldCancel)
{
  using ArrayType = DataArray<T>;

  const auto& crystalStructuresRef = dataStructure.getDataRefAs<UInt32ArrayType>(inputValues->cell_ensemble_attribute_matrix_path.createChildPath(ebsdlib::AngFile::CrystalStructures));
  const auto& crystalStructuresDSRef = crystalStructuresRef.getDataStoreRef();
  std::vector<uint32> crystalStructures(RequireTupleCount(crystalStructuresDSRef.getNumberOfTuples()));
  Result<> result = crystalStructuresDSRef.copyIntoBuffer(0, nonstd::span<uint32>(crystalStructures.data(), crystalStructures.size()));
  if(result.invalid())
  {
    return result;
  }

  const auto& cellPhasesRef = dataStructure.getDataRefAs<ArrayType>(inputValues->cell_attribute_matrix_path.createChildPath(ebsdlib::H5OINA::Phase));
  const auto& cellPhasesDSRef = cellPhasesRef.getDataStoreRef();

  auto& eulerRef = dataStructure.getDataRefAs<Float32ArrayType>(inputValues->cell_attribute_matrix_path.createChildPath(ebsdlib::H5OINA::Euler));
  auto& eulerDataStoreRef = eulerRef.getDataStoreRef();

  constexpr usize k_TuplesPerBatch = 65536;
  std::vector<T> phases(k_TuplesPerBatch);
  std::vector<float32> eulers(k_TuplesPerBatch * 3);
  for(usize localOffset = 0; localOffset < totalPoints; localOffset += k_TuplesPerBatch)
  {
    if(shouldCancel)
    {
      return {};
    }
    const usize count = std::min(k_TuplesPerBatch, totalPoints - localOffset);
    result = cellPhasesDSRef.copyIntoBuffer(tupleOffset + localOffset, nonstd::span<T>(phases.data(), count));
    if(result.invalid())
    {
      return result;
    }
    result = eulerDataStoreRef.copyIntoBuffer((tupleOffset + localOffset) * 3, nonstd::span<float32>(eulers.data(), count * 3));
    if(result.invalid())
    {
      return result;
    }
    for(usize index = 0; index < count; index++)
    {
      const usize phase = static_cast<usize>(phases[index]);
      if(ebsd_reader_utilities::IsHexagonalCrystalStructure(crystalStructures[phase]))
      {
        const auto phi2 = static_cast<float64>(eulers[index * 3 + 2]);
        // H5OINA stores radians. The float64 intermediate preserves correct rounding when the shifted value is stored as float32.
        eulers[index * 3 + 2] = static_cast<float32>(phi2 + ebsd_reader_utilities::k_HexagonalAlignmentRadiansD);
      }
    }
    result = eulerDataStoreRef.copyFromBuffer((tupleOffset + localOffset) * 3, nonstd::span<const float32>(eulers.data(), count * 3));
    if(result.invalid())
    {
      return result;
    }
  }
  return {};
}

} // namespace

// -----------------------------------------------------------------------------
ReadH5OinaData::ReadH5OinaData(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, ReadH5DataInputValues* inputValues)
: IEbsdOemReader<ebsdlib::H5OINAReader>(dataStructure, messageHandler, shouldCancel, inputValues)
{
}

ReadH5OinaData::~ReadH5OinaData() noexcept = default;

Result<> ReadH5OinaData::operator()()
{
  auto& imageGeom = getDataStructure().getDataRefAs<ImageGeom>(getInputValues()->image_geometry_path);
  imageGeom.setUnits(IGeometry::LengthUnit::Micrometer);

  // The scan loop is kept here rather than in IEbsdOemReader::execute() so that the
  // cancel checks, the progress messages and the stacking order below apply to this
  // filter only.
  //
  // The stacking order chooses which end of the selection list lands in tuple slab 0:
  // Low-to-High reads the scans in the order they are listed, High-to-Low reads them in
  // the reverse of that order, so the last selected scan occupies slab 0.
  std::vector<std::string> orderedScanNames(getInputValues()->selected_scan_names.scan_names.cbegin(), getInputValues()->selected_scan_names.scan_names.cend());
  if(getInputValues()->selected_scan_names.stacking_order == ref_frame_z_dir::k_HightoLow)
  {
    std::ranges::reverse(orderedScanNames);
  }

  const usize scanCount = orderedScanNames.size();
  ProgressEstimator progressEstimator;
  progressEstimator.restart();
  getMessageHandler().sendProgressCount("Reading Scans", 0, scanCount);
  for(usize scanIdx = 0; scanIdx < scanCount; scanIdx++)
  {
    if(getShouldCancel())
    {
      return {};
    }

    m_CurrentScanName = orderedScanNames[scanIdx];
    Result<> readResults = readData(m_CurrentScanName);
    if(readResults.invalid())
    {
      return readResults;
    }

    if(getShouldCancel())
    {
      return {};
    }

    Result<> copyDataResults = copyRawEbsdData(static_cast<int>(scanIdx));
    if(copyDataResults.invalid())
    {
      return copyDataResults;
    }
    if(getShouldCancel())
    {
      return {};
    }
    const std::string estimate = progressEstimator.estimate(scanIdx + 1, scanCount);
    const std::string detail = estimate.empty() ? m_CurrentScanName : fmt::format("{}, {}", m_CurrentScanName, estimate);
    getMessageHandler().sendProgressCount("Reading Scans", scanIdx + 1, scanCount, detail);
  }
  return {};
}

// -----------------------------------------------------------------------------
Result<> ReadH5OinaData::copyRawEbsdData(int scanIndex)
{
  const auto& imageGeom = getDataStructure().getDataRefAs<ImageGeom>(getInputValues()->image_geometry_path);
  const usize totalPoints = imageGeom.getNumXCells() * imageGeom.getNumYCells();
  // Scan `scanIndex` occupies the tuple slab [scanIndex * totalPoints, (scanIndex + 1) * totalPoints).
  const usize tupleOffset = static_cast<usize>(scanIndex) * totalPoints;

  const std::string& scanName = m_CurrentScanName;

  if(Result<> extentResults = ValidateDataSetExtents(getInputValues()->selected_scan_names.input_file_path, scanName, totalPoints); extentResults.invalid())
  {
    return extentResults;
  }

  const auto copy = [this](auto typeTag, usize count, const std::string& name, usize offset) {
    return CopyRawData<decltype(typeTag)>(getInputValues(), count, getDataStructure(), *getReader(), name, offset, getShouldCancel());
  };
  Result<> result = copy(uint8{}, totalPoints, ebsdlib::H5OINA::BandContrast, tupleOffset);
  if(result.invalid())
  {
    return result;
  }
  result = copy(uint8{}, totalPoints, ebsdlib::H5OINA::BandSlope, tupleOffset);
  if(result.invalid())
  {
    return result;
  }
  result = copy(uint8{}, totalPoints, ebsdlib::H5OINA::Bands, tupleOffset);
  if(result.invalid())
  {
    return result;
  }
  result = copy(uint8{}, totalPoints, ebsdlib::H5OINA::Error, tupleOffset);
  if(result.invalid())
  {
    return result;
  }
  // Euler carries three components per scan point, so both the element count and the
  // destination offset are three times the tuple counts.
  result = copy(float32{}, totalPoints * 3, ebsdlib::H5OINA::Euler, tupleOffset * 3);
  if(result.invalid())
  {
    return result;
  }
  result = copy(float32{}, totalPoints, ebsdlib::H5OINA::MeanAngularDeviation, tupleOffset);
  if(result.invalid())
  {
    return result;
  }

  // The phase value of every point indexes the ensemble arrays, both in the alignment
  // loop below and in every downstream filter, so it is range checked before it is
  // stored. The valid range is [0, phase count]: 0 is the reserved Invalid Phase slot.
  {
    const auto& crystalStructures = getDataStructure().getDataRefAs<UInt32ArrayType>(getInputValues()->cell_ensemble_attribute_matrix_path.createChildPath(ebsdlib::AngFile::CrystalStructures));
    auto ensembleTupleCountResult = ResolveTupleCount(crystalStructures.getNumberOfTuples(), crystalStructures.getName());
    if(ensembleTupleCountResult.invalid())
    {
      return ConvertResult(std::move(ensembleTupleCountResult));
    }
    const usize ensembleTupleCount = ensembleTupleCountResult.value();
    const nonstd::span<uint8> rawPhaseSpan(static_cast<uint8*>(getReader()->getPointerByName(ebsdlib::H5OINA::Phase)), totalPoints);
    for(usize tupleIdx = 0; tupleIdx < totalPoints; tupleIdx++)
    {
      if(static_cast<usize>(rawPhaseSpan[tupleIdx]) >= ensembleTupleCount)
      {
        return MakeErrorResult(-34972, fmt::format("Scan point {} of scan '{}' in '{}' carries phase value {}, which is outside the valid range [0, {}] established by the file's phase definitions.",
                                                   tupleIdx, scanName, getInputValues()->selected_scan_names.input_file_path.string(), rawPhaseSpan[tupleIdx], ensembleTupleCount - 1));
      }
    }
  }

  if(getInputValues()->convert_phase_to_int32)
  {
    const nonstd::span<uint8> rawDataSpan(static_cast<uint8*>(getReader()->getPointerByName(ebsdlib::H5OINA::Phase)), totalPoints);
    auto& dataRef = getDataStructure().getDataRefAs<Int32ArrayType>(getInputValues()->cell_attribute_matrix_path.createChildPath(ebsdlib::H5OINA::Phase));
    constexpr usize k_TuplesPerBatch = 65536;
    std::vector<int32> phaseBuffer(k_TuplesPerBatch);
    for(usize localOffset = 0; localOffset < totalPoints; localOffset += k_TuplesPerBatch)
    {
      if(getShouldCancel())
      {
        return {};
      }
      const usize count = std::min(k_TuplesPerBatch, totalPoints - localOffset);
      for(usize index = 0; index < count; index++)
      {
        phaseBuffer[index] = static_cast<int32>(rawDataSpan[localOffset + index]);
      }
      result = dataRef.getDataStoreRef().copyFromBuffer(tupleOffset + localOffset, nonstd::span<const int32>(phaseBuffer.data(), count));
      if(result.invalid())
      {
        return result;
      }
    }
  }
  else
  {
    result = copy(uint8{}, totalPoints, ebsdlib::H5OINA::Phase, tupleOffset);
    if(result.invalid())
    {
      return result;
    }
  }
  result = copy(float32{}, totalPoints, ebsdlib::H5OINA::X, tupleOffset);
  if(result.invalid())
  {
    return result;
  }
  result = copy(float32{}, totalPoints, ebsdlib::H5OINA::Y, tupleOffset);
  if(result.invalid())
  {
    return result;
  }

  if(getShouldCancel())
  {
    return {};
  }

  if(getInputValues()->edax_hexagonal_alignment)
  {
    if(getInputValues()->convert_phase_to_int32)
    {
      result = ConvertHexEulerAngle<int32>(getInputValues(), totalPoints, tupleOffset, getDataStructure(), getShouldCancel());
    }
    else
    {
      result = ConvertHexEulerAngle<uint8>(getInputValues(), totalPoints, tupleOffset, getDataStructure(), getShouldCancel());
    }
    if(result.invalid())
    {
      return result;
    }
  }

  return {};
}
