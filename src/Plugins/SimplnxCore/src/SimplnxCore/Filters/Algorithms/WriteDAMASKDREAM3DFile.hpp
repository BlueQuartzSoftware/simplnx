#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/Filter/IFilter.hpp"

#include <atomic>
#include <filesystem>

namespace nx::core
{
/**
 * @struct WriteDAMASKDREAM3DFileInputValues
 * @brief Contains the DAMASK DREAM3D export inputs.
 */
struct SIMPLNXCORE_EXPORT WriteDAMASKDREAM3DFileInputValues
{
  std::filesystem::path output_file;
  bool use_compression = true;
  int32 compression_level = 5;
  uint64 representation = 0;
  bool write_phase_names = false;
  float64 scale_to_meters = 1.0;
  DataPath image_geometry_path;
  DataPath cell_euler_angles_array_path;
  DataPath cell_phases_array_path;
  DataPath feature_ids_array_path;
  DataPath feature_euler_angles_array_path;
  DataPath feature_phases_array_path;
  DataPath phase_names_array_path;
};

/**
 * @class WriteDAMASKDREAM3DFile
 * @brief Writes a minimal DREAM3D file that uses the fixed names DAMASK expects.
 */
class SIMPLNXCORE_EXPORT WriteDAMASKDREAM3DFile
{
public:
  /**
   * @brief Constructs the algorithm.
   * @param dataStructure Contains the selected geometry and arrays.
   * @param messageHandler Receives progress messages.
   * @param shouldCancel Indicates that execution must stop.
   * @param inputValues Contains the export parameters.
   */
  WriteDAMASKDREAM3DFile(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, const WriteDAMASKDREAM3DFileInputValues* inputValues);

  ~WriteDAMASKDREAM3DFile() noexcept = default;

  WriteDAMASKDREAM3DFile(const WriteDAMASKDREAM3DFile&) = delete;
  WriteDAMASKDREAM3DFile(WriteDAMASKDREAM3DFile&&) noexcept = delete;
  WriteDAMASKDREAM3DFile& operator=(const WriteDAMASKDREAM3DFile&) = delete;
  WriteDAMASKDREAM3DFile& operator=(WriteDAMASKDREAM3DFile&&) noexcept = delete;

  /**
   * @brief Writes the DREAM3D file with the fixed names DAMASK expects.
   * @return Success, cancellation, or an export error.
   */
  Result<> operator()();

private:
  DataStructure& m_DataStructure;
  const WriteDAMASKDREAM3DFileInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};
} // namespace nx::core
