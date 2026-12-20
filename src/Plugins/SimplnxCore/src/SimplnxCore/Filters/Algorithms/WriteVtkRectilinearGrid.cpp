#include "WriteVtkRectilinearGrid.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include "SimplnxCore/utils/VtkUtilities.hpp"

#include <fmt/printf.h>
#include <limits>
#include <memory>

using namespace nx::core;

namespace
{
constexpr int32 k_WriteOrCloseFailed = -12077;
}

WriteVtkRectilinearGrid::WriteVtkRectilinearGrid(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                 WriteVtkRectilinearGridInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& WriteVtkRectilinearGrid::getCancel()
{
  return m_ShouldCancel;
}

Result<> WriteVtkRectilinearGrid::operator()()
{
  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
  SizeVec3Type dims = imageGeom.getDimensions();
  FloatVec3Type res = imageGeom.getSpacing();
  FloatVec3Type origin = imageGeom.getOrigin();

  std::unique_ptr<FILE, decltype(&fclose)> outputFile(fopen(m_InputValues->output_file.string().c_str(), "wb"), &fclose);
  if(outputFile == nullptr)
  {
    return MakeErrorResult(-2073, fmt::format("Error opening output vtk file '{}'", m_InputValues->output_file.string()));
  }
  FILE* outputFilePtr = outputFile.get();

  writeVtkHeader(outputFilePtr);

  Result<> writeCoordsResults = writeCoords<float32>(outputFilePtr, "X_COORDINATES", "float", static_cast<int64>(dims[0] + 1), origin[0], res[0]);
  if(writeCoordsResults.invalid())
  {
    return MergeResults(writeCoordsResults, MakeErrorResult(-2075, fmt::format("Error writing X Coordinates in vtk file {}'\n ", m_InputValues->output_file.string())));
  }
  writeCoordsResults = writeCoords<float32>(outputFilePtr, "Y_COORDINATES", "float", static_cast<int64>(dims[1] + 1), origin[1], res[1]);
  if(writeCoordsResults.invalid())
  {
    return MergeResults(writeCoordsResults, MakeErrorResult(-2076, fmt::format("Error writing Y Coordinates in vtk file '{}'\n ", m_InputValues->output_file.string())));
  }
  writeCoordsResults = writeCoords<float32>(outputFilePtr, "Z_COORDINATES", "float", static_cast<int64>(dims[2] + 1), origin[2], res[2]);
  if(writeCoordsResults.invalid())
  {
    return MergeResults(writeCoordsResults, MakeErrorResult(-2077, fmt::format("Error writing Z Coordinates in vtk file '{}'\n ", m_InputValues->output_file.string())));
  }

  fmt::fprintf(outputFilePtr, "CELL_DATA %zu\n", imageGeom.getNumberOfCells());

  for(const DataPath& arrayPath : m_InputValues->selected_data_array_paths)
  {
    // The shared writer expands Boolean values and byte-swaps only local pages.
    auto writeArrayResult = ExecuteDataFunction(WriteVtkDataArrayFunctor{}, m_DataStructure.getDataAs<IDataArray>(arrayPath)->getDataType(), outputFilePtr, m_InputValues->write_binary_file,
                                                m_DataStructure, arrayPath, m_MessageHandler);
    if(writeArrayResult.invalid())
    {
      return MergeResults(writeArrayResult, MakeErrorResult(-2091, fmt::format("Error writing data array '{}' to VTK file '{}'", arrayPath.toString(), m_InputValues->output_file.string())));
    }
  }

  const int writeStatus = ferror(outputFilePtr);
  const int closeStatus = fclose(outputFile.release());
  if(writeStatus != 0 || closeStatus != 0)
  {
    return MakeErrorResult(k_WriteOrCloseFailed,
                           fmt::format("Could not finish writing VTK file '{}'. Check that the destination has enough free disk space and is writable.", m_InputValues->output_file.string()));
  }
  return {};
}

void WriteVtkRectilinearGrid::writeVtkHeader(FILE* outputFile) const
{
  const auto& geom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
  const usize xPoints = geom.getNumXCells() + 1;
  const usize yPoints = geom.getNumYCells() + 1;
  const usize zPoints = geom.getNumZCells() + 1;

  fmt::fprintf(outputFile, "# vtk DataFile Version 2.0\n");
  fmt::fprintf(outputFile, "Data set from DREAM3D-NX SimplnxCore version 7.0.0\n");
  if(m_InputValues->write_binary_file)
  {
    fmt::fprintf(outputFile, "BINARY\n");
  }
  else
  {
    fmt::fprintf(outputFile, "ASCII\n");
  }
  fmt::fprintf(outputFile, "\n");
  fmt::fprintf(outputFile, "DATASET RECTILINEAR_GRID\n");
  // The legacy reader multiplies DIMENSIONS as signed 32-bit integers.
  // Its EXTENT path computes the point count in vtkIdType instead.
  if(xPoints * yPoints * zPoints > static_cast<usize>(std::numeric_limits<int32>::max()))
  {
    fmt::fprintf(outputFile, "EXTENT 0 %zu 0 %zu 0 %zu\n", xPoints - 1, yPoints - 1, zPoints - 1);
  }
  else
  {
    fmt::fprintf(outputFile, "DIMENSIONS %zu %zu %zu\n", xPoints, yPoints, zPoints);
  }
}

template <typename T>
Result<> WriteVtkRectilinearGrid::writeCoords(FILE* outputFile, const std::string& axis, const std::string& type, int64 nPoints, T min, T step)
{
  const auto pointCount = static_cast<usize>(nPoints);
  fmt::fprintf(outputFile, "%s %zu %s\n", axis.c_str(), pointCount, type.c_str());
  if(m_InputValues->write_binary_file)
  {
    std::vector<T> data(pointCount);
    T d;
    for(usize idx = 0; idx < pointCount; ++idx)
    {
      d = static_cast<T>(idx) * step + min;
      if constexpr(endian::little == endian::native)
      {
        d = nx::core::Byteswap(d);
      }
      data[idx] = d;
    }
    const usize totalWritten = fwrite(static_cast<void*>(data.data()), sizeof(T), pointCount, outputFile);
    fmt::fprintf(outputFile, "\n");
    if(totalWritten != pointCount)
    {
      return MakeErrorResult(-2074, fmt::format("Error Writing Binary VTK Data into file"));
    }
  }
  else
  {
    T d;
    for(usize idx = 0; idx < pointCount; ++idx)
    {
      d = static_cast<T>(idx) * step + min;
      fmt::fprintf(outputFile, "%.*g ", std::numeric_limits<T>::max_digits10, static_cast<double>(d));
      if(idx % 20 == 0 && idx != 0)
      {
        fmt::fprintf(outputFile, "\n");
      }
    }
    fmt::fprintf(outputFile, "\n");
  }
  return {};
}
