#include "WriteSPParksSites.hpp"

#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <fstream>
#include <memory>

using namespace nx::core;

namespace
{

/**
 * @brief Writes the SPPARKS geometry and site-count header.
 * @param dataStructure Provides image dimensions and Feature-ID tuple count.
 * @param inputValues Specifies source paths.
 * @param outfile Receives formatted header text.
 * @return Success. Stream status is not inspected.
 */
Result<> WriteHeader(const DataStructure& dataStructure, const WriteSPParksSitesInputValues* inputValues, std::ofstream& outfile)
{
  SizeVec3Type dims = dataStructure.getDataAs<ImageGeom>(inputValues->image_geom_path)->getDimensions();
  const auto& featureIds = dataStructure.getDataAs<Int32ArrayType>(inputValues->feature_ids_array_path)->getDataStoreRef();

  auto totalPointsResult = ResolveTupleCount(featureIds.getNumberOfTuples(), "feature IDs");
  if(totalPointsResult.invalid())
  {
    return ConvertResult(std::move(totalPointsResult));
  }
  const usize totalPoints = totalPointsResult.value();

  outfile << "-" << "\n";
  outfile << "3 dimension" << "\n";
  outfile << totalPoints << " sites" << "\n";
  outfile << "26 max neighbors" << "\n";
  outfile << "0 " << dims[0] << " xlo xhi" << "\n";
  outfile << "0 " << dims[1] << " ylo yhi" << "\n";
  outfile << "0 " << dims[2] << " zlo zhi" << "\n";
  outfile << "\n";
  outfile << "Values" << "\n";
  outfile << "\n";

  return {};
}

/**
 * @brief Streams site IDs and Feature IDs to SPPARKS from fixed DataStore pages.
 * @param dataStructure Provides source geometry and Feature IDs.
 * @param inputValues Specifies source paths.
 * @param outfile Receives formatted site lines.
 * @param messageHandler Receives periodic progress.
 * @param shouldCancel Stops before later site lines when true.
 * @return Feature-ID read error, or success after completion or cancellation.
 *
 * Only formatting remains per-site; the potentially disk-backed Feature-ID
 * source is loaded sequentially in approximately 1 MiB buffers. Stream status is not inspected.
 */
Result<> WriteFile(const DataStructure& dataStructure, const WriteSPParksSitesInputValues* inputValues, std::ofstream& outfile, const IFilter::MessageHandler& messageHandler,
                   const std::atomic_bool& shouldCancel)
{
  const auto& featureIds = dataStructure.getDataAs<Int32ArrayType>(inputValues->feature_ids_array_path)->getDataStoreRef();

  auto totalpointsResult = ResolveTupleCount(featureIds.getNumberOfTuples(), "feature IDs");
  if(totalpointsResult.invalid())
  {
    return ConvertResult(std::move(totalpointsResult));
  }
  const usize totalpoints = totalpointsResult.value();

  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(totalpoints, "Writing Sites");

  constexpr usize k_TargetBufferBytes = 1024ULL * 1024;
  const usize bufferElements = std::max<usize>(1, std::min(totalpoints, k_TargetBufferBytes / sizeof(int32)));
  auto featureIdBuffer = std::make_unique<int32[]>(bufferElements);

  for(usize offset = 0; offset < totalpoints; offset += bufferElements)
  {
    if(shouldCancel)
    {
      return {};
    }
    const usize count = std::min(bufferElements, totalpoints - offset);
    Result<> readResult = featureIds.copyIntoBuffer(offset, nonstd::span<int32>(featureIdBuffer.get(), count));
    if(readResult.invalid())
    {
      return readResult;
    }

    for(usize localIndex = 0; localIndex < count; localIndex++)
    {
      const usize pointIndex = offset + localIndex;

      outfile << pointIndex + 1 << " " << featureIdBuffer[localIndex] << "\n";
    }
    progressThrottle.updatePercent(offset + count);
  }

  return {};
}

} // namespace

WriteSPParksSites::WriteSPParksSites(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, WriteSPParksSitesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& WriteSPParksSites::getCancel()
{
  return m_ShouldCancel;
}

Result<> WriteSPParksSites::operator()()
{
  // Create parent directories before opening the requested output path.
  Result<> createDirectoriesResult = nx::core::CreateOutputDirectories(m_InputValues->output_file.parent_path());
  if(createDirectoriesResult.invalid())
  {
    return createDirectoriesResult;
  }

  std::ofstream file = std::ofstream(m_InputValues->output_file, std::ios_base::out | std::ios_base::binary);
  if(!file.is_open())
  {
    return MakeErrorResult(-77450, fmt::format("Error creating and opening output file at path: {}", m_InputValues->output_file.string()));
  }

  Result<> result = WriteHeader(m_DataStructure, m_InputValues, file);
  if(m_ShouldCancel)
  {
    return {};
  }
  if(result.invalid())
  {
    return MakeErrorResult(-77451, fmt::format("Error writing header to file: {}", m_InputValues->output_file.string()));
  }

  result = WriteFile(m_DataStructure, m_InputValues, file, m_MessageHandler, m_ShouldCancel);
  if(m_ShouldCancel)
  {
    return {};
  }
  if(result.invalid())
  {
    return MakeErrorResult(-77452, fmt::format("Error writing body of file: {}", m_InputValues->output_file.string()));
  }

  file.flush();
  file.close();

  return result;
}
