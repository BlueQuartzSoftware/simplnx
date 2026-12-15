#pragma once

#include "OrientationAnalysis/OrientationAnalysis_export.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"

#include <hdf5.h>

#include <cstdint>
#include <string>
#include <vector>

namespace grain_mapper_3d_utilities
{

namespace constants
{
const std::string k_LabDCTGroupName("LabDCT");
const std::string k_AbsorptionCTName("AbsorptionCT");
const std::string k_ProjectInfoName("ProjectInfo");
const std::string k_VersionName("Version");

const std::string k_ExtentName("Extent");
const std::string k_SpacingName("Spacing");
const std::string k_CenterName("Center");
const std::string k_VirtualShift("VirtualShift");

const std::string k_DataGroupName("Data");
const std::string k_CompletenessName("Completeness");
const std::string k_GrainIdName("GrainId");
const std::string k_MaskName("Mask");
const std::string k_PhaseIdName("PhaseId");
const std::string k_RodriguesName("Rodrigues");

const std::string k_EulerZXZName("EulerZXZ");
const std::string k_EulerZYZName("EulerZYZ");
const std::string k_QuaternionName("Quaternion");
const std::string k_IPF001Name("IPF001");
const std::string k_IPF010Name("IPF010");
const std::string k_IPF100Name("IPF100");

// ****************************************************************************
// Phase Constants
const std::string k_PhaseInfoName("PhaseInfo");
const std::string k_Name("Name");
const std::string k_SpaceGroupName("SpaceGroup");
const std::string k_UnitCellName("UnitCell");
const std::string k_UniversalHermannMauguinName("UniversalHermannMauguin");

} // namespace constants

/**
 * @brief Checks if a LabDCT dataset name identifies an IPF color dataset.
 * @param dataSetName Name of a dataset in the /LabDCT/Data group.
 * @return True if the name is IPF001, IPF010, or IPF100.
 */
inline bool IsIpfColorDataset(const std::string& dataSetName)
{
  return dataSetName == constants::k_IPF001Name || dataSetName == constants::k_IPF010Name || dataSetName == constants::k_IPF100Name;
}

/**
 * @brief
 */
class ORIENTATIONANALYSIS_EXPORT GrainMapperReader
{
public:
  explicit GrainMapperReader(std::string filePath, bool readDctData, bool readAbsorptionData);
  ~GrainMapperReader();

  GrainMapperReader(const GrainMapperReader&) = default;
  GrainMapperReader(GrainMapperReader&&) noexcept = default;
  GrainMapperReader& operator=(const GrainMapperReader&) = default;
  GrainMapperReader& operator=(GrainMapperReader&&) noexcept = default;

  struct GrainMapperPhaseType
  {
    std::string name;
    int32_t space_group{};
    std::vector<double> unit_cell; //  ABC, Alpha, Beta, Gamma
    std::string universal_hermann_mauguin;
    int32_t phase_index{};
  };

  nx::core::Result<> readHeaderOnly();

  std::vector<size_t> getLabDCTDimensions() const;
  std::vector<float> getLabDCTSpacing() const;
  std::vector<float> getLabDCTOrigin() const;

  std::vector<size_t> getAbsorptionCTDimensions() const;
  std::vector<float> getAbsorptionCTSpacing() const;
  std::vector<float> getAbsorptionCTOrigin() const;

  nx::core::Result<> readLabDCTHeader(hid_t fileId);
  nx::core::Result<> readAbsorptionHeader(hid_t fileId);

  std::vector<std::string> getDctDatasetNames() const;
  std::map<std::string, nx::core::DataType> getNameToDataTypeMap() const;
  static std::map<std::string, size_t> GetNameToCompDimMap();
  std::vector<GrainMapperPhaseType> getPhaseVector() const;
  /**
   * @brief Gets the detailed UnitCell error after readPhaseInfo returns -38609.
   * @return File, phase, value count, and corrective action for the failed read.
   */
  const std::string& getErrorMessage() const;
  herr_t readPhaseInfo(hid_t parentId);
  herr_t findAvailableDctDatasets(hid_t parentId);

  /* These methods are here for compatibility with the Ebsd Readers from EbsdLib */
  int getNumColumns() const;
  int getNumRows() const;
  float getXStep() const;
  float getYStep() const;

private:
  // The header read already holds hdf5::support::ApiLock() when it calls these helpers.
  herr_t readPhaseInfoLocked(hid_t parentId);
  herr_t findAvailableDctDatasetsLocked(hid_t labDctGid);

  bool m_ReadDctData = false;
  bool m_ReadAbsorptionData = false;

  std::string m_ErrorMessage;
  std::string m_FileName;
  std::string m_HDF5Path;
  std::string m_OINAVersion;

  std::vector<size_t> m_LabDctDimensions;
  std::vector<double> m_LabDctSpacing = {1.0, 1.0, 1.0};
  std::vector<double> m_LabDctOrigin = {0.0, 0.0, 0.0};

  std::vector<size_t> m_AbsorptionCTDimensions;
  std::vector<double> m_AbsorptionCTSpacing = {1.0, 1.0, 1.0};
  std::vector<double> m_AbsorptionCTOrigin = {0.0, 0.0, 0.0};

  std::vector<std::string> m_AvailableDCTDatasets;
  std::vector<GrainMapperPhaseType> m_PhaseInfos;

  std::map<std::string, nx::core::DataType> m_NameToDataTypeMap;
};

/**
 * @brief Rejects phases with space groups outside 1 to 230 or without a Laue mapping.
 * @param phases Phase metadata read from the file.
 * @param filePath Input file path included in the error message.
 * @return Error -67600 for the first invalid phase, or success.
 */
ORIENTATIONANALYSIS_EXPORT nx::core::Result<> ValidateSpaceGroups(const std::vector<GrainMapperReader::GrainMapperPhaseType>& phases, const std::string& filePath);

}; // namespace grain_mapper_3d_utilities
