#include "ConvertHexGridToSquareGrid.hpp"

#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"

#include "simplnx/Common/AtomicFile.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Utilities/FilePathGenerator.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <EbsdLib/IO/TSL/AngConstants.h>
#include <EbsdLib/IO/TSL/AngReader.h>
#include <cmath>

#include "simplnx/Utilities/ProgressEstimator.hpp"

#include <fstream>
#include <sstream>

using namespace nx::core;

namespace
{
constexpr ChoicesParameter::ValueType k_ToScalarVector = 0;
constexpr ChoicesParameter::ValueType k_ToVectorScalar = 1;

class Converter
{
public:
  Converter(const std::atomic_bool& shouldCancel, const fs::path& outputDirPath, const std::string& outputFilePrefix, const std::vector<float32>& spacingXY)
  : m_ShouldCancel(shouldCancel)
  , m_OutputPath(outputDirPath)
  , m_FilePrefix(outputFilePrefix)
  , m_SqrXStep(spacingXY.at(0))
  , m_SqrYStep(spacingXY.at(1))
  {
  }

  ~Converter() noexcept = default;

  Converter(const Converter&) = delete;            // Copy Constructor Default Implemented
  Converter(Converter&&) = delete;                 // Move Constructor Not Implemented
  Converter& operator=(const Converter&) = delete; // Copy Assignment Not Implemented
  Converter& operator=(Converter&&) = delete;      // Move Assignment Not Implemented

  Result<> operator()(const fs::path& inputPath)
  {
    const fs::path finalOutput = fs::absolute(m_OutputPath) / (m_FilePrefix + inputPath.filename().string());
    if(auto result = ebsd_reader_utilities::ValidateHexOutputPath(inputPath, finalOutput); result.invalid())
    {
      return result;
    }
    // Write the Manufacturer of the OIM file here
    // This list will grow to be the number of EBSD file formats we support
    if(ConvertHexGridToSquareGrid::IsAngFile(inputPath))
    {
      ebsdlib::AngReader reader;
      reader.setFileName(inputPath.string());
      reader.setReadHexGrid(true);
      int32 err = reader.readFile();
      if(err < 0 && err != -600)
      {
        m_Valid = false;
        return MakeErrorResult(reader.getErrorCode(), reader.getErrorMessage());
      }
      if(err == -600)
      {
        m_Valid = false;
        return MakeWarningVoidResult(reader.getErrorCode(), reader.getErrorMessage());
      }
      if(reader.getGrid().starts_with(ebsdlib::Ang::SquareGrid))
      {
        m_Valid = false;
        return MakeErrorResult(-55000, fmt::format("Ang file is already a square grid: {}", inputPath.string()));
      }

      std::string origHeader = reader.getOriginalHeader();
      if(origHeader.empty())
      {
        m_Valid = false;
        return MakeErrorResult(-55001, fmt::format("Header for input hex grid file was empty: {}", inputPath.string()));
      }

      std::istringstream headerStream(origHeader, std::ios_base::in | std::ios_base::binary);
      m_AtomicFiles.push_back(AtomicFile::Create(finalOutput));
      if(m_AtomicFiles[m_Index].invalid())
      {
        return ConvertResult(std::move(m_AtomicFiles[m_Index]));
      }
      fs::path outPath = m_AtomicFiles[m_Index].value().tempFilePath();

      // Ensure the output path exists by creating it if necessary
      if(!fs::exists(m_OutputPath))
      {
        if(m_AtomicFiles[m_Index].invalid())
        {
          m_Valid = false;
          return ConvertResult(std::move(m_AtomicFiles[m_Index]));
        }
      }

      std::ofstream outFile(outPath, std::ios_base::out | std::ios_base::binary);
      if(!fs::exists(outPath))
      {
        m_Valid = false;
        return MakeErrorResult(-77750, fmt::format("The parent path was not created and does not exist: {}", outPath.string()));
      }

      if(!outFile.is_open())
      {
        m_Valid = false;
        return MakeErrorResult(-200, fmt::format("Ang square output file could not be opened for writing: {}", outPath.string()));
      }

      m_HeaderIsComplete = false;

      float32 hexXStep = reader.getXStep();
      float32 hexYStep = reader.getYStep();
      int32 hexNumColsOdd = reader.getNumOddCols();
      int32 hexNumColsEven = reader.getNumEvenCols();
      int32 hexNumRows = reader.getNumRows();
      m_SqrNumCols = static_cast<int32>((static_cast<float32>(hexNumColsOdd) * hexXStep) / m_SqrXStep);
      m_SqrNumRows = static_cast<int32>((static_cast<float32>(hexNumRows) * hexYStep) / m_SqrYStep);

      // Get the hex grid data from the input file
      float32* phi1Ptr = reader.getPhi1Pointer();
      float32* phiPtr = reader.getPhiPointer();
      float32* phi2Ptr = reader.getPhi2Pointer();
      float32* ciPtr = reader.getConfidenceIndexPointer();
      float32* iqPtr = reader.getImageQualityPointer();
      float32* semSigPtr = reader.getSEMSignalPointer();
      float32* fitPtr = reader.getFitPointer();
      int32* phasePtr = reader.getPhaseDataPointer();

      // Loop on the header part of the file and modify the header while writing to the output file
      // the updated information
      while(!headerStream.eof())
      {
        std::string buf;
        std::getline(headerStream, buf);
        if(buf.empty())
        {
          continue;
        }
        std::string line = modifyAngHeaderLine(buf);
        if(!m_HeaderIsComplete)
        {
          outFile << line << "\n";
        }
      }

      // Reusable variables for the loop
      int32 hexGridIndex = 0;
      int32 hexGridIndex1 = 0;
      int32 hexGridIndex2 = 0;
      float32 xHex1 = NAN;
      float32 xHex2 = NAN;

      // Now loop on every cell in the replacement square grid
      for(int32 j = 0; j < m_SqrNumRows; j++)
      {
        if(m_ShouldCancel)
        {
          m_Valid = false;
          return {};
        }
        for(int32 i = 0; i < m_SqrNumCols; i++)
        {
          // Calculate the center point of the current Square grid cell
          float32 xSqr = static_cast<float32>(i) * m_SqrXStep;
          float32 ySqr = static_cast<float32>(j) * m_SqrYStep;

          // Calculate hex grid rows that will be used to for the conversion for this square grid point
          int32 hexRowIndex1 = static_cast<int32>(ySqr / hexYStep);
          float32 yHex1 = static_cast<float32>(hexRowIndex1) * hexYStep;

          int32 hexRowIndex2 = hexRowIndex1 + 1;
          float32 yHex2 = static_cast<float32>(hexRowIndex2) * hexYStep;

          // If we are on an even row
          if(hexRowIndex1 % 2 == 0)
          {
            int32 hexGridColIndex1 = static_cast<int32>(xSqr / (hexXStep));                                                  // Compute the hex column index that the square grid coord falls into
            xHex1 = static_cast<float32>(hexGridColIndex1) * hexXStep;                                                       // Compute the X Hex Grid coordinate
            hexGridIndex1 = ((hexRowIndex1 / 2) * hexNumColsEven) + ((hexRowIndex1 / 2) * hexNumColsOdd) + hexGridColIndex1; // Compute the index into hex grid data

            int32 hexGridColIndex2 = static_cast<int32>((xSqr - (hexXStep / 2.0)) / (hexXStep));
            xHex2 = static_cast<float32>(static_cast<float32>(hexGridColIndex2) * hexXStep + (hexXStep / 2.0));
            hexGridIndex2 = ((hexRowIndex1 / 2) * hexNumColsEven) + (((hexRowIndex1 / 2) + 1) * hexNumColsOdd) + hexGridColIndex2;
          }
          else // If we are on an odd row
          {
            int32 hexGridColIndex1 = static_cast<int32>((xSqr - (hexXStep / 2.0)) / (hexXStep));
            xHex1 = static_cast<float32>(static_cast<float32>(hexGridColIndex1) * hexXStep + (hexXStep / 2.0));
            hexGridIndex1 = ((hexRowIndex1 / 2) * hexNumColsEven) + (((hexRowIndex1 / 2) + 1) * hexNumColsOdd) + hexGridColIndex1;

            int32 hexGridColIndex2 = static_cast<int32>(xSqr / hexXStep);
            xHex2 = static_cast<float32>(hexGridColIndex2) * hexXStep;
            hexGridIndex2 = (((hexRowIndex1 / 2) + 1) * hexNumColsEven) + (((hexRowIndex1 / 2) + 1) * hexNumColsOdd) + hexGridColIndex2;
          }

          // Compute the distance from the square grid coordinate to the hex grid coordinate.
          float32 dist1 = ((xSqr - xHex1) * (xSqr - xHex1)) + ((ySqr - yHex1) * (ySqr - yHex1));
          float32 dist2 = ((xSqr - xHex2) * (xSqr - xHex2)) + ((ySqr - yHex2) * (ySqr - yHex2));
          // Select the closest hex grid point.
          if(dist1 <= dist2 || hexRowIndex1 == (hexNumRows - 1))
          {
            hexGridIndex = hexGridIndex1;
          }
          else
          {
            hexGridIndex = hexGridIndex2;
          }

          // Write to the output file
          outFile << "  " << phi1Ptr[hexGridIndex] << "	" << phiPtr[hexGridIndex] << "	" << phi2Ptr[hexGridIndex] << "	" << xSqr << "	" << ySqr << "	" << iqPtr[hexGridIndex] << "	"
                  << ciPtr[hexGridIndex] << "	" << phasePtr[hexGridIndex] << "	" << semSigPtr[hexGridIndex] << "	" << fitPtr[hexGridIndex] << "  "
                  << "\n";
        }
      }

      m_Index++;
    }

    return {};
  }

  Result<> commitAllFiles()
  {
    if(m_Valid)
    {
      for(auto& atomicFile : m_AtomicFiles)
      {
        if(m_ShouldCancel)
        {
          return MakeErrorResult(-1, "Filter cancelled");
        }
        Result<> commitResult = atomicFile.value().commit();
        if(commitResult.invalid())
        {
          return commitResult;
        }
      }
    }
    else
    {
      return MakeErrorResult(-77751, "The files were invalidated during execution, and this point should not be reached without an error result. If this is the sole error please make a bug report by "
                                     "checking the repository at the bottom of this filters documentation!");
    }
    return {};
  }

private:
  const std::atomic_bool& m_ShouldCancel;
  const fs::path& m_OutputPath;
  const std::string& m_FilePrefix;
  std::vector<Result<AtomicFile>> m_AtomicFiles;
  usize m_Index = 0;
  bool m_Valid = true;

  const float32 m_SqrXStep;
  const float32 m_SqrYStep;
  int32 m_SqrNumCols = 0;
  int32 m_SqrNumRows = 0;
  bool m_HeaderIsComplete = false;

  // -----------------------------------------------------------------------------
  std::string modifyAngHeaderLine(std::string& buf)
  {
    std::string line;
    if(buf.at(0) != '#')
    {
      line = buf;
      m_HeaderIsComplete = true;
      return line;
    }
    if(buf.at(0) == '#' && buf.size() == 1)
    {
      line = buf;
      return line;
    }
    // Start at the first character and walk until you find another non-space character
    usize i = 1;
    while(i < buf.size() && buf.at(i) == ' ')
    {
      ++i;
    }
    usize wordStart = i;
    while(i < buf.size())
    {
      if(buf.at(i) == 45 || buf.at(i) == 95 || (buf.at(i) >= 65 && buf.at(i) <= 90) || (buf.at(i) >= 97 && buf.at(i) <= 122))
      {
        ++i;
      } // "-" or "_" character
      else
      {
        break;
      }
    }

    std::string word(buf.substr(wordStart));

    if(word.empty())
    {
      line = buf;
      return line;
    }

    if(string_utilities::Contains(buf, ebsdlib::Ang::HexGrid))
    {
      line = string_utilities::Replace(buf, ebsdlib::Ang::HexGrid, ebsdlib::Ang::SquareGrid);
    }
    else if(string_utilities::Contains(buf, ebsdlib::Ang::XStep))
    {
      line = "# " + ebsdlib::Ang::XStep + ": " + string_utilities::Number(m_SqrXStep);
    }
    else if(string_utilities::Contains(buf, ebsdlib::Ang::YStep))
    {
      line = "# " + ebsdlib::Ang::YStep + ": " + string_utilities::Number(m_SqrYStep);
    }
    else if(string_utilities::Contains(buf, ebsdlib::Ang::NColsOdd))
    {
      line = "# " + ebsdlib::Ang::NColsOdd + ": " + string_utilities::Number(m_SqrNumCols);
    }
    else if(string_utilities::Contains(buf, ebsdlib::Ang::NColsEven))
    {
      line = "# " + ebsdlib::Ang::NColsEven + ": " + string_utilities::Number(m_SqrNumCols);
    }
    else if(string_utilities::Contains(buf, ebsdlib::Ang::NRows))
    {
      line = "# " + ebsdlib::Ang::NRows + ": " + string_utilities::Number(m_SqrNumRows);
    }
    else
    {
      line = buf;
    }

    return line;
  }
};
} // namespace

// -----------------------------------------------------------------------------
bool ConvertHexGridToSquareGrid::IsAngFile(const fs::path& inputPath)
{
  return ebsd_reader_utilities::NormalizedExtension(inputPath) == ("." + ebsdlib::Ang::FileExt);
}

// -----------------------------------------------------------------------------
ConvertHexGridToSquareGrid::ConvertHexGridToSquareGrid(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                       ConvertHexGridToSquareGridInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& ConvertHexGridToSquareGrid::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ConvertHexGridToSquareGrid::operator()()
{
  if(!m_InputValues->multi_file)
  {
    auto converter = ::Converter(getCancel(), m_InputValues->output_path, m_InputValues->output_file_prefix, m_InputValues->xy_spacing);
    auto result = converter(m_InputValues->input_path);
    if(result.invalid())
    {
      return result;
    }
    return converter.commitAllFiles();
  }

  // Now generate all the file names the user is asking for and populate the table
  std::vector<std::string> fileList =
      file_path_generator::GenerateFileList(m_InputValues->input_file_list_info.start_index, m_InputValues->input_file_list_info.end_index, m_InputValues->input_file_list_info.increment_index,
                                            m_InputValues->input_file_list_info.ordering, m_InputValues->input_path.string(), m_InputValues->input_file_list_info.file_prefix,
                                            m_InputValues->input_file_list_info.file_suffix, m_InputValues->input_file_list_info.file_extension, m_InputValues->input_file_list_info.padding_digits);

  /* There is a frailness about the z index and the file list. The programmer
   * using this code MUST ensure that the list of files that is sent into this
   * class is in the appropriate order to match up with the z index (slice index)
   * otherwise the import will have subtle errors. The programmer is urged NOT to
   * simply gather a list from the file system as those lists are sorted in such
   * a way that if the number of digits appearing in the filename are NOT the same
   * then the list will be wrong, ie, this example:
   *
   * slice_1.ang
   * slice_2.ang
   * ....
   * slice_10.ang
   *
   * Most, if not ALL C++ libraries when asked for that list will return the list
   * sorted like the following:
   *
   * slice_1.ang
   * slice_10.ang
   * slice_2.ang
   *
   * which is going to cause problems because the data is going to be placed
   * into the HDF5 file at the wrong index. YOU HAVE BEEN WARNED.
   */
  // Loop on Each EBSD File
  const auto totalFiles = static_cast<usize>(m_InputValues->input_file_list_info.end_index - m_InputValues->input_file_list_info.start_index);
  ProgressEstimator progressEstimator;
  int64 z = m_InputValues->input_file_list_info.start_index;

  auto result = Result<>{};
  ::Converter converter(getCancel(), m_InputValues->output_path, m_InputValues->output_file_prefix, m_InputValues->xy_spacing);
  for(const auto& filepath : fileList)
  {
    m_MessageHandler.sendInfoMessage(fmt::format("Now Processing: {}", filepath));

    result = MergeResults(converter(filepath), result);
    if(result.invalid())
    {
      return result;
    }

    {
      z++;
      const auto convertedFiles = static_cast<usize>(z - m_InputValues->input_file_list_info.start_index);
      m_MessageHandler.sendProgressCount("Converting files", convertedFiles, totalFiles, progressEstimator.estimate(convertedFiles, totalFiles));
    }

    if(getCancel())
    {
      result = MergeResults(MakeErrorResult(-00010, "Run Terminated Early"), result);
      return result;
    }
  }

  m_MessageHandler.sendMessage(IFilter::Message::Type::Info, "Saving converted files");
  result = MergeResults(converter.commitAllFiles(), result);

  return result;
}
