#include "WriteAvizoRectilinearCoordinate.hpp"

#include "simplnx/Common/Bit.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

#include <array>
#include <fmt/format.h>
#include <limits>
#include <utility>

using namespace nx::core;

WriteAvizoRectilinearCoordinate::WriteAvizoRectilinearCoordinate(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                 AvizoWriterInputValues* inputValues)
: AvizoWriter(dataStructure, mesgHandler, shouldCancel, inputValues)
{
}

WriteAvizoRectilinearCoordinate::~WriteAvizoRectilinearCoordinate() noexcept = default;

Result<> WriteAvizoRectilinearCoordinate::operator()()
{
  return AvizoWriter::execute();
}

Result<> WriteAvizoRectilinearCoordinate::generateHeader(FILE* outputFile) const
{
  const auto& geom = getDataStructure().getDataRefAs<ImageGeom>(getInputValues()->geometry_path);

  if(getInputValues()->write_binary_file)
  {
    if constexpr(endian::big == endian::native)
    {
      if(auto outputResult = printOutput(outputFile, "# AmiraMesh BINARY 2.1\n"); outputResult.invalid())
      {
        return outputResult;
      }
    }
    else
    {
      if(auto outputResult = printOutput(outputFile, "# AmiraMesh BINARY-LITTLE-ENDIAN 2.1\n"); outputResult.invalid())
      {
        return outputResult;
      }
    }
  }
  else
  {
    if(auto outputResult = printOutput(outputFile, "# AmiraMesh 3D ASCII 2.0\n"); outputResult.invalid())
    {
      return outputResult;
    }
  }
  if(auto outputResult = printOutput(outputFile, "\n"); outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "# Dimensions in x-, y-, and z-direction\n"); outputResult.invalid())
  {
    return outputResult;
  }
  SizeVec3Type geoDim = geom.getDimensions();

  if(auto outputResult =
         printOutput(outputFile, "define Lattice %llu %llu %llu\n", static_cast<unsigned long long>(geoDim[0]), static_cast<unsigned long long>(geoDim[1]), static_cast<unsigned long long>(geoDim[2]));
     outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "define Coordinates %llu\n\n", static_cast<unsigned long long>(geoDim[0]) + geoDim[1] + geoDim[2]); outputResult.invalid())
  {
    return outputResult;
  }

  if(auto outputResult = printOutput(outputFile, "Parameters {\n"); outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "     DREAM3DParams {\n"); outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "         Author \"DREAM3D-NX SimplnxCore Version 7.0.0\",\n"); outputResult.invalid())
  {
    return outputResult;
  }
  const std::time_t currentTime = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  const std::string timeString = std::ctime(&currentTime);
  // ctime() includes a final newline that is not part of the quoted value.
  if(auto outputResult = printOutput(outputFile, "         DateTime \"%s\"\n", timeString.substr(0, timeString.length() - 1).c_str()); outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "         FeatureIds Path \"%s\"\n", getInputValues()->feature_ids_array_path.toString().c_str()); outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "     }\n"); outputResult.invalid())
  {
    return outputResult;
  }

  if(auto outputResult = printOutput(outputFile, "     Units {\n"); outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "         Coordinates \"%s\"\n", getInputValues()->units.c_str()); outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "     }\n"); outputResult.invalid())
  {
    return outputResult;
  }

  if(auto outputResult = printOutput(outputFile, "     CoordType \"rectilinear\"\n"); outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "}\n\n"); outputResult.invalid())
  {
    return outputResult;
  }

  if(auto outputResult = printOutput(outputFile, "Lattice { int FeatureIds } = @1\n"); outputResult.invalid())
  {
    return outputResult;
  }
  if(auto outputResult = printOutput(outputFile, "Coordinates { float xyz } = @2\n\n"); outputResult.invalid())
  {
    return outputResult;
  }

  if(auto outputResult = printOutput(outputFile, "# Data section follows\n"); outputResult.invalid())
  {
    return outputResult;
  }

  return {};
}

Result<> WriteAvizoRectilinearCoordinate::writeData(FILE* outputFile) const
{
  Result<> result;
  const auto& geom = getDataStructure().getDataRefAs<ImageGeom>(getInputValues()->geometry_path);
  const auto dims = geom.getDimensions();
  const bool binary = getInputValues()->write_binary_file;

  if(auto outputResult = printOutput(outputFile, "@1 # FeatureIds in z, y, x with X moving fastest, then Y, then Z\n"); outputResult.invalid())
  {
    return MergeResults(std::move(result), std::move(outputResult));
  }

  const auto& featureIds = getDataStructure().getDataRefAs<Int32ArrayType>(getInputValues()->feature_ids_array_path);
  auto totalPointsResult = ResolveTupleCount(featureIds.getNumberOfTuples(), featureIds.getName());
  if(totalPointsResult.invalid())
  {
    return ConvertResult(std::move(totalPointsResult));
  }
  const usize totalPoints = totalPointsResult.value();

  constexpr usize k_ChunkSize = 65536;
  std::vector<int32> buffer(k_ChunkSize);
  const auto& featureIdsStore = featureIds.getDataStoreRef();

  if(binary)
  {
    for(usize offset = 0; offset < totalPoints; offset += k_ChunkSize)
    {
      if(getShouldCancel())
      {
        return result;
      }
      const usize count = std::min(k_ChunkSize, totalPoints - offset);
      Result<> readResult = featureIdsStore.copyIntoBuffer(offset, nonstd::span<int32>(buffer.data(), count));
      if(readResult.invalid())
      {
        return MergeResults(std::move(result), std::move(readResult));
      }
      for(auto& warning : readResult.warnings())
      {
        result.warnings().push_back(std::move(warning));
      }
      if(auto outputResult = writeOutputChecked(outputFile, buffer.data(), sizeof(int32), count); outputResult.invalid())
      {
        return MergeResults(std::move(result), std::move(outputResult));
      }
    }
  }
  else
  {
    // Current counter placement inserts a newline after 21 ASCII values.
    int itemCount = 0;
    for(usize offset = 0; offset < totalPoints; offset += k_ChunkSize)
    {
      if(getShouldCancel())
      {
        return result;
      }
      const usize count = std::min(k_ChunkSize, totalPoints - offset);
      Result<> readResult = featureIdsStore.copyIntoBuffer(offset, nonstd::span<int32>(buffer.data(), count));
      if(readResult.invalid())
      {
        return MergeResults(std::move(result), std::move(readResult));
      }
      for(auto& warning : readResult.warnings())
      {
        result.warnings().push_back(std::move(warning));
      }
      for(usize i = 0; i < count; ++i)
      {
        if(auto outputResult = printOutput(outputFile, "%d", buffer[i]); outputResult.invalid())
        {
          return MergeResults(std::move(result), std::move(outputResult));
        }
        if(itemCount < 20)
        {
          if(auto outputResult = printOutput(outputFile, " "); outputResult.invalid())
          {
            return MergeResults(std::move(result), std::move(outputResult));
          }
          itemCount++;
        }
        else
        {
          if(auto outputResult = printOutput(outputFile, "\n"); outputResult.invalid())
          {
            return MergeResults(std::move(result), std::move(outputResult));
          }
          itemCount = 0;
        }
      }
    }
  }
  if(auto outputResult = printOutput(outputFile, "\n"); outputResult.invalid())
  {
    return MergeResults(std::move(result), std::move(outputResult));
  }

  if(auto outputResult = printOutput(outputFile, "@2 # x coordinates, then y, then z\n"); outputResult.invalid())
  {
    return MergeResults(std::move(result), std::move(outputResult));
  }

  constexpr std::array<char, 3> k_AxisNames = {'X', 'Y', 'Z'};
  for(usize axis = 0; axis < k_AxisNames.size(); ++axis)
  {
    std::vector<float32> coords;
    if(binary)
    {
      if(dims[axis] > std::numeric_limits<usize>::max() / sizeof(float32))
      {
        auto overflowError = MakeErrorResult(-5833, fmt::format("Cannot write {} coordinates to Avizo output '{}': {} float values exceed the byte-count limit.", k_AxisNames[axis],
                                                                getInputValues()->output_file.string(), dims[axis]));
        return MergeResults(std::move(result), std::move(overflowError));
      }
      coords.resize(dims[axis]);
    }

    std::array<usize, 3> cell{};
    for(usize i = 0; i < dims[axis]; ++i)
    {
      if(i % k_ChunkSize == 0 && getShouldCancel())
      {
        return result;
      }
      cell[axis] = i;
      const float32 center = geom.getCoordsf(cell.data())[axis];
      if(binary)
      {
        coords[i] = center;
      }
      else if(auto outputResult = printOutput(outputFile, "%.*g ", std::numeric_limits<float32>::max_digits10, static_cast<float64>(center)); outputResult.invalid())
      {
        return MergeResults(std::move(result), std::move(outputResult));
      }
    }

    if(binary)
    {
      if(auto outputResult = writeOutputChecked(outputFile, coords.data(), sizeof(float32), coords.size()); outputResult.invalid())
      {
        return MergeResults(std::move(result), std::move(outputResult));
      }
    }
    // AmiraMesh declares a single binary array at @2. Only ASCII can separate axes.
    if(!binary || axis + 1 == k_AxisNames.size())
    {
      if(auto outputResult = printOutput(outputFile, "\n"); outputResult.invalid())
      {
        return MergeResults(std::move(result), std::move(outputResult));
      }
    }
  }

  return result;
}
