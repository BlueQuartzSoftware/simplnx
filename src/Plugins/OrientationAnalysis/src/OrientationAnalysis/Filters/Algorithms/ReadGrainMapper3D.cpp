#include "ReadGrainMapper3D.hpp"

#include "OrientationAnalysis/utilities/EbsdLibFileIdHandle.hpp"
#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"
#include "OrientationAnalysis/utilities/GrainMapper3DUtilities.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5DataStore.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"
#include "simplnx/Utilities/PathUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>
#include <EbsdLib/LaueOps/LaueOps.h>
#include <H5Support/H5Utilities.h>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <mutex>
#include <vector>

using namespace nx::core;
using namespace grain_mapper_3d_utilities;
namespace gm_3d_dataset_constants = grain_mapper_3d_utilities::constants;

namespace
{
constexpr int32 k_AbsorptionGroupOpenFailed = -89350;
constexpr int32 k_InputFileOpenFailed = -89351;
constexpr uint32 k_UnknownCrystalStructure = 999; // Sentinel for an invalid ensemble entry.
constexpr usize k_MaximumTransferValues = 65536;

/**
 * @brief Reads an HDF5 dataset in bounded C-order hyperslabs.
 * @tparam T Dataset value type.
 * @tparam Callback Batch consumer type.
 * @param datasetReader Source dataset.
 * @param datasetName Dataset name for diagnostics.
 * @param shouldCancel Signals cancellation between transfers.
 * @param messageHandler Receives dataset and completed-transfer messages.
 * @param maximumValues Maximum values in one transfer. The limit is 65,536.
 * @param callback Consumes each batch and its flat dataset offset.
 * @param transformReadError Preserves diagnostics for an unconverted dataset, if supplied.
 * @return Read or callback errors. Cancellation returns success after the last completed batch.
 *
 * The callback consumes each flat batch immediately. Phase, Rodrigues, IPF,
 * quaternion, and absorption conversions can write bounded output pages without
 * materializing a complete volume dataset.
 */
template <typename T, typename Callback>
Result<> ReadDatasetInBatches(const nx::core::hdf5::H5DatasetIO& datasetReader, const std::string& datasetName, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler,
                              usize maximumValues, const Callback& callback, const std::function<Result<>(Result<>)>& transformReadError = {})
{
  const auto dimensions = datasetReader.getDimensions();
  if(dimensions.empty())
  {
    return MakeErrorResult(-89360, fmt::format("ReadGrainMapper3D: Unable to determine the dimensions of '/LabDCT/Data/{}'.", datasetName));
  }
  if(maximumValues == 0 || maximumValues > k_MaximumTransferValues)
  {
    return MakeErrorResult(-89361, fmt::format("ReadGrainMapper3D: Invalid bounded transfer size for '/LabDCT/Data/{}'.", datasetName));
  }

  // Select a batch dimension whose trailing dimensions fit in the buffer. This
  // avoids a full XY plane allocation for vector-valued volumes.
  const usize rank = dimensions.size();
  usize totalValues = 1;
  for(const usize dimensionSize : dimensions)
  {
    if(dimensionSize == 0 || totalValues > std::numeric_limits<usize>::max() / dimensionSize)
    {
      return MakeErrorResult(-89362, fmt::format("ReadGrainMapper3D: Invalid or overflowing dimensions for '/LabDCT/Data/{}'.", datasetName));
    }
    totalValues *= dimensionSize;
  }

  // Exclude the batch dimension from the trailing product. Including it would
  // count that extent twice when the full dataset fits in one transfer.
  usize trailingValues = 1;
  usize batchDimension = 0;
  for(usize dimension = rank - 1; dimension > 0; dimension--)
  {
    if(trailingValues > maximumValues / dimensions[dimension])
    {
      batchDimension = dimension;
      break;
    }
    trailingValues *= dimensions[dimension];
    batchDimension = dimension - 1;
  }

  usize outerCount = 1;
  for(usize dimension = 0; dimension < batchDimension; dimension++)
  {
    if(outerCount > std::numeric_limits<usize>::max() / dimensions[dimension])
    {
      return MakeErrorResult(-89362, fmt::format("ReadGrainMapper3D: Dimensions overflow the transfer iterator for '/LabDCT/Data/{}'.", datasetName));
    }
    outerCount *= dimensions[dimension];
  }

  const usize batchRows = std::max(static_cast<usize>(1), maximumValues / trailingValues);
  std::vector<T> buffer(maximumValues);
  std::vector<uint64> start(rank);
  std::vector<uint64> count(rank, 1);
  usize flatOffset = 0;
  const std::string progressLabel = fmt::format("Importing Dataset {}", datasetName);
  messageHandler.sendInfoMessage(progressLabel);
  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(totalValues, progressLabel);
  for(usize outer = 0; outer < outerCount; outer++)
  {
    if(shouldCancel)
    {
      return {};
    }

    usize coordinate = outer;
    for(usize dimension = batchDimension; dimension-- > 0;)
    {
      start[dimension] = coordinate % dimensions[dimension];
      coordinate /= dimensions[dimension];
    }
    for(usize dimension = batchDimension + 1; dimension < rank; dimension++)
    {
      start[dimension] = 0;
      count[dimension] = dimensions[dimension];
    }

    for(usize batchStart = 0; batchStart < dimensions[batchDimension]; batchStart += batchRows)
    {
      if(shouldCancel)
      {
        return {};
      }
      const usize rowCount = std::min(batchRows, dimensions[batchDimension] - batchStart);
      const usize valueCount = rowCount * trailingValues;
      start[batchDimension] = batchStart;
      count[batchDimension] = rowCount;
      auto readResult = datasetReader.readIntoSpan<T>(nonstd::span<T>(buffer.data(), valueCount), start, count);
      if(readResult.invalid())
      {
        if(transformReadError)
        {
          return transformReadError(std::move(readResult));
        }
        return MakeErrorResult(-89363, fmt::format("ReadGrainMapper3D: Error reading '/LabDCT/Data/{}': {}", datasetName, readResult.errors()[0].message));
      }
      auto callbackResult = callback(nonstd::span<const T>(buffer.data(), valueCount), flatOffset);
      if(callbackResult.invalid())
      {
        return callbackResult;
      }
      flatOffset += valueCount;
      progressThrottle.updatePercent(flatOffset);
    }
  }

  if(flatOffset != totalValues || flatOffset != datasetReader.getNumElements())
  {
    return MakeErrorResult(-89364, fmt::format("ReadGrainMapper3D: Bounded transfer size does not match '/LabDCT/Data/{}'.", datasetName));
  }
  return {};
}

/**
 * @brief Announces a dataset, then imports it with one bulk read.
 * @tparam T Specifies the dataset value type.
 * @param dataStructure Owns the destination array.
 * @param dataArrayPath Identifies the destination array.
 * @param datasetReader Supplies the open dataset.
 * @param shouldCancel Signals cancellation during the read.
 * @param messageHandler Receives the dataset announcement.
 * @return The underlying read result.
 *
 * The dataset is the reported work unit. FillDataArray issues one transfer, which keeps the
 * optimized in-memory path and its parallel decompression; splitting it into bounded batches to
 * report a percentage would add a second full copy of the volume and remove that codec.
 */
template <typename T>
Result<> FillDataArrayAnnounced(DataStructure& dataStructure, const DataPath& dataArrayPath, const nx::core::hdf5::H5DatasetIO& datasetReader, const std::atomic_bool& shouldCancel,
                                const IFilter::MessageHandler& messageHandler)
{
  messageHandler.sendInfoMessage(fmt::format("Importing Dataset {}", dataArrayPath.getTargetName()));
  return nx::core::hdf5::support::FillDataArray<T>(dataStructure, dataArrayPath, datasetReader, std::nullopt, std::nullopt, &shouldCancel);
}

} // namespace

ReadGrainMapper3D::ReadGrainMapper3D(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ReadGrainMapper3DInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& ReadGrainMapper3D::getCancel()
{
  return m_ShouldCancel;
}

Result<> ReadGrainMapper3D::copyPhaseInformation(const GrainMapperReader& reader) const
{
  if(!m_InputValues->read_dct_data)
  {
    return {};
  }
  const auto phases = reader.getPhaseVector();
  auto validationResult = ValidateSpaceGroups(phases, m_InputValues->input_file.string());
  if(validationResult.invalid())
  {
    return validationResult;
  }
  DataPath cellEnsembleAMPath = m_InputValues->dct_image_geometry_path.createChildPath(m_InputValues->dct_cell_ensemble_attribute_matrix_name);

  // Use the standard EBSD ensemble names that downstream orientation filters expect.
  auto& crystalStructures = m_DataStructure.getDataRefAs<UInt32ArrayType>(cellEnsembleAMPath.createChildPath(gm_3d_constants::k_CrystalStructures));
  auto& materialNames = m_DataStructure.getDataRefAs<StringArray>(cellEnsembleAMPath.createChildPath(gm_3d_constants::k_MaterialName));
  auto& latticeConstantsArray = m_DataStructure.getDataRefAs<Float32ArrayType>(cellEnsembleAMPath.createChildPath(gm_3d_constants::k_LatticeConstants));
  Float32ArrayType::StoreType* latticeConstantsPtr = latticeConstantsArray.getDataStore();
  auto& universalHermannMauguin = m_DataStructure.getDataRefAs<StringArray>(cellEnsembleAMPath.createChildPath(gm_3d_constants::k_UniversalHermannMauguin));

  crystalStructures[0] = k_UnknownCrystalStructure;
  materialNames[0] = "Invalid Phase";
  latticeConstantsPtr->setComponent(0, 0, 0.0f);
  latticeConstantsPtr->setComponent(0, 1, 0.0f);
  latticeConstantsPtr->setComponent(0, 2, 0.0f);
  latticeConstantsPtr->setComponent(0, 3, 0.0f);
  latticeConstantsPtr->setComponent(0, 4, 0.0f);
  latticeConstantsPtr->setComponent(0, 5, 0.0f);
  universalHermannMauguin[0] = "Invalid Phase";
  int32 index = 1;
  for(const auto& phase : phases)
  {
    const int32 phaseId = index++;
    crystalStructures[phaseId] = ebsdlib::LaueOps::GetLaueOpsIndexFromSpaceGroupNumber(static_cast<usize>(phase.space_group));
    materialNames[phaseId] = phase.name;
    std::vector<double> lc = phase.unit_cell;

    latticeConstantsPtr->setComponent(phaseId, 0, static_cast<float32>(lc[0]));
    latticeConstantsPtr->setComponent(phaseId, 1, static_cast<float32>(lc[1]));
    latticeConstantsPtr->setComponent(phaseId, 2, static_cast<float32>(lc[2]));
    latticeConstantsPtr->setComponent(phaseId, 3, static_cast<float32>(lc[3]));
    latticeConstantsPtr->setComponent(phaseId, 4, static_cast<float32>(lc[4]));
    latticeConstantsPtr->setComponent(phaseId, 5, static_cast<float32>(lc[5]));

    universalHermannMauguin[phaseId] = phase.universal_hermann_mauguin;
  }

  return {};
}

Result<> ReadGrainMapper3D::copyDctData(GrainMapperReader& reader, hid_t fileId) const
{
  if(!m_InputValues->read_dct_data)
  {
    return {};
  }

  // Only the data group has to stay open across the self-locking dataset reads.
  hdf5::GroupIdHandle dataGroup;
  const auto closeDataGroup = hdf5::MakeH5CloseGuard(dataGroup);
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::H5ErrorPrintingGuard printingGuard;
    const hdf5::GroupIdHandle labDctGroup{H5Gopen(fileId, gm_3d_dataset_constants::k_LabDCTGroupName.c_str(), H5P_DEFAULT)};
    if(!labDctGroup.isValid())
    {
      return MakeErrorResult(-89300, fmt::format("ReadGrainMapper3D: Error opening '{}' group.", gm_3d_dataset_constants::k_LabDCTGroupName));
    }
    dataGroup = hdf5::GroupIdHandle{H5Gopen(labDctGroup.get(), gm_3d_dataset_constants::k_DataGroupName.c_str(), H5P_DEFAULT)};
    if(!dataGroup.isValid())
    {
      return MakeErrorResult(-89301, fmt::format("ReadGrainMapper3D: Error opening '/LabDCT/{}' group.", gm_3d_dataset_constants::k_DataGroupName));
    }
  }
  const hid_t dataGid = dataGroup.get();

  auto dctDataSets = reader.getDctDatasetNames();

  std::set<std::string> floatDataSets;
  std::set<std::string> in32DataSets;
  std::set<std::string> uint8DataSets;

  auto nameToDataTypeMap = reader.getNameToDataTypeMap();
  for(const auto& entry : nameToDataTypeMap)
  {
    if(entry.second == DataType::float32)
    {
      floatDataSets.insert(entry.first);
    }
    else if(entry.second == DataType::uint8)
    {
      uint8DataSets.insert(entry.first);
    }
    else if(entry.second == DataType::int32)
    {
      in32DataSets.insert(entry.first);
    }
  }

  Result<> result;

  // Convert phase IDs from the file's uint8 representation to the requested int32 array.
  if(m_InputValues->convert_phase_data && (std::count(dctDataSets.begin(), dctDataSets.end(), gm_3d_dataset_constants::k_PhaseIdName) > 0))
  {
    uint8DataSets.erase(gm_3d_dataset_constants::k_PhaseIdName);
    DataPath dataArrayPath = m_InputValues->dct_image_geometry_path.createChildPath(m_InputValues->dct_cell_attribute_matrix_name).createChildPath(gm_3d_dataset_constants::k_PhaseIdName);
    auto& phaseI32 = m_DataStructure.getDataRefAs<Int32ArrayType>(dataArrayPath).getDataStoreRef();
    nx::core::hdf5::H5DatasetIO datasetReader(dataGid, gm_3d_dataset_constants::k_PhaseIdName);
    auto conversionResult = ReadDatasetInBatches<uint8>(datasetReader, gm_3d_dataset_constants::k_PhaseIdName, m_ShouldCancel, m_MessageHandler, k_MaximumTransferValues,
                                                        [&phaseI32, &dataArrayPath](nonstd::span<const uint8> source, usize offset) -> Result<> {
                                                          if(offset > phaseI32.getSize() || source.size() > phaseI32.getSize() - offset)
                                                          {
                                                            return MakeErrorResult(-89365, fmt::format("ReadGrainMapper3D: Destination range exceeds '{}'.", dataArrayPath.toString()));
                                                          }
                                                          std::vector<int32> converted(source.size());
                                                          std::ranges::transform(source, converted.begin(), [](uint8 value) { return static_cast<int32>(value); });
                                                          return phaseI32.copyFromBuffer(offset, nonstd::span<const int32>(converted.data(), converted.size()));
                                                        });
    if(conversionResult.invalid())
    {
      return conversionResult;
    }
  }

  // Convert each Rodrigues triple to a unit axis and magnitude.
  if(m_InputValues->convert_orientation_data && (std::count(dctDataSets.begin(), dctDataSets.end(), gm_3d_dataset_constants::k_RodriguesName) > 0))
  {
    floatDataSets.erase(gm_3d_dataset_constants::k_RodriguesName);
    DataPath dataArrayPath = m_InputValues->dct_image_geometry_path.createChildPath(m_InputValues->dct_cell_attribute_matrix_name).createChildPath(gm_3d_dataset_constants::k_RodriguesName);
    auto& rodData = m_DataStructure.getDataRefAs<Float32ArrayType>(dataArrayPath).getDataStoreRef();
    nx::core::hdf5::H5DatasetIO datasetReader(dataGid, gm_3d_dataset_constants::k_RodriguesName);
    constexpr usize k_RodriguesSourceBatchValues = (k_MaximumTransferValues / 4) * 3;
    auto conversionResult = ReadDatasetInBatches<float32>(
        datasetReader, gm_3d_dataset_constants::k_RodriguesName, m_ShouldCancel, m_MessageHandler, k_RodriguesSourceBatchValues,
        [&rodData, &dataArrayPath](nonstd::span<const float32> source, usize sourceOffset) -> Result<> {
          if(source.size() % 3 != 0)
          {
            return MakeErrorResult(-89366, fmt::format("ReadGrainMapper3D: '/LabDCT/Data/{}' does not contain 3-component Rodrigues values.", dataArrayPath.getTargetName()));
          }
          const usize destinationOffset = (sourceOffset / 3) * 4;
          const usize tupleCount = source.size() / 3;
          if(destinationOffset > rodData.getSize() || tupleCount > (rodData.getSize() - destinationOffset) / 4)
          {
            return MakeErrorResult(-89365, fmt::format("ReadGrainMapper3D: Destination range exceeds '{}'.", dataArrayPath.toString()));
          }
          std::vector<float32> converted(tupleCount * 4);
          for(usize tuple = 0; tuple < tupleCount; tuple++)
          {
            const float32 r0 = source[tuple * 3] * -1.0f;
            const float32 r1 = source[tuple * 3 + 1] * -1.0f;
            const float32 r2 = source[tuple * 3 + 2] * -1.0f;
            // The file format must supply a nonzero Rodrigues vector. A zero
            // vector produces a nonfinite axis in the current implementation.
            const float length = sqrtf(r0 * r0 + r1 * r1 + r2 * r2);
            converted[tuple * 4] = r0 / length;
            converted[tuple * 4 + 1] = r1 / length;
            converted[tuple * 4 + 2] = r2 / length;
            converted[tuple * 4 + 3] = length;
          }
          return rodData.copyFromBuffer(destinationOffset, nonstd::span<const float32>(converted.data(), converted.size()));
        });
    if(conversionResult.invalid())
    {
      return conversionResult;
    }
  }

  if(m_InputValues->convert_ipf_colors)
  {
    for(const auto& dataSetName : dctDataSets)
    {
      const auto dataTypeIter = nameToDataTypeMap.find(dataSetName);
      if(!IsIpfColorDataset(dataSetName) || dataTypeIter == nameToDataTypeMap.end() || dataTypeIter->second != DataType::float32)
      {
        continue;
      }
      floatDataSets.erase(dataSetName);
      DataPath dataArrayPath = m_InputValues->dct_image_geometry_path.createChildPath(m_InputValues->dct_cell_attribute_matrix_name).createChildPath(dataSetName);
      auto& ipfUint8 = m_DataStructure.getDataRefAs<UInt8ArrayType>(dataArrayPath).getDataStoreRef();
      nx::core::hdf5::H5DatasetIO datasetReader(dataGid, dataSetName);
      constexpr usize k_IpfSourceBatchValues = (k_MaximumTransferValues / 3) * 3;
      auto conversionResult = ReadDatasetInBatches<float32>(
          datasetReader, dataSetName, m_ShouldCancel, m_MessageHandler, k_IpfSourceBatchValues, [&ipfUint8, &dataArrayPath](nonstd::span<const float32> source, usize offset) -> Result<> {
            if(source.size() % 3 != 0)
            {
              return MakeErrorResult(-89367, fmt::format("ReadGrainMapper3D: '/LabDCT/Data/{}' does not contain 3-component IPF colors.", dataArrayPath.getTargetName()));
            }
            if(offset > ipfUint8.getSize() || source.size() > ipfUint8.getSize() - offset)
            {
              return MakeErrorResult(-89365, fmt::format("ReadGrainMapper3D: Destination range exceeds '{}'.", dataArrayPath.toString()));
            }
            // The file format must keep IPF components in [0, 1]. The current
            // conversion does not clamp values before the uint8 cast.
            std::vector<uint8> converted(source.size());
            std::ranges::transform(source, converted.begin(), [](float32 value) { return static_cast<uint8>(value * 255.0f); });
            return ipfUint8.copyFromBuffer(offset, nonstd::span<const uint8>(converted.data(), converted.size()));
          });
      if(conversionResult.invalid())
      {
        return conversionResult;
      }
    }
  }

  if(m_InputValues->convert_orientation_data && (std::count(dctDataSets.begin(), dctDataSets.end(), gm_3d_dataset_constants::k_QuaternionName) > 0))
  {
    floatDataSets.erase(gm_3d_dataset_constants::k_QuaternionName);
    DataPath dataArrayPath = m_InputValues->dct_image_geometry_path.createChildPath(m_InputValues->dct_cell_attribute_matrix_name).createChildPath(gm_3d_dataset_constants::k_QuaternionName);
    auto& quatData = m_DataStructure.getDataRefAs<Float32ArrayType>(dataArrayPath).getDataStoreRef();
    nx::core::hdf5::H5DatasetIO datasetReader(dataGid, gm_3d_dataset_constants::k_QuaternionName);
    auto conversionResult = ReadDatasetInBatches<float32>(datasetReader, gm_3d_dataset_constants::k_QuaternionName, m_ShouldCancel, m_MessageHandler, k_MaximumTransferValues,
                                                          [&quatData, &dataArrayPath](nonstd::span<const float32> source, usize offset) -> Result<> {
                                                            if(source.size() % 4 != 0 || offset > quatData.getSize() || source.size() > quatData.getSize() - offset)
                                                            {
                                                              return MakeErrorResult(-89365, fmt::format("ReadGrainMapper3D: Destination range exceeds '{}'.", dataArrayPath.toString()));
                                                            }
                                                            std::vector<float32> converted(source.size());
                                                            for(usize tuple = 0; tuple < source.size() / 4; tuple++)
                                                            {
                                                              const float32 w = source[tuple * 4];
                                                              converted[tuple * 4] = source[tuple * 4 + 1] * -1.0f;
                                                              converted[tuple * 4 + 1] = source[tuple * 4 + 2] * -1.0f;
                                                              converted[tuple * 4 + 2] = source[tuple * 4 + 3] * -1.0f;
                                                              converted[tuple * 4 + 3] = w;
                                                            }
                                                            return quatData.copyFromBuffer(offset, nonstd::span<const float32>(converted.data(), converted.size()));
                                                          });
    if(conversionResult.invalid())
    {
      return conversionResult;
    }
  }

  // Stream datasets that do not require representation conversion.
  for(const auto& dataSetName : dctDataSets)
  {
    DataPath dataArrayPath = m_InputValues->dct_image_geometry_path.createChildPath(m_InputValues->dct_cell_attribute_matrix_name).createChildPath(dataSetName);

    nx::core::hdf5::H5DatasetIO datasetReader(dataGid, dataSetName);

    if(floatDataSets.contains(dataSetName))
    {
      result = FillDataArrayAnnounced<float32>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
    }
    else if(in32DataSets.contains(dataSetName))
    {
      result = FillDataArrayAnnounced<int32>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
    }
    else if(uint8DataSets.contains(dataSetName))
    {
      result = FillDataArrayAnnounced<uint8>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
    }
    else
    {
      // The conversion blocks above erased their datasets from the type sets. Those datasets are uint8 or float32
      // and fall to default, so they are not read again.
      switch(nameToDataTypeMap.at(dataSetName))
      {
      case DataType::int8:
        result = FillDataArrayAnnounced<int8>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
        break;
      case DataType::int16:
        result = FillDataArrayAnnounced<int16>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
        break;
      case DataType::uint16:
        result = FillDataArrayAnnounced<uint16>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
        break;
      case DataType::uint32:
        result = FillDataArrayAnnounced<uint32>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
        break;
      case DataType::int64:
        result = FillDataArrayAnnounced<int64>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
        break;
      case DataType::uint64:
        result = FillDataArrayAnnounced<uint64>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
        break;
      case DataType::float64:
        result = FillDataArrayAnnounced<float64>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
        break;
      default:
        break;
      }
    }
    if(result.invalid())
    {
      return result;
    }
  }

  return {};
}

Result<> ReadGrainMapper3D::copyAbsorptionData(GrainMapperReader& /*reader*/, hid_t fileId) const
{
  if(!m_InputValues->read_absorption_data)
  {
    return {};
  }
  hdf5::GroupIdHandle group;
  const auto closeGroup = hdf5::MakeH5CloseGuard(group);
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::H5ErrorPrintingGuard printingGuard;
    group = hdf5::GroupIdHandle{H5Gopen(fileId, gm_3d_dataset_constants::k_AbsorptionCTName.c_str(), H5P_DEFAULT)};
    if(!group.isValid())
    {
      return MakeErrorResult(k_AbsorptionGroupOpenFailed, fmt::format("ReadGrainMapper3D: Error opening '{}' group.", gm_3d_dataset_constants::k_AbsorptionCTName));
    }
  }

  DataPath dataArrayPath =
      m_InputValues->absorption_image_geometry_path.createChildPath(m_InputValues->absorption_cell_attribute_matrix_name).createChildPath(grain_mapper_3d_utilities::constants::k_DataGroupName);

  nx::core::hdf5::H5DatasetIO datasetReader(group.get(), gm_3d_dataset_constants::k_DataGroupName);

  return FillDataArrayAnnounced<uint16>(m_DataStructure, dataArrayPath, datasetReader, m_ShouldCancel, m_MessageHandler);
}

Result<> ReadGrainMapper3D::operator()()
{
  GrainMapperReader reader(nx::core::file_utilities::PathToUtf8(m_InputValues->input_file), m_InputValues->read_dct_data, m_InputValues->read_absorption_data);

  auto file = ebsd_reader_utilities::ReadWithH5Lock([&] { return hdf5::EbsdLibFileIdHandle{H5Support::H5Utilities::openFile(nx::core::file_utilities::PathToUtf8(m_InputValues->input_file), true)}; });
  const auto closeFile = hdf5::MakeH5CloseGuard(file);
  if(!file.isValid())
  {
    return MakeErrorResult(k_InputFileOpenFailed, fmt::format("Grain Mapper 3D File '{}' could not be opened.", m_InputValues->input_file.string()));
  }
  const hid_t fileId = file.get();

  Result<> result = reader.readLabDCTHeader(fileId);
  if(result.invalid())
  {
    return result;
  }
  result = reader.readAbsorptionHeader(fileId);
  if(result.invalid())
  {
    return result;
  }

  result = copyPhaseInformation(reader);
  if(result.invalid())
  {
    return result;
  }

  result = copyDctData(reader, fileId);
  if(result.invalid())
  {
    return result;
  }

  result = copyAbsorptionData(reader, fileId);
  if(result.invalid())
  {
    return result;
  }

  return {};
}
