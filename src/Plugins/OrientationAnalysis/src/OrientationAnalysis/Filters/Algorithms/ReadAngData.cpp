#include "ReadAngData.hpp"

#include "EbsdStepMetadata.hpp"

#include "simplnx/Common/RgbColor.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <EbsdLib/Core/Orientation.hpp>

#include <algorithm>
#include <fmt/format.h>
#include <nonstd/span.hpp>

using namespace nx::core;

ReadAngData::ReadAngData(DataStructure& dataStructure, const IFilter::MessageHandler& msgHandler, const std::atomic_bool& shouldCancel, ReadAngDataInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_MessageHandler(msgHandler)
, m_ShouldCancel(shouldCancel)
, m_InputValues(inputValues)
{
}

Result<> ReadAngData::operator()()
{
  m_MessageHandler.sendInfoMessage(fmt::format("Reading .ang file '{}'", m_InputValues->input_file.string()));
  ebsdlib::AngReader reader;
  if(m_InputValues->spacing_override.has_value())
  {
    const auto& spacing = *m_InputValues->spacing_override;
    static_cast<void>(ebsd_step_metadata::Observe<ebsdlib::AngHeaderEntry<float32>>(reader, ebsdlib::Ang::XStep, spacing[0]));
    static_cast<void>(ebsd_step_metadata::Observe<ebsdlib::AngHeaderEntry<float32>>(reader, ebsdlib::Ang::YStep, spacing[1]));
  }
  reader.setFileName(m_InputValues->input_file.string());
  const int32_t err = reader.readFile();
  if(err < 0)
  {
    return MakeErrorResult(reader.getErrorCode(), reader.getErrorMessage());
  }
  Result<> result = loadMaterialInfo(&reader);
  if(result.invalid())
  {
    return result;
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  m_MessageHandler.sendInfoMessage("Copying cell data into the Image Geometry");
  return copyRawEbsdData(&reader);
}

Result<> ReadAngData::loadMaterialInfo(ebsdlib::AngReader* reader) const
{
  const std::vector<ebsdlib::AngPhase::Pointer> phases = reader->getPhaseVector();
  if(phases.empty())
  {
    return MakeErrorResult(reader->getErrorCode(), reader->getErrorMessage());
  }

  const DataPath cellEnsembleAttributeMatrixPath = m_InputValues->data_container_name.createChildPath(m_InputValues->cell_ensemble_attribute_matrix_name);

  auto& crystalStructures = m_DataStructure.getDataRefAs<UInt32ArrayType>(cellEnsembleAttributeMatrixPath.createChildPath(ebsdlib::AngFile::CrystalStructures));

  auto& materialNames = m_DataStructure.getDataRefAs<StringArray>(cellEnsembleAttributeMatrixPath.createChildPath(ebsdlib::AngFile::MaterialName));

  auto& latticeConstants = m_DataStructure.getDataRefAs<Float32ArrayType>(cellEnsembleAttributeMatrixPath.createChildPath(ebsdlib::AngFile::LatticeConstants));

  const std::string kInvalidPhase = "Invalid Phase";
  auto numTuplesResult = ResolveTupleCount(crystalStructures.getNumberOfTuples(), crystalStructures.getName());
  if(numTuplesResult.invalid())
  {
    return ConvertResult(std::move(numTuplesResult));
  }
  const usize numTuples = numTuplesResult.value();

  // Defaults preserve invalid and omitted phase slots.
  for(usize tupleIndex = 0; tupleIndex < numTuples; tupleIndex++)
  {
    crystalStructures[tupleIndex] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
    materialNames[tupleIndex] = kInvalidPhase;
    for(usize i = 0; i < 6; i++)
    {
      latticeConstants.getDataStoreRef().setComponent(tupleIndex, i, 0.0F);
    }
  }

  for(const ebsdlib::AngPhase::Pointer& phase : phases)
  {
    const int32_t phaseID = phase->getPhaseIndex();
    // .ang phase numbering starts at one. Phase zero remains invalid.
    if(phaseID < 1)
    {
      return MakeErrorResult(-19502, fmt::format("The .ang file declares phase index {}, but .ang phase numbering starts at 1 (Phase 0 and negative phases are not supported).", phaseID));
    }
    // An out-of-range phase indicates a file change after preflight.
    if(static_cast<usize>(phaseID) >= numTuples)
    {
      return MakeErrorResult(
          -19504, fmt::format("Phase index {} from the .ang file is at or above the Ensemble Attribute Matrix count {}. The input file may have changed since preflight.", phaseID, numTuples));
    }
    crystalStructures[phaseID] = phase->determineOrientationOpsIndex();
    // EbsdLib's AngPhase::parseMaterialName() rejoins the name tokens with a trailing
    // space (e.g. "Nickel "), so the name must be trimmed before storing it.
    materialNames[phaseID] = nx::core::string_utilities::Trimmed(phase->getMaterialName());

    std::vector<float> lattConst = phase->getLatticeConstants();

    for(usize i = 0; i < 6; i++)
    {
      latticeConstants.getDataStoreRef().setComponent(phaseID, i, lattConst[i]);
    }
  }
  return {};
}

Result<> ReadAngData::copyRawEbsdData(ebsdlib::AngReader* reader) const
{
  const DataPath cellAttributeMatrixPath = m_InputValues->data_container_name.createChildPath(m_InputValues->cell_attribute_matrix_name);

  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->data_container_name);
  const usize totalCells = imageGeom.getNumberOfCells();

  // The geometry and reader can disagree after a file change. Guard reader
  // buffers before copy operations.
  if(reader->getNumberOfElements() < totalCells)
  {
    return MakeErrorResult(-19503,
                           fmt::format("The .ang reader produced {} scan points but the Image Geometry created at preflight expects {}. The input file may have changed since preflight, or its "
                                       "column header (NCOLS_ODD/NCOLS_EVEN) is inconsistent.",
                                       reader->getNumberOfElements(), totalCells));
  }

  // .ang phase zero and negative values map to the first valid phase.
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    auto& targetArray = m_DataStructure.getDataRefAs<Int32ArrayType>(cellAttributeMatrixPath.createChildPath(ebsdlib::AngFile::Phases));
    auto* phasePtr = static_cast<int32*>(reader->getPointerByName(ebsdlib::Ang::PhaseData));
    for(usize i = 0; i < totalCells; i++)
    {
      phasePtr[i] = std::max(phasePtr[i], 1);
    }
    if(Result<> ioResult = targetArray.getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(phasePtr, totalCells)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
  }

  // Condense the Euler Angles from 3 separate source arrays (Phi1, Phi, Phi2) into a
  // single interleaved 3-component destination array. Uses chunked interleaving to
  // bound memory while still writing bulk chunks via copyFromBuffer.
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    const auto* fComp0Ptr = static_cast<const float*>(reader->getPointerByName(ebsdlib::Ang::Phi1));
    const auto* fComp1Ptr = static_cast<const float*>(reader->getPointerByName(ebsdlib::Ang::Phi));
    const auto* fComp2Ptr = static_cast<const float*>(reader->getPointerByName(ebsdlib::Ang::Phi2));

    auto& cellEulerAngles = m_DataStructure.getDataRefAs<Float32ArrayType>(cellAttributeMatrixPath.createChildPath(ebsdlib::AngFile::EulerAngles));
    auto& eulerStore = cellEulerAngles.getDataStoreRef();

    // Chunked interleaving: interleave k_ChunkSize tuples into a local buffer,
    // then bulk-write the chunk. This avoids both per-element OOC access and
    // allocating a buffer for the entire volume.
    constexpr usize k_ChunkSize = 65536;
    std::vector<float32> eulerBuf(k_ChunkSize * 3);
    for(usize offset = 0; offset < totalCells; offset += k_ChunkSize)
    {
      usize count = std::min(k_ChunkSize, totalCells - offset);
      for(usize i = 0; i < count; i++)
      {
        eulerBuf[3 * i] = fComp0Ptr[offset + i];
        eulerBuf[3 * i + 1] = fComp1Ptr[offset + i];
        eulerBuf[3 * i + 2] = fComp2Ptr[offset + i];
      }
      if(Result<> ioResult = eulerStore.copyFromBuffer(offset * 3, nonstd::span<const float32>(eulerBuf.data(), count * 3)); ioResult.invalid())
      {
        return ConvertResult(std::move(ioResult));
      }
    }
  }

  if(m_ShouldCancel)
  {
    return {};
  }

  // OOC-safe bulk writes for single-component float arrays.
  // Each copyFromBuffer() writes the entire reader buffer in one I/O operation,
  // which is optimal for both in-memory and OOC DataStore backends.
  {
    auto* srcPtr = static_cast<float32*>(reader->getPointerByName(ebsdlib::Ang::ImageQuality));
    auto& targetArray = m_DataStructure.getDataRefAs<Float32ArrayType>(cellAttributeMatrixPath.createChildPath(ebsdlib::Ang::ImageQuality));
    if(Result<> ioResult = targetArray.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(srcPtr, totalCells)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
  }

  {
    auto* srcPtr = static_cast<float32*>(reader->getPointerByName(ebsdlib::Ang::ConfidenceIndex));
    auto& targetArray = m_DataStructure.getDataRefAs<Float32ArrayType>(cellAttributeMatrixPath.createChildPath(ebsdlib::Ang::ConfidenceIndex));
    if(Result<> ioResult = targetArray.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(srcPtr, totalCells)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
  }

  {
    auto* srcPtr = static_cast<float32*>(reader->getPointerByName(ebsdlib::Ang::SEMSignal));
    auto& targetArray = m_DataStructure.getDataRefAs<Float32ArrayType>(cellAttributeMatrixPath.createChildPath(ebsdlib::Ang::SEMSignal));
    if(Result<> ioResult = targetArray.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(srcPtr, totalCells)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
  }

  {
    auto* srcPtr = static_cast<float32*>(reader->getPointerByName(ebsdlib::Ang::Fit));
    auto& targetArray = m_DataStructure.getDataRefAs<Float32ArrayType>(cellAttributeMatrixPath.createChildPath(ebsdlib::Ang::Fit));
    if(Result<> ioResult = targetArray.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(srcPtr, totalCells)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
  }

  {
    auto* srcPtr = static_cast<float32*>(reader->getPointerByName(ebsdlib::Ang::XPosition));
    auto& targetArray = m_DataStructure.getDataRefAs<Float32ArrayType>(cellAttributeMatrixPath.createChildPath(ebsdlib::Ang::XPosition));
    if(Result<> ioResult = targetArray.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(srcPtr, totalCells)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
  }

  {
    auto* srcPtr = static_cast<float32*>(reader->getPointerByName(ebsdlib::Ang::YPosition));
    auto& targetArray = m_DataStructure.getDataRefAs<Float32ArrayType>(cellAttributeMatrixPath.createChildPath(ebsdlib::Ang::YPosition));
    if(Result<> ioResult = targetArray.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(srcPtr, totalCells)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
  }

  return {};
}
