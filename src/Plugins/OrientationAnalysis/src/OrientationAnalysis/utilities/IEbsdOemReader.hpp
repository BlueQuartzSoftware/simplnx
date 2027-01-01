#pragma once

#include "OrientationAnalysis/OrientationAnalysis_export.hpp"
#include "OrientationAnalysis/Parameters/OEMEbsdScanSelectionParameter.h"
#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"

#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/IFilter.hpp"

#include <EbsdLib/IO/BrukerNano/H5EspritReader.h>
#include <EbsdLib/IO/HKL/H5OINAReader.h>
#include <EbsdLib/IO/TSL/H5OIMReader.h>

#include <fmt/format.h>

namespace nx::core
{
/**
 * @struct ReadH5DataInputValues
 * @brief Selects OEM scans, optional conversions, and destination paths.
 */
struct ORIENTATIONANALYSIS_EXPORT ReadH5DataInputValues
{
  OEMEbsdScanSelectionParameter::ValueType selected_scan_names;
  bool read_pattern_data{};
  DataPath image_geometry_path;
  DataPath cell_attribute_matrix_path;
  DataPath cell_ensemble_attribute_matrix_path;
  bool edax_hexagonal_alignment{};
  bool convert_phase_to_int32{};
};

/**
 * @class IEbsdOemReader
 * @brief Provides the shared sequential workflow for OEM HDF5 EBSD readers.
 * @tparam T EbsdLib H5OIMReader, H5OINAReader, or H5EspritReader type.
 *
 * The base owns one EbsdLib reader and borrows the data structure, message
 * handler, cancellation flag, and input values. It loads one complete scan at
 * a time. Derived classes copy that scan into the volume arrays.
 *
 * Cancellation is checked before each scan. It returns success and preserves
 * scans copied before cancellation.
 */
template <class T>
class ORIENTATIONANALYSIS_EXPORT IEbsdOemReader
{
public:
  /**
   * @brief Initializes an OEM scan reader.
   * @param dataStructure Provides destination arrays and geometry.
   * @param mesgHandler Receives scan status messages.
   * @param shouldCancel Signals cancellation between scans.
   * @param inputValues Selects the file, scans, conversions, and destinations.
   * @pre All arguments outlive this reader.
   */
  IEbsdOemReader(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, const ReadH5DataInputValues* inputValues)
  : m_Reader(T::New())
  , m_DataStructure(dataStructure)
  , m_ShouldCancel(shouldCancel)
  , m_MessageHandler(mesgHandler)
  , m_InputValues(inputValues)
  {

    m_Reader->setFileName(inputValues->selected_scan_names.input_file_path.string());
  }

  virtual ~IEbsdOemReader() noexcept = default;

  IEbsdOemReader(const IEbsdOemReader&) = delete;
  IEbsdOemReader(IEbsdOemReader&&) noexcept = delete;
  IEbsdOemReader& operator=(const IEbsdOemReader&) = delete;
  IEbsdOemReader& operator=(IEbsdOemReader&&) noexcept = delete;

  /// Error code for an EbsdLib failure while the full scan is read.
  static constexpr int32 k_ScanReadError = -8970;
  /// Error code for an EbsdLib failure while the header of the scan being imported is read.
  static constexpr int32 k_ScanHeaderReadError = -8973;
  /// Error code for an EbsdLib failure while the header of the first selected scan is read.
  static constexpr int32 k_FirstScanHeaderReadError = -8974;

  /**
   * @brief Loads scans in selection order and copies them to the requested Z stacking order.
   * @return Reader, phase-metadata, scan-dimension mismatch, or derived copy errors.
   *
   * The method sets the destination geometry unit to micrometers before import.
   */
  Result<> execute()
  {
    if constexpr(std::is_same_v<T, ebsdlib::H5OIMReader> || std::is_same_v<T, ebsdlib::H5EspritReader>)
    {
      if(m_DataStructure.getDataAs<ImageGeom>(m_InputValues->image_geometry_path) == nullptr)
      {
        return MakeErrorResult(ebsd_reader_utilities::k_OemDestinationMismatch, fmt::format("File '{}' has no destination geometry '{}'. Apply preflight actions before import.",
                                                                                            m_Reader->getFileName(), m_InputValues->image_geometry_path.toString()));
      }
    }
    auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
    imageGeom.setUnits(IGeometry::LengthUnit::Micrometer);

    if constexpr(std::is_same_v<T, ebsdlib::H5OIMReader> || std::is_same_v<T, ebsdlib::H5EspritReader>)
    {
      // Every scan is compared with the first one; read its header once for the whole import.
      if(Result<> firstResult = loadFirstScanHeader(); firstResult.invalid())
      {
        return firstResult;
      }
    }

    const auto& scanNames = m_InputValues->selected_scan_names.scan_names;
    int index = 0;
    for(const auto& currentScanName : scanNames)
    {
      if(m_ShouldCancel)
      {
        return {};
      }

      m_MessageHandler.sendMessage({.type = IFilter::Message::Type::Info, .message = fmt::format("Importing Index {}", currentScanName)});

      Result<> readResults = readData(currentScanName);
      if(readResults.invalid())
      {
        return readResults;
      }

      // readData() already compares OIM and Esprit scans with the first scan (-67606) and the geometry (-67616).
      if constexpr(!std::is_same_v<T, ebsdlib::H5OIMReader> && !std::is_same_v<T, ebsdlib::H5EspritReader>)
      {
        if(static_cast<usize>(m_Reader->getXDimension()) != imageGeom.getNumXCells() || static_cast<usize>(m_Reader->getYDimension()) != imageGeom.getNumYCells())
        {
          return MakeErrorResult(-8972, fmt::format("Scan '{}' in file '{}' has {} columns and {} rows, but the Image Geometry '{}' has {} columns and {} rows. Select scans with the same dimensions.",
                                                    currentScanName, m_InputValues->selected_scan_names.input_file_path.string(), m_Reader->getXDimension(), m_Reader->getYDimension(),
                                                    m_InputValues->image_geometry_path.toString(), imageGeom.getNumXCells(), imageGeom.getNumYCells()));
        }
      }

      const int sliceIndex = m_InputValues->selected_scan_names.stacking_order == ref_frame_z_dir::k_HightoLow ? static_cast<int>(scanNames.size()) - 1 - index : index;
      Result<> copyDataResults = copyRawEbsdData(sliceIndex);
      if(copyDataResults.invalid())
      {
        return copyDataResults;
      }

      ++index;
    }
    return {};
  }

  const std::atomic_bool& getCancel()
  {
    return m_ShouldCancel;
  }

  /**
   * @brief Loads one scan and copies its phase metadata to ensemble arrays.
   * @param scanName HDF5 scan path selected by the user.
   * @return Header, dataset, destination, EbsdLib read, or missing-phase errors.
   * @pre Ensemble arrays reserve index zero and contain every source phase index.
   * @pre Each source phase supplies six lattice constants.
   *
   * Standard AngFile ensemble names let all OEM formats feed the same downstream
   * orientation filters.
   */
  Result<> readData(const std::string& scanName)
  {
    m_Reader->setReadPatternData(m_InputValues->read_pattern_data);
    m_Reader->setHDF5Path(scanName);

    if constexpr(std::is_same_v<T, ebsdlib::H5OIMReader> || std::is_same_v<T, ebsdlib::H5EspritReader>)
    {
      if(m_InputValues->selected_scan_names.scan_names.empty())
      {
        return MakeErrorResult(ebsd_reader_utilities::k_OemDestinationMismatch, fmt::format("File '{}' has 0 selected scans. Select at least one scan and run preflight.", m_Reader->getFileName()));
      }
      // EbsdLib can reorder pattern buffers during readFile, so check metadata first.
      if(const int32 err = ebsd_reader_utilities::ReadOemHeader(*m_Reader); err < 0)
      {
        return MakeErrorResult(k_ScanHeaderReadError, fmt::format("Could not read the header of scan '{}' in file '{}': {}", scanName, m_Reader->getFileName(), m_Reader->getErrorMessage()));
      }
      constexpr int32 k_MissingPatternDimensions =
          std::is_same_v<T, ebsdlib::H5OIMReader> ? ebsd_reader_utilities::k_OimMissingPatternDimensions : ebsd_reader_utilities::k_EspritMissingPatternDimensions;
      if(auto result = ebsd_reader_utilities::ValidateOemHeader(*m_Reader, m_InputValues->read_pattern_data, k_MissingPatternDimensions); result.invalid())
      {
        return result;
      }
      if(Result<> firstResult = loadFirstScanHeader(); firstResult.invalid())
      {
        return firstResult;
      }
      if(auto result = ebsd_reader_utilities::ValidateOemScanCompatibility(*m_FirstScanHeader, *m_Reader, m_InputValues->read_pattern_data); result.invalid())
      {
        return result;
      }
      if(m_InputValues->read_pattern_data)
      {
        if(auto result = ebsd_reader_utilities::ValidateOemPatternDataset(*m_Reader); result.invalid())
        {
          return result;
        }
      }
      const auto& geometry = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
      if(geometry.getNumXCells() != static_cast<usize>(m_Reader->getXDimension()) || geometry.getNumYCells() != static_cast<usize>(m_Reader->getYDimension()) ||
         geometry.getNumZCells() != m_InputValues->selected_scan_names.scan_names.size())
      {
        return MakeErrorResult(ebsd_reader_utilities::k_OemDestinationMismatch,
                               fmt::format("File '{}' scan '{}' grid X={}, Y={}, selected scans={} does not match destination geometry '{}' X={}, Y={}, Z={}. Run preflight again.",
                                           m_Reader->getFileName(), scanName, m_Reader->getXDimension(), m_Reader->getYDimension(), m_InputValues->selected_scan_names.scan_names.size(),
                                           m_InputValues->image_geometry_path.toString(), geometry.getNumXCells(), geometry.getNumYCells(), geometry.getNumZCells()));
      }
      if(m_InputValues->read_pattern_data)
      {
        std::array<int32, 2> dims = {};
        m_Reader->getPatternDims(dims);
        const std::string name = std::is_same_v<T, ebsdlib::H5EspritReader> ? ebsdlib::H5Esprit::RawPatterns : ebsdlib::Ang::PatternData;
        const auto path = m_InputValues->cell_attribute_matrix_path.createChildPath(name);
        const auto* patternsPtr = m_DataStructure.getDataAs<UInt8ArrayType>(path);
        if(patternsPtr == nullptr || patternsPtr->getComponentShape() != ShapeType{static_cast<usize>(dims[0]), static_cast<usize>(dims[1])})
        {
          return MakeErrorResult(ebsd_reader_utilities::k_OemPatternDestinationMismatch,
                                 fmt::format("File '{}' scan '{}' pattern height={}, width={} does not match destination '{}'. Run preflight again.", m_Reader->getFileName(), scanName, dims[0],
                                             dims[1], path.toString()));
        }
      }
    }

    if(const int32 err = ebsd_reader_utilities::ReadOemFile(*m_Reader); err < 0)
    {
      return MakeErrorResult(k_ScanReadError, fmt::format("Attempting to read scan '{}' from file '{}' produced an error from the '{}' class.\n  Error Code: {}\n  Message: {}", scanName,
                                                          m_Reader->getFileName(), m_Reader->getNameOfClass(), m_Reader->getErrorCode(), m_Reader->getErrorMessage()));
    }

    const auto phases = m_Reader->getPhaseVector();
    if(phases.empty())
    {
      return MakeErrorResult(-8971, fmt::format("'{}' did not parse any phases from the .h5 file '{}' for scan '{}'", m_Reader->getNameOfClass(), scanName, m_Reader->getFileName()));
    }

    // Use shared AngFile ensemble names for every OEM reader format.
    auto& crystalStructures = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->cell_ensemble_attribute_matrix_path.createChildPath(ebsdlib::AngFile::CrystalStructures));
    auto& materialNames = m_DataStructure.getDataRefAs<StringArray>(m_InputValues->cell_ensemble_attribute_matrix_path.createChildPath(ebsdlib::AngFile::MaterialName));
    auto& latticeConstantsArray = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->cell_ensemble_attribute_matrix_path.createChildPath(ebsdlib::AngFile::LatticeConstants));
    Float32ArrayType::StoreType* latticeConstantsPtr = latticeConstantsArray.getDataStore();

    if constexpr(std::is_same_v<T, ebsdlib::H5OIMReader> || std::is_same_v<T, ebsdlib::H5EspritReader>)
    {
      auto materialNamesTuplesResult = ResolveTupleCount(materialNames.getNumberOfTuples(), materialNames.getName());
      if(materialNamesTuplesResult.invalid())
      {
        return ConvertResult(std::move(materialNamesTuplesResult));
      }
      const usize materialNamesTuples = materialNamesTuplesResult.value();
      auto latticeConstantsArrayTuplesResult = ResolveTupleCount(latticeConstantsArray.getNumberOfTuples(), latticeConstantsArray.getName());
      if(latticeConstantsArrayTuplesResult.invalid())
      {
        return ConvertResult(std::move(latticeConstantsArrayTuplesResult));
      }
      const usize latticeConstantsArrayTuples = latticeConstantsArrayTuplesResult.value();
      auto crystalStructuresTuplesResult = ResolveTupleCount(crystalStructures.getNumberOfTuples(), crystalStructures.getName());
      if(crystalStructuresTuplesResult.invalid())
      {
        return ConvertResult(std::move(crystalStructuresTuplesResult));
      }
      const usize crystalStructuresTuples = crystalStructuresTuplesResult.value();
      for(const auto& phase : phases)
      {
        const int32 id = phase == nullptr ? -1 : phase->getPhaseIndex();
        if(id <= 0 || static_cast<usize>(id) >= crystalStructuresTuples || static_cast<usize>(id) >= materialNamesTuples || static_cast<usize>(id) >= latticeConstantsArrayTuples ||
           phase->getLatticeConstants().size() != 6)
        {
          return MakeErrorResult(
              ebsd_reader_utilities::k_OemPhaseDestinationMismatch,
              fmt::format("File '{}' scan '{}' phase ID {} does not fit ensemble '{}' with {} tuples or does not have six lattice constants. Run preflight again with a valid phase table.",
                          m_Reader->getFileName(), scanName, id, m_InputValues->cell_ensemble_attribute_matrix_path.toString(), crystalStructuresTuples));
        }
      }
    }

    crystalStructures[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
    materialNames[0] = "Invalid Phase";
    latticeConstantsPtr->setComponent(0, 0, 0.0f);
    latticeConstantsPtr->setComponent(0, 1, 0.0f);
    latticeConstantsPtr->setComponent(0, 2, 0.0f);
    latticeConstantsPtr->setComponent(0, 3, 0.0f);
    latticeConstantsPtr->setComponent(0, 4, 0.0f);
    latticeConstantsPtr->setComponent(0, 5, 0.0f);
    for(const auto& phase : phases)
    {
      const int32 phaseId = phase->getPhaseIndex();
      crystalStructures[phaseId] = phase->determineOrientationOpsIndex();
      materialNames[phaseId] = phase->getMaterialName();
      std::vector<float32> lc = phase->getLatticeConstants();

      latticeConstantsPtr->setComponent(phaseId, 0, lc[0]);
      latticeConstantsPtr->setComponent(phaseId, 1, lc[1]);
      latticeConstantsPtr->setComponent(phaseId, 2, lc[2]);
      latticeConstantsPtr->setComponent(phaseId, 3, lc[3]);
      latticeConstantsPtr->setComponent(phaseId, 4, lc[4]);
      latticeConstantsPtr->setComponent(phaseId, 5, lc[5]);
    }

    return {};
  }

  /**
   * @brief Copies the currently loaded scan into its destination volume range.
   * @param index Zero-based destination Z slice. execute() computes it from the selection index and the stacking order.
   * @return Source conversion or destination transfer errors.
   */
  virtual Result<> copyRawEbsdData(int index) = 0;

protected:
  /**
   * @brief Returns the EbsdLib reader for the file.
   * @return Reader pointer.
   */
  const std::shared_ptr<T>& getReader() const
  {
    return m_Reader;
  }

  /**
   * @brief Returns the DataStructure that receives the scans.
   * @return DataStructure reference.
   */
  DataStructure& getDataStructure() const
  {
    return m_DataStructure;
  }

  /**
   * @brief Returns the cancel flag.
   * @return Cancel flag reference.
   */
  const std::atomic_bool& getShouldCancel() const
  {
    return m_ShouldCancel;
  }

  /**
   * @brief Returns the message handler.
   * @return Message handler reference.
   */
  const IFilter::MessageHandler& getMessageHandler() const
  {
    return m_MessageHandler;
  }

  /**
   * @brief Returns the filter's input values.
   * @return Input values pointer.
   */
  const ReadH5DataInputValues* getInputValues() const
  {
    return m_InputValues;
  }

private:
  /**
   * @brief Reads the header of the first selected scan once. Later calls reuse it.
   * @return k_OemDestinationMismatch when no scan is selected, or k_FirstScanHeaderReadError when EbsdLib cannot read
   *         the header.
   */
  Result<> loadFirstScanHeader()
  {
    if(m_FirstScanHeader != nullptr)
    {
      return {};
    }
    if(m_InputValues->selected_scan_names.scan_names.empty())
    {
      return MakeErrorResult(ebsd_reader_utilities::k_OemDestinationMismatch, fmt::format("File '{}' has 0 selected scans. Select at least one scan and run preflight.", m_Reader->getFileName()));
    }
    auto first = T::New();
    first->setFileName(m_Reader->getFileName());
    first->setHDF5Path(m_InputValues->selected_scan_names.scan_names.front());
    first->setReadPatternData(m_InputValues->read_pattern_data);
    if(const int32 err = ebsd_reader_utilities::ReadOemHeader(*first); err < 0)
    {
      return MakeErrorResult(k_FirstScanHeaderReadError,
                             fmt::format("Could not read the header of the first selected scan '{}' in file '{}': {}", first->getHDF5Path(), first->getFileName(), first->getErrorMessage()));
    }
    m_FirstScanHeader = std::move(first);
    return {};
  }

  std::shared_ptr<T> m_Reader;
  std::shared_ptr<T> m_FirstScanHeader;
  DataStructure& m_DataStructure;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
  const ReadH5DataInputValues* m_InputValues;
};

} // namespace nx::core
