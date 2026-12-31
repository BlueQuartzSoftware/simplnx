#include "WriteVtkStructuredPoints.hpp"

#include "simplnx/Utilities/StringUtilities.hpp"

#include "SimplnxCore/utils/VtkUtilities.hpp"

#include "simplnx/Common/Bit.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/OStreamUtilities.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
constexpr usize k_AsciiChunkValues = 65536;
constexpr int32 k_ReadChunkError = -2090;
constexpr int32 k_WriteError = -66671;

/**
 * @brief Converts output-stream state to a diagnostic Result.
 * @param outputStream Provides current stream state.
 * @param outputPath Identifies the destination file.
 * @param arrayPath Identifies the current source array.
 * @return Success for a good stream, or a write error.
 */
Result<> CheckOutputStream(const std::ofstream& outputStream, const fs::path& outputPath, const DataPath& arrayPath)
{
  if(outputStream.good())
  {
    return {};
  }

  return MakeErrorResult(
      k_WriteError, fmt::format("Failed to write data array '{}' to VTK file '{}'. Check that the destination has sufficient free space and is writable.", arrayPath.toString(), outputPath.string()));
}

/**
 * @brief Writes a legacy VTK SCALARS preamble.
 * @tparam T Specifies the array scalar type.
 * @param outputStream Receives the preamble.
 * @param dataArray Provides name and component count.
 * @param outputPath Identifies the destination file.
 * @param arrayPath Identifies the source array for diagnostics.
 * @return Stream write result.
 */
template <typename T>
Result<> WriteArrayPreamble(std::ofstream& outputStream, const DataArray<T>& dataArray, const fs::path& outputPath, const DataPath& arrayPath)
{
  const std::string name = string_utilities::Replace(dataArray.getName(), " ", "_");
  outputStream << "SCALARS " << name << " " << ConvertDataTypeToVtkDataType<T>() << " " << dataArray.getNumberOfComponents() << "\n";
  outputStream << "LOOKUP_TABLE default\n";
  return CheckOutputStream(outputStream, outputPath, arrayPath);
}

/**
 * @brief Writes the values of one array as big-endian binary, followed by a newline.
 * @param outputStream Receives binary values.
 * @param dataArray Provides source values.
 * @param outputPath Identifies the destination file.
 * @param arrayPath Identifies the source array for diagnostics.
 * @param shouldCancel Stops before later pages when true.
 * @return Source-read, stream-write, or cancellation error, or success after completion.
 */
Result<> WriteBinaryValues(std::ofstream& outputStream, const IDataArray& dataArray, const fs::path& outputPath, const DataPath& arrayPath, const std::atomic_bool& shouldCancel)
{
  // Legacy VTK stores binary values in big-endian byte order.
  auto writeResult = o_stream_utilities::WriteBinaryArray(outputStream, dataArray, shouldCancel, endian::native == endian::little);
  if(writeResult.invalid())
  {
    // Keep the read or write error and say which array and file it concerns.
    return MergeResults(std::move(writeResult), MakeErrorResult(k_WriteError, fmt::format("Failed to write data array '{}' to VTK file '{}'.", arrayPath.toString(), outputPath.string())));
  }
  if(shouldCancel)
  {
    return MakeErrorResult(-1, "Filter cancelled");
  }

  outputStream << '\n';
  return CheckOutputStream(outputStream, outputPath, arrayPath);
}

/**
 * @brief Reads one source chunk and adds array context to read errors.
 * @tparam T Specifies the scalar type.
 * @param dataStore Provides source values.
 * @param offset Specifies the first source value.
 * @param chunk Receives contiguous values.
 * @param arrayPath Identifies the source array for diagnostics.
 * @return Source bulk-read result with array context.
 */
template <typename T>
Result<> ReadChunk(const AbstractDataStore<T>& dataStore, usize offset, nonstd::span<T> chunk, const DataPath& arrayPath)
{
  auto readResult = dataStore.copyIntoBuffer(offset, chunk);
  if(readResult.valid())
  {
    return {};
  }

  const std::string reason = readResult.errors().empty() ? "unknown error" : readResult.errors()[0].message;
  return MakeErrorResult(k_ReadChunkError,
                         fmt::format("Failed to read values [{}, {}) from data array '{}' while writing the VTK file: {}", offset, offset + chunk.size(), arrayPath.toString(), reason));
}

/**
 * @brief Formats one ASCII value range with ten values per line.
 * @tparam T Specifies the scalar type.
 * @param outputStream Receives formatted values.
 * @param values Provides contiguous values.
 * @param count Specifies values to format.
 * @param currentItemCount Preserves line position across chunks.
 */
template <typename T>
void WriteAsciiValues(std::ofstream& outputStream, const T* values, usize count, usize& currentItemCount)
{
  constexpr usize k_ElementsPerLine = 10;
  for(usize index = 0; index < count; index++)
  {
    if constexpr(std::is_same_v<T, int8> || std::is_same_v<T, uint8>)
    {
      outputStream << static_cast<int32>(values[index]);
    }
    else if constexpr(std::is_floating_point_v<T>)
    {
      outputStream << fmt::format("{}", values[index]);
    }
    else
    {
      outputStream << values[index];
    }

    if(currentItemCount < k_ElementsPerLine - 1)
    {
      outputStream << ' ';
      currentItemCount++;
    }
    else
    {
      outputStream << '\n';
      currentItemCount = 0;
    }
  }
}

/**
 * @brief Writes resident ASCII values through a direct pointer.
 * @tparam T Specifies the scalar type.
 * @param outputStream Receives formatted values.
 * @param dataStore Provides resident values.
 * @param outputPath Identifies the destination file.
 * @param arrayPath Identifies the source array for diagnostics.
 * @param shouldCancel Stops before later chunks when true.
 * @return Stream-write or cancellation error, or success after completion.
 */
template <typename T>
Result<> WriteAsciiDirect(std::ofstream& outputStream, const DataStore<T>& dataStore, const fs::path& outputPath, const DataPath& arrayPath, const std::atomic_bool& shouldCancel)
{
  const usize totalValues = dataStore.getSize();
  constexpr usize k_ChunkCapacity = k_AsciiChunkValues;
  const T* sourcePtr = dataStore.data();
  usize currentItemCount = 0;

  for(usize offset = 0; offset < totalValues; offset += k_ChunkCapacity)
  {
    if(shouldCancel)
    {
      return MakeErrorResult(-1, "Filter cancelled");
    }

    const usize count = std::min(k_ChunkCapacity, totalValues - offset);
    WriteAsciiValues(outputStream, sourcePtr + offset, count, currentItemCount);
    auto writeResult = CheckOutputStream(outputStream, outputPath, arrayPath);
    if(writeResult.invalid())
    {
      return writeResult;
    }
  }

  outputStream << '\n';
  return CheckOutputStream(outputStream, outputPath, arrayPath);
}

/**
 * @brief Writes ASCII values through bounded source reads.
 * @tparam T Specifies the scalar type.
 * @param outputStream Receives formatted values.
 * @param dataStore Provides source values.
 * @param outputPath Identifies the destination file.
 * @param arrayPath Identifies the source array for diagnostics.
 * @param shouldCancel Stops before later chunks when true.
 * @return Source-read, stream-write, or cancellation error, or success after completion.
 */
template <typename T>
Result<> WriteAsciiBulk(std::ofstream& outputStream, const AbstractDataStore<T>& dataStore, const fs::path& outputPath, const DataPath& arrayPath, const std::atomic_bool& shouldCancel)
{
  const usize totalValues = dataStore.getSize();
  constexpr usize k_ChunkCapacity = k_AsciiChunkValues;
  auto chunkBuffer = std::make_unique<T[]>(k_ChunkCapacity);
  usize currentItemCount = 0;

  for(usize offset = 0; offset < totalValues; offset += k_ChunkCapacity)
  {
    if(shouldCancel)
    {
      return MakeErrorResult(-1, "Filter cancelled");
    }

    const usize count = std::min(k_ChunkCapacity, totalValues - offset);
    auto readResult = ReadChunk(dataStore, offset, nonstd::span<T>(chunkBuffer.get(), count), arrayPath);
    if(readResult.invalid())
    {
      return readResult;
    }

    WriteAsciiValues(outputStream, chunkBuffer.get(), count, currentItemCount);
    auto writeResult = CheckOutputStream(outputStream, outputPath, arrayPath);
    if(writeResult.invalid())
    {
      return writeResult;
    }
  }

  outputStream << '\n';
  return CheckOutputStream(outputStream, outputPath, arrayPath);
}

/**
 * @struct WriteVtkDataDirectFunctor
 * @brief Selects direct or bounded writing for one runtime array type.
 */
struct WriteVtkDataDirectFunctor
{
  /**
   * @brief Writes one typed array after its VTK preamble.
   * @tparam T Specifies the array scalar type.
   * @param outputStream Receives the array.
   * @param iDataArray Provides source values.
   * @param binary Selects binary or ASCII output.
   * @param outputPath Identifies the destination file.
   * @param arrayPath Identifies the source array.
   * @param shouldCancel Stops before later chunks when true.
   * @return Source-read, stream-write, or cancellation error, or success after completion.
   */
  template <typename T>
  Result<> operator()(std::ofstream& outputStream, IDataArray& iDataArray, bool binary, const fs::path& outputPath, const DataPath& arrayPath, const std::atomic_bool& shouldCancel) const
  {
    auto& dataArray = dynamic_cast<DataArray<T>&>(iDataArray);
    auto preambleResult = WriteArrayPreamble(outputStream, dataArray, outputPath, arrayPath);
    if(preambleResult.invalid())
    {
      return preambleResult;
    }

    if(binary)
    {
      return WriteBinaryValues(outputStream, dataArray, outputPath, arrayPath, shouldCancel);
    }

    const auto& dataStore = dataArray.getDataStoreRef();
    const auto* directStorePtr = dynamic_cast<const DataStore<T>*>(&dataStore);
    if(directStorePtr == nullptr)
    {
      return WriteAsciiBulk(outputStream, dataStore, outputPath, arrayPath, shouldCancel);
    }

    return WriteAsciiDirect(outputStream, *directStorePtr, outputPath, arrayPath, shouldCancel);
  }
};

/**
 * @struct WriteVtkDataScanlineFunctor
 * @brief Writes one runtime array type through bounded source reads.
 */
struct WriteVtkDataScanlineFunctor
{
  /**
   * @brief Writes one typed array after its VTK preamble.
   * @tparam T Specifies the array scalar type.
   * @param outputStream Receives the array.
   * @param iDataArray Provides source values.
   * @param binary Selects binary or ASCII output.
   * @param outputPath Identifies the destination file.
   * @param arrayPath Identifies the source array.
   * @param shouldCancel Stops before later chunks when true.
   * @return Source-read, stream-write, or cancellation error, or success after completion.
   */
  template <typename T>
  Result<> operator()(std::ofstream& outputStream, IDataArray& iDataArray, bool binary, const fs::path& outputPath, const DataPath& arrayPath, const std::atomic_bool& shouldCancel) const
  {
    auto& dataArray = dynamic_cast<DataArray<T>&>(iDataArray);
    auto preambleResult = WriteArrayPreamble(outputStream, dataArray, outputPath, arrayPath);
    if(preambleResult.invalid())
    {
      return preambleResult;
    }

    if(binary)
    {
      return WriteBinaryValues(outputStream, dataArray, outputPath, arrayPath, shouldCancel);
    }

    return WriteAsciiBulk(outputStream, dataArray.getDataStoreRef(), outputPath, arrayPath, shouldCancel);
  }
};

/**
 * @class WriteVtkDataDirect
 * @brief Adapts one array to direct storage dispatch.
 */
class WriteVtkDataDirect
{
public:
  /**
   * @brief Creates one borrowed array writer.
   * @param outputStream Receives the array.
   * @param dataArray Provides source values.
   * @param binary Selects binary or ASCII output.
   * @param outputPath Identifies the destination file.
   * @param arrayPath Identifies the source array.
   * @param shouldCancel Stops before later chunks when true.
   */
  WriteVtkDataDirect(std::ofstream& outputStream, IDataArray& dataArray, bool binary, const fs::path& outputPath, const DataPath& arrayPath, const std::atomic_bool& shouldCancel)
  : m_OutputStream(outputStream)
  , m_DataArray(dataArray)
  , m_Binary(binary)
  , m_OutputPath(outputPath)
  , m_ArrayPath(arrayPath)
  , m_ShouldCancel(shouldCancel)
  {
  }

  /**
   * @brief Dispatches the source scalar type.
   * @return Source-read, stream-write, or cancellation error, or success after completion.
   */
  Result<> operator()()
  {
    return ExecuteDataFunctionNoBool(WriteVtkDataDirectFunctor{}, m_DataArray.getDataType(), m_OutputStream, m_DataArray, m_Binary, m_OutputPath, m_ArrayPath, m_ShouldCancel);
  }

private:
  std::ofstream& m_OutputStream;
  IDataArray& m_DataArray;
  bool m_Binary = false;
  const fs::path& m_OutputPath;
  const DataPath& m_ArrayPath;
  const std::atomic_bool& m_ShouldCancel;
};

/**
 * @class WriteVtkDataScanline
 * @brief Adapts one array to bounded storage dispatch.
 */
class WriteVtkDataScanline
{
public:
  /**
   * @brief Creates one borrowed array writer.
   * @param outputStream Receives the array.
   * @param dataArray Provides source values.
   * @param binary Selects binary or ASCII output.
   * @param outputPath Identifies the destination file.
   * @param arrayPath Identifies the source array.
   * @param shouldCancel Stops before later chunks when true.
   */
  WriteVtkDataScanline(std::ofstream& outputStream, IDataArray& dataArray, bool binary, const fs::path& outputPath, const DataPath& arrayPath, const std::atomic_bool& shouldCancel)
  : m_OutputStream(outputStream)
  , m_DataArray(dataArray)
  , m_Binary(binary)
  , m_OutputPath(outputPath)
  , m_ArrayPath(arrayPath)
  , m_ShouldCancel(shouldCancel)
  {
  }

  /**
   * @brief Dispatches the source scalar type.
   * @return Source-read, stream-write, or cancellation error, or success after completion.
   */
  Result<> operator()()
  {
    return ExecuteDataFunctionNoBool(WriteVtkDataScanlineFunctor{}, m_DataArray.getDataType(), m_OutputStream, m_DataArray, m_Binary, m_OutputPath, m_ArrayPath, m_ShouldCancel);
  }

private:
  std::ofstream& m_OutputStream;
  IDataArray& m_DataArray;
  bool m_Binary = false;
  const fs::path& m_OutputPath;
  const DataPath& m_ArrayPath;
  const std::atomic_bool& m_ShouldCancel;
};
} // namespace

WriteVtkStructuredPoints::WriteVtkStructuredPoints(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                   WriteVtkStructuredPointsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& WriteVtkStructuredPoints::getCancel()
{
  return m_ShouldCancel;
}

Result<> WriteVtkStructuredPoints::operator()()
{
  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const FloatVec3Type spacing = imageGeom.getSpacing();
  const FloatVec3Type origin = imageGeom.getOrigin();

  const fs::path vtkOutPath = m_InputValues->output_file;
  std::ofstream outStrm(vtkOutPath.string(), std::ios_base::out | std::ios_base::binary | std::ios_base::trunc);
  if(!outStrm.is_open())
  {
    return MakeErrorResult(-66667, fmt::format("Output file could not be opened for writing: '{}'. Check that the parent directory exists and is writable.", m_InputValues->output_file.string()));
  }
  outStrm << "# vtk DataFile Version 3.0\n";
  outStrm << "vtk output\n";
  outStrm << (m_InputValues->write_binary_file ? "BINARY\n" : "ASCII\n");
  outStrm << "DATASET STRUCTURED_POINTS\n";
  outStrm << fmt::format("DIMENSIONS {} {} {}\n", dims[0] + 1, dims[1] + 1, dims[2] + 1);
  outStrm << fmt::format("SPACING {} {} {}\n", spacing[0], spacing[1], spacing[2]);
  outStrm << fmt::format("ORIGIN {} {} {}\n", origin[0], origin[1], origin[2]);
  outStrm << fmt::format("CELL_DATA {}\n", dims[0] * dims[1] * dims[2]);
  if(!outStrm.good())
  {
    return MakeErrorResult(k_WriteError, fmt::format("Failed to write the VTK header to file '{}'. Check that the destination has sufficient free space and is writable.", vtkOutPath.string()));
  }

  for(const auto& arrayPath : m_InputValues->selected_data_array_paths)
  {
    m_MessageHandler.sendMessage({.type = IFilter::Message::Type::Info, .message = fmt::format("Writing {}", arrayPath.toString())});
    auto& dataArray = m_DataStructure.getDataRefAs<IDataArray>(arrayPath);
    auto writeResult = DispatchAlgorithm<WriteVtkDataDirect, WriteVtkDataScanline>({&dataArray}, outStrm, dataArray, m_InputValues->write_binary_file, vtkOutPath, arrayPath, m_ShouldCancel);
    if(writeResult.invalid())
    {
      return writeResult;
    }
  }

  return {};
}
