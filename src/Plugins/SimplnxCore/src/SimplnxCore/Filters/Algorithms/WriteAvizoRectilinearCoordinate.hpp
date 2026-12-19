#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"
#include "SimplnxCore/utils/AvizoWriter.hpp"

namespace nx::core
{
/**
 * @class WriteAvizoRectilinearCoordinate
 * @brief Writes Avizo Feature IDs and explicit rectilinear axis coordinates.
 *
 * Feature IDs use 65,536-value source buffers. Binary output buffers one
 * axis at a time and identifies the native byte order in the header.
 * ASCII Feature IDs insert a newline after 21 values.
 *
 * The writer checks source reads and each output operation. A failure stops
 * later reads and returns an error. The writer checks for cancellation while
 * processing Feature IDs and cell centers. The filter rejects publication after cancellation.
 */
class SIMPLNXCORE_EXPORT WriteAvizoRectilinearCoordinate : public AvizoWriter
{
public:
  /**
   * @brief Initializes the rectilinear Avizo writer.
   * @param dataStructure Contains the ImageGeom and Feature IDs.
   * @param mesgHandler Preserves the common writer constructor signature.
   * @param shouldCancel Signals cancellation between Feature ID chunks.
   * @param inputValues Selects path, encoding, geometry, Feature IDs, and units.
   * @pre All arguments outlive this writer.
   */
  WriteAvizoRectilinearCoordinate(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, AvizoWriterInputValues* inputValues);
  /**
   * @brief Destroys the rectilinear Avizo writer.
   */
  ~WriteAvizoRectilinearCoordinate() noexcept override;

  WriteAvizoRectilinearCoordinate(const WriteAvizoRectilinearCoordinate&) = delete;
  WriteAvizoRectilinearCoordinate(WriteAvizoRectilinearCoordinate&&) noexcept = delete;
  WriteAvizoRectilinearCoordinate& operator=(const WriteAvizoRectilinearCoordinate&) = delete;
  WriteAvizoRectilinearCoordinate& operator=(WriteAvizoRectilinearCoordinate&&) noexcept = delete;

  /**
   * @brief Creates the output path and writes the Avizo file.
   * @return Directory, source-read, output, or close status from AvizoWriter.
   */
  Result<> operator()();

protected:
  /**
   * @brief Writes the rectilinear Avizo header.
   * @param outputFile Open binary-mode output stream.
   * @return Error if a header output operation fails.
   * @pre outputFile is not null.
   */
  Result<> generateHeader(FILE* outputFile) const override;

  /**
   * @brief Writes Feature IDs followed by the X, Y and Z cell centers.
   * Binary coordinates form one contiguous float32 block. ASCII uses one line per axis.
   * @param outputFile Open binary-mode output stream.
   * @return Source warnings and any read or output error. Cancellation ends the current output.
   * @pre outputFile is not null.
   */
  Result<> writeData(FILE* outputFile) const override;
};

} // namespace nx::core
