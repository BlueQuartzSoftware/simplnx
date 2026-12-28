#include "ReadH5Ebsd.hpp"

#include "OrientationAnalysis/Filters/RotateEulerRefFrameFilter.hpp"
#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"

#include "simplnx/Common/Numbers.hpp"
#include "simplnx/Common/StringLiteral.hpp"
#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>
#include <EbsdLib/Core/EbsdMacros.h>
#include <EbsdLib/IO/H5EbsdVolumeInfo.h>
#include <EbsdLib/IO/HKL/CtfFields.h>
#include <EbsdLib/IO/HKL/H5CtfVolumeReader.h>
#include <EbsdLib/IO/TSL/AngFields.h>
#include <EbsdLib/IO/TSL/H5AngVolumeReader.h>

#include <mutex>

using namespace nx::core;

namespace
{
constexpr usize k_ChunkTuples = 65536;
constexpr int32 k_CellPhaseOutOfRange = -50030;

// A malformed literal fails to compile: the dereference runs in a constant expression.
constexpr Uuid k_SimplnxCorePluginId = *Uuid::FromString("05cc618b-781f-4ac0-b9ac-43f26ce1854f");
constexpr Uuid k_RotateSampleRefFrameFilterId = *Uuid::FromString("d2451dc1-a5a1-4ac2-a64d-7991669dcffc");

constexpr nx::core::StringLiteralType k_RotationRepresentation_Key = "rotation_representation_index";
constexpr nx::core::StringLiteralType k_RotationAxisAngle_Key = "rotation_axis_angle";
constexpr nx::core::StringLiteralType k_SelectedImageGeometryPath_Key = "input_image_geometry_path";
constexpr nx::core::StringLiteralType k_CreatedImageGeometryPath_Key = "output_image_geometry_path";
constexpr nx::core::StringLiteralType k_RotateSliceBySlice_Key = "rotate_slice_by_slice";
constexpr nx::core::StringLiteralType k_RemoveOriginalGeometry_Key = "remove_original_geometry";
constexpr nx::core::StringLiteralType k_KeepInputGeometryOrigin_Key = "keep_input_geometry_origin";
constexpr nx::core::StringLiteralType k_ClearFeatureAttributeMatrix_Key = "clear_feature_attribute_matrix";

/**
 * @enum RotationRepresentation
 * @brief Selects the representation passed to the sample-frame rotation filter.
 */
enum class RotationRepresentation : uint64
{
  AxisAngle = 0,
  RotationMatrix = 1
};

/**
 * @brief Imports phase metadata into the ensemble arrays.
 * @tparam EbsdReaderType H5Ebsd volume reader type.
 * @tparam EbsdPhase EBSD phase metadata type.
 * @param mInputValues Identifies the file, slice range, and ensemble path.
 * @param mDataStructure Contains the destination arrays.
 * @param reader Reader that supplies phase metadata.
 * @return Error when the file contains no phase metadata, or k_H5EbsdPhaseIndexOutOfRange.
 * @pre Each phase supplies six lattice constants. EbsdLib rejects a LatticeConstants dataset without 6 values.
 */
template <typename EbsdReaderType, typename EbsdPhase>
nx::core::Result<> LoadInfo(const nx::core::ReadH5EbsdInputValues* mInputValues, nx::core::DataStructure& mDataStructure, std::shared_ptr<EbsdReaderType>& reader)
{
  reader->setFileName(mInputValues->input_file_path);
  reader->setSliceStart(mInputValues->start_slice);
  reader->setSliceEnd(mInputValues->end_slice);

  const std::vector<typename EbsdPhase::Pointer> phases = ebsd_reader_utilities::ReadWithH5Lock([&] { return reader->getPhases(); });
  if(phases.empty())
  {
    if(reader->getErrorCode() < 0)
    {
      return {nx::core::MakeErrorResult(
          -50027, fmt::format("Error reading phase information from file '{}'. The reader reported error {}: {}", mInputValues->input_file_path, reader->getErrorCode(), reader->getErrorMessage()))};
    }
    return {nx::core::MakeErrorResult(-50027, fmt::format("Error reading phase information from file '{}'.", mInputValues->input_file_path))};
  }

  // Each phase writes one tuple of the Ensemble arrays at its phase index. Preflight checked the indices, but the
  // file is read again here and may have changed.
  if(nx::core::Result<> phaseIndexResult = ebsd_reader_utilities::ValidateH5EbsdPhaseIndices(phases, mInputValues->input_file_path); phaseIndexResult.invalid())
  {
    return phaseIndexResult;
  }

  // Reserve index zero for invalid phase data.
  ShapeType tDims = {phases.size() + 1};

  nx::core::DataPath cellEnsembleMatrixPath = mInputValues->cell_ensemble_matrix_path;

  nx::core::DataPath xtalDataPath = cellEnsembleMatrixPath.createChildPath(nx::core::h5_ebsd_ensemble_data::k_CrystalStructures);
  auto& xtalData = mDataStructure.getDataRefAs<nx::core::UInt32ArrayType>(xtalDataPath);
  if(nx::core::Result<> resizeResult = xtalData.getIDataStore()->resizeTuples(tDims); resizeResult.invalid())
  {
    return nx::core::ConvertResult(std::move(resizeResult));
  }

  nx::core::DataPath latticeDataPath = cellEnsembleMatrixPath.createChildPath(nx::core::h5_ebsd_ensemble_data::k_LatticeConstants);
  auto& latticData = mDataStructure.getDataRefAs<nx::core::Float32ArrayType>(latticeDataPath);
  if(nx::core::Result<> resizeResult = latticData.getIDataStore()->resizeTuples(tDims); resizeResult.invalid())
  {
    return nx::core::ConvertResult(std::move(resizeResult));
  }

  nx::core::DataPath matNamesDataath = cellEnsembleMatrixPath.createChildPath(nx::core::h5_ebsd_ensemble_data::k_MaterialName);
  auto& matNameData = mDataStructure.getDataRefAs<nx::core::StringArray>(matNamesDataath);
  if(nx::core::Result<> resizeResult = matNameData.resizeTuples(tDims); resizeResult.invalid())
  {
    return nx::core::ConvertResult(std::move(resizeResult));
  }

  // Index zero represents cells without a valid phase.
  xtalData[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  latticData[0] = 0.0f;
  latticData[1] = 0.0f;
  latticData[2] = 0.0f;
  latticData[3] = 0.0f;
  latticData[4] = 0.0f;
  latticData[5] = 0.0f;

  for(usize i = 0; i < phases.size(); i++)
  {
    int32 phaseID = phases[i]->getPhaseIndex();
    xtalData[phaseID] = phases[i]->determineOrientationOpsIndex();
    matNameData[phaseID] = phases[i]->getMaterialName();
    std::vector<float32> latticeConstant = phases[i]->getLatticeConstants();

    latticData[phaseID * 6ULL] = latticeConstant[0];
    latticData[phaseID * 6ULL + 1] = latticeConstant[1];
    latticData[phaseID * 6ULL + 2] = latticeConstant[2];
    latticData[phaseID * 6ULL + 3] = latticeConstant[3];
    latticData[phaseID * 6ULL + 4] = latticeConstant[4];
    latticData[phaseID * 6ULL + 5] = latticeConstant[5];
  }

  return {};
}

/**
 * @brief Copies selected EBSD data arrays from the H5Ebsd reader into the DataStructure.
 *
 * Each selected array uses one bulk destination write. EbsdLib owns the complete
 * source buffer, so this operation supports an out-of-core destination but does
 * not provide bounded source memory.
 *
 * @tparam H5EbsdReaderType H5Ebsd volume reader type.
 * @tparam T Array value type.
 * @param dataStructure Contains the destination arrays.
 * @param ebsdReader Owns parsed source buffers.
 * @param arrayNames Candidate array names of type T.
 * @param selectedArrayNames Names selected for import.
 * @param cellAttributeMatrixPath Parent path for destination arrays.
 * @param totalPoints Volume tuple count.
 * @return Success or the first destination store write error.
 * @pre Reader pointers and destination ranges contain totalPoints times each array's component count.
 */
template <typename H5EbsdReaderType, typename T>
nx::core::Result<> CopyData(nx::core::DataStructure& dataStructure, H5EbsdReaderType* ebsdReader, const std::vector<std::string>& arrayNames, std::set<std::string> selectedArrayNames,
                            const nx::core::DataPath& cellAttributeMatrixPath, usize totalPoints)
{
  using DataArrayType = nx::core::DataArray<T>;
  for(const auto& arrayName : arrayNames)
  {
    if(selectedArrayNames.find(arrayName) != selectedArrayNames.end())
    {
      T* sourcePtr = static_cast<T*>(ebsdReader->getPointerByName(arrayName));
      nx::core::DataPath dataPath = cellAttributeMatrixPath.createChildPath(arrayName);
      auto& destination = dataStructure.getDataRefAs<DataArrayType>(dataPath);
      // Use one destination transfer because EbsdLib already owns the full source array.
      if(nx::core::Result<> ioResult = destination.getDataStoreRef().copyFromBuffer(0, nonstd::span<const T>(sourcePtr, totalPoints * destination.getNumberOfComponents())); ioResult.invalid())
      {
        return nx::core::ConvertResult(std::move(ioResult));
      }
    }
  }
  return {};
}

/**
 * @brief Loads one supported H5Ebsd manufacturer representation.
 * @tparam H5EbsdReaderType H5Ebsd volume reader type.
 * @tparam PhaseType EBSD phase metadata type.
 * @param mInputValues Identifies the file, slice range, arrays, and destinations.
 * @param dataStructure Contains destination objects.
 * @param eulerNames Names the three Euler channels and phase channel.
 * @param mMessageHandler Receives status messages.
 * @param selectedArrayNames Names selected for import.
 * @param dcDims Selected volume dimensions.
 * @param floatArrayNames Candidate float arrays.
 * @param intArrayNames Candidate integer arrays.
 * @param shouldCancel Signals cancellation during phase validation.
 * @return Phase, EbsdLib load, or destination store errors.
 * @pre Dimension products fit usize and destination arrays match the selected volume.
 *
 * EbsdLib materializes selected source arrays. Destination writes stop after
 * the first store error.
 */
template <typename H5EbsdReaderType, typename PhaseType>
nx::core::Result<> LoadEbsdData(const nx::core::ReadH5EbsdInputValues* mInputValues, nx::core::DataStructure& dataStructure, const std::vector<std::string>& eulerNames,
                                const nx::core::IFilter::MessageHandler& mMessageHandler, std::set<std::string> selectedArrayNames, const std::array<usize, 3>& dcDims,
                                const std::vector<std::string>& floatArrayNames, const std::vector<std::string>& intArrayNames, const std::atomic_bool& shouldCancel)
{
  std::shared_ptr<H5EbsdReaderType> ebsdReader = std::dynamic_pointer_cast<H5EbsdReaderType>(H5EbsdReaderType::New());
  if(nullptr == ebsdReader)
  {
    return {nx::core::MakeErrorResult(-50006, fmt::format("Error instantiating H5EbsdVolumeReader for file '{}'.", mInputValues->input_file_path))};
  }
  ebsdReader->setFileName(mInputValues->input_file_path);
  nx::core::Result<> result = LoadInfo<H5EbsdReaderType, PhaseType>(mInputValues, dataStructure, ebsdReader);
  if(result.invalid())
  {
    return result;
  }

  const auto manufacturer = ebsd_reader_utilities::ReadWithH5Lock([&] { return ebsdReader->getManufacturer(); });

  if(selectedArrayNames.find(ebsdlib::CellData::EulerAngles) != selectedArrayNames.end())
  {
    selectedArrayNames.insert(eulerNames[0]);
    selectedArrayNames.insert(eulerNames[1]);
    selectedArrayNames.insert(eulerNames[2]);
  }
  if(selectedArrayNames.find(ebsdlib::CellData::Phases) != selectedArrayNames.end())
  {
    selectedArrayNames.insert(eulerNames[3]);
  }

  mMessageHandler.sendMessage(nx::core::IFilter::Message{.type = nx::core::IFilter::Message::Type::Info, .message = fmt::format("Reading EBSD Data from file {}", mInputValues->input_file_path)});

  ebsdReader->setSliceStart(mInputValues->start_slice);
  ebsdReader->setSliceEnd(mInputValues->end_slice);
  ebsdReader->readAllArrays(false);
  auto arraysToRead = selectedArrayNames;
  if(manufacturer == ebsdlib::Ctf::Manufacturer && selectedArrayNames.find(ebsdlib::CellData::EulerAngles) != selectedArrayNames.end())
  {
    // HKL Euler correction needs source phases even when they are not an output.
    arraysToRead.insert(eulerNames[3]);
  }
  ebsdReader->setArraysToRead(arraysToRead);
  const int32 err = ebsd_reader_utilities::ReadWithH5Lock([&] { return ebsdReader->loadData(dcDims[0], dcDims[1], dcDims[2], ebsdReader->getStackingOrder()); });
  if(err < 0)
  {
    return {nx::core::MakeErrorResult(-50003, fmt::format("Error loading data from H5Ebsd file '{}'. Error from EbsdLib is {}", mInputValues->input_file_path, err))};
  }

  nx::core::DataPath geometryPath = mInputValues->data_container_path;
  nx::core::DataPath cellAttributeMatrixPath = mInputValues->cell_attribute_matrix_path;

  usize totalPoints = dcDims[0] * dcDims[1] * dcDims[2];

  // Oxford correction uses the ensemble crystal structure for each cell phase.
  nx::core::DataPath cellEnsembleMatrixPath = mInputValues->cell_ensemble_matrix_path;
  nx::core::DataPath xtalDataPath = cellEnsembleMatrixPath.createChildPath(nx::core::h5_ebsd_ensemble_data::k_CrystalStructures);
  auto& xtalData = dataStructure.getDataRefAs<nx::core::UInt32ArrayType>(xtalDataPath);

  auto* phasePtr = static_cast<int32*>(ebsdReader->getPointerByName(eulerNames[3]));
  if(manufacturer == ebsdlib::Ctf::Manufacturer && phasePtr != nullptr)
  {
    // An HKL cell Phase is an index into the Ensemble arrays, here and in later filters. Check each one before any cell data is written.
    const usize ensembleTupleCount = RequireTupleCount(xtalData.getNumberOfTuples());
    for(usize i = 0; i < totalPoints; i++)
    {
      if(i % k_ChunkTuples == 0 && shouldCancel)
      {
        return {};
      }
      if(phasePtr[i] < 0 || static_cast<usize>(phasePtr[i]) >= ensembleTupleCount)
      {
        return {nx::core::MakeErrorResult(k_CellPhaseOutOfRange,
                                          fmt::format("Scan point {} of file '{}' carries phase value {}, which is outside the valid range [0, {}] established by the file's phase definitions.", i,
                                                      mInputValues->input_file_path, phasePtr[i], ensembleTupleCount - 1))};
      }
    }
  }
  nx::core::DataPath phaseDataPath = cellAttributeMatrixPath.createChildPath(ebsdlib::H5Ebsd::Phases);
  if(selectedArrayNames.find(eulerNames[3]) != selectedArrayNames.end())
  {
    auto* phaseDataArrayPtr = dataStructure.getDataAs<nx::core::Int32ArrayType>(phaseDataPath);
    if(nx::core::Result<> ioResult = phaseDataArrayPtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(phasePtr, totalPoints)); ioResult.invalid())
    {
      return nx::core::ConvertResult(std::move(ioResult));
    }
  }

  if(selectedArrayNames.find(ebsdlib::CellData::EulerAngles) != selectedArrayNames.end())
  {
    auto* euler0Ptr = static_cast<float32*>(ebsdReader->getPointerByName(eulerNames[0]));
    auto* euler1Ptr = static_cast<float32*>(ebsdReader->getPointerByName(eulerNames[1]));
    auto* euler2Ptr = static_cast<float32*>(ebsdReader->getPointerByName(eulerNames[2]));
    nx::core::DataPath eulerDataPath = cellAttributeMatrixPath.createChildPath(ebsdlib::CellData::EulerAngles);
    auto& eulerData = dataStructure.getDataRefAs<nx::core::Float32ArrayType>(eulerDataPath);

    float32 degToRad = 1.0f;
    if(mInputValues->euler_representation != ebsdlib::AngleRepresentation::Radians && mInputValues->use_recommended_transform)
    {
      degToRad = nx::core::numbers::k_PiV<float32> / 180.0F;
    }
    // Interleave the three Euler channels in bounded destination pages. Apply
    // Oxford correction in the same pass to avoid a second output scan.
    auto eulerBuf = std::make_unique<float32[]>(k_ChunkTuples * 3);

    // Reuse the reader-owned phase buffer; cache only the ensemble crystal structures.
    std::unique_ptr<uint32[]> xtalCache;
    bool applyHexCorrection = (manufacturer == ebsdlib::Ctf::Manufacturer);
    if(applyHexCorrection)
    {
      usize numXtal = xtalData.getSize();
      xtalCache = std::make_unique<uint32[]>(numXtal);
      if(nx::core::Result<> ioResult = xtalData.getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint32>(xtalCache.get(), numXtal)); ioResult.invalid())
      {
        return nx::core::ConvertResult(std::move(ioResult));
      }
    }

    auto& eulerStore = eulerData.getDataStoreRef();
    for(usize startTup = 0; startTup < totalPoints; startTup += k_ChunkTuples)
    {
      usize count = std::min(k_ChunkTuples, totalPoints - startTup);
      for(usize i = 0; i < count; i++)
      {
        usize srcIdx = startTup + i;
        eulerBuf[i * 3] = euler0Ptr[srcIdx] * degToRad;
        eulerBuf[i * 3 + 1] = euler1Ptr[srcIdx] * degToRad;
        eulerBuf[i * 3 + 2] = euler2Ptr[srcIdx] * degToRad;
        if(applyHexCorrection && xtalCache[phasePtr[srcIdx]] == ebsdlib::CrystalStructure::Hexagonal_High)
        {
          eulerBuf[i * 3 + 2] += (30.0F * degToRad);
        }
      }
      if(nx::core::Result<> ioResult = eulerStore.copyFromBuffer(startTup * 3, nonstd::span<const float32>(eulerBuf.get(), count * 3)); ioResult.invalid())
      {
        return nx::core::ConvertResult(std::move(ioResult));
      }
    }
  }

  // Copy the remaining selected EbsdLib buffers to their destination arrays.
  if(nx::core::Result<> copyResult = ::CopyData<H5EbsdReaderType, float32>(dataStructure, ebsdReader.get(), floatArrayNames, selectedArrayNames, cellAttributeMatrixPath, totalPoints);
     copyResult.invalid())
  {
    return nx::core::ConvertResult(std::move(copyResult));
  }
  if(nx::core::Result<> copyResult = ::CopyData<H5EbsdReaderType, int>(dataStructure, ebsdReader.get(), intArrayNames, selectedArrayNames, cellAttributeMatrixPath, totalPoints); copyResult.invalid())
  {
    return nx::core::ConvertResult(std::move(copyResult));
  }

  return {};
}

} // namespace

ReadH5Ebsd::ReadH5Ebsd(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ReadH5EbsdInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_MessageHandler(mesgHandler)
, m_ShouldCancel(shouldCancel)
, m_InputValues(inputValues)
{
}

Result<> ReadH5Ebsd::operator()()
{
  std::array<int64, 3> dims{};
  std::string manufacturer;
  std::array<float32, 3> sampleTransAxis{};
  float32 sampleTransAngle = 0;
  std::array<float32, 3> eulerTransAxis{};
  float32 eulerTransAngle = 0;
  {
    // EbsdLib may reopen the file from its metadata getters.
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    auto volumeInfoReader = ebsdlib::H5EbsdVolumeInfo::New();
    volumeInfoReader->setFileName(m_InputValues->input_file_path);
    if(volumeInfoReader->readVolumeInfo() < 0)
    {
      return MakeErrorResult(-50000, fmt::format("Could not read H5EbsdVolumeInfo from file '{}", m_InputValues->input_file_path));
    }
    volumeInfoReader->getDims(dims[0], dims[1], dims[2]);
    manufacturer = volumeInfoReader->getManufacturer();
    sampleTransAxis = volumeInfoReader->getSampleTransformationAxis();
    sampleTransAngle = volumeInfoReader->getSampleTransformationAngle();
    eulerTransAxis = volumeInfoReader->getEulerTransformationAxis();
    eulerTransAngle = volumeInfoReader->getEulerTransformationAngle();
  }

  // Restrict Z to the inclusive slice range selected by the caller.
  const std::array<usize, 3> dcDims = {static_cast<usize>(dims[0]), static_cast<usize>(dims[1]),
                                       static_cast<usize>(static_cast<int64>(m_InputValues->end_slice) - static_cast<int64>(m_InputValues->start_slice) + 1)};

  std::set<std::string> mSelectedArrayNames;
  for(const auto& selectedArrayName : m_InputValues->hdf5_data_paths)
  {
    // Preflight does not create a selected array that no selected slice holds, so it is not read.
    if(m_DataStructure.containsData(m_InputValues->cell_attribute_matrix_path.createChildPath(selectedArrayName)))
    {
      mSelectedArrayNames.insert(selectedArrayName);
    }
  }

  if(manufacturer == ebsdlib::Ang::Manufacturer)
  {
    std::vector<std::string> eulerPhaseArrays = {ebsdlib::Ang::Phi1, ebsdlib::Ang::Phi, ebsdlib::Ang::Phi2, ebsdlib::Ang::PhaseData};
    std::vector<std::string> floatArrays = {ebsdlib::Ang::ImageQuality, ebsdlib::Ang::ConfidenceIndex, ebsdlib::Ang::SEMSignal, ebsdlib::Ang::Fit, ebsdlib::Ang::XPosition, ebsdlib::Ang::YPosition};
    std::vector<std::string> intArrays = {};
    Result<> result = LoadEbsdData<ebsdlib::H5AngVolumeReader, ebsdlib::AngPhase>(m_InputValues, m_DataStructure, eulerPhaseArrays, m_MessageHandler, mSelectedArrayNames, dcDims, floatArrays,
                                                                                  intArrays, m_ShouldCancel);
    if(result.invalid())
    {
      return result;
    }
  }
  else if(manufacturer == ebsdlib::Ctf::Manufacturer)
  {
    std::vector<std::string> eulerPhaseArrays = {ebsdlib::Ctf::Euler1, ebsdlib::Ctf::Euler2, ebsdlib::Ctf::Euler3, ebsdlib::Ctf::Phase};
    std::vector<std::string> floatArrays = {ebsdlib::Ctf::MAD, ebsdlib::Ctf::X, ebsdlib::Ctf::Y};
    std::vector<std::string> intArrays = {ebsdlib::Ctf::Bands, ebsdlib::Ctf::Error, ebsdlib::Ctf::BC, ebsdlib::Ctf::BS};
    Result<> result = LoadEbsdData<ebsdlib::H5CtfVolumeReader, ebsdlib::CtfPhase>(m_InputValues, m_DataStructure, eulerPhaseArrays, m_MessageHandler, mSelectedArrayNames, dcDims, floatArrays,
                                                                                  intArrays, m_ShouldCancel);
    if(result.invalid())
    {
      return result;
    }
  }
  else
  {
    return MakeErrorResult(-50001, fmt::format("Could not determine or match a supported manufacturer from the data file. Supported manufacturer codes are: '{}' and '{}'", ebsdlib::Ctf::Manufacturer,
                                               ebsdlib::Ang::Manufacturer));
  }
  if(m_ShouldCancel)
  {
    return {};
  }
  if(m_InputValues->use_recommended_transform)
  {

    nx::core::DataPath eulerDataPath = m_InputValues->cell_attribute_matrix_path.createChildPath(ebsdlib::CellData::EulerAngles);

    if(eulerTransAngle > 0 && m_DataStructure.containsData(eulerDataPath))
    {
      RotateEulerRefFrameFilter rotEuler;
      Arguments args;
      args.insertOrAssign(RotateEulerRefFrameFilter::k_RotationAxisAngle_Key,
                          std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{eulerTransAxis[0], eulerTransAxis[1], eulerTransAxis[2], eulerTransAngle}));

      args.insertOrAssign(RotateEulerRefFrameFilter::k_EulerAnglesArrayPath_Key, std::make_any<DataPath>(eulerDataPath));
      // Validate the stored Euler transform before it changes the imported array.
      auto preflightResult = rotEuler.preflight(m_DataStructure, args);
      if(preflightResult.output_actions.invalid())
      {
        return {nonstd::make_unexpected(preflightResult.output_actions.errors())};
      }

      auto executeResult = rotEuler.execute(m_DataStructure, args, nullptr, m_MessageHandler, m_ShouldCancel);
      if(executeResult.result.invalid())
      {
        return MakeErrorResult(-50011, fmt::format("Error executing {}", rotEuler.humanName()));
      }
    }

    if(sampleTransAngle > 0)
    {
      auto* filterListPtr = Application::Instance()->getFilterList();

      const FilterHandle kRotateSampleRefFrameFilterHandle(k_RotateSampleRefFrameFilterId, k_SimplnxCorePluginId);

      auto filter = filterListPtr->createFilter(kRotateSampleRefFrameFilterHandle);
      if(nullptr == filter)
      {
        return MakeErrorResult(-50010, fmt::format("Error creating RotateSampleRefFrame filter. Ensure the SimplnxCore plugin is loaded."));
      }
      Arguments args;

      // The imported geometry has no Feature Attribute Matrix; keep the old copy behavior.
      args.insertOrAssign(::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
      args.insertOrAssign(::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(m_InputValues->data_container_path));
      args.insertOrAssign(::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true));
      // Preflight already assigned the transformed origin via UpdateImageGeomAction.
      // Keep it here so the sample rotation does not transform the origin twice.
      args.insertOrAssign(::k_KeepInputGeometryOrigin_Key, std::make_any<bool>(true));

      args.insertOrAssign(::k_RotationRepresentation_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(::RotationRepresentation::AxisAngle)));
      args.insertOrAssign(::k_RotationAxisAngle_Key, std::make_any<VectorFloat32ParameterType::ValueType>({sampleTransAxis[0], sampleTransAxis[1], sampleTransAxis[2], sampleTransAngle}));
      args.insertOrAssign(::k_RotateSliceBySlice_Key, std::make_any<bool>(true));

      // Validate the plugin-provided sample transform before it changes geometry.
      m_MessageHandler.sendMessage(nx::core::IFilter::Message{.type = IFilter::Message::Type::Info, .message = fmt::format("Preflighting {}...", filter->humanName())});
      nx::core::IFilter::PreflightResult preflightResult = filter->preflight(m_DataStructure, args);
      if(preflightResult.output_actions.invalid())
      {
        return {nonstd::make_unexpected(preflightResult.output_actions.errors())};
      }

      m_MessageHandler.sendMessage(nx::core::IFilter::Message{.type = IFilter::Message::Type::Info, .message = fmt::format("Executing {}", filter->humanName())});
      auto executeResult = filter->execute(m_DataStructure, args, nullptr, m_MessageHandler, m_ShouldCancel);
      if(executeResult.result.invalid())
      {
        return {{nonstd::make_unexpected(executeResult.result.errors())}};
      }
    }
  }

  return {};
}
