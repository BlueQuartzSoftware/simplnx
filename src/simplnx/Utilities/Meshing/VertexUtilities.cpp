#include "VertexUtilities.hpp"

#include "TransferResult.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/IO/Generic/ITemporaryRecordStore.hpp"

#ifdef SIMPLNX_ENABLE_MULTICORE
#include <tbb/parallel_sort.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <numeric>
#include <span>
#include <utility>

#include <fmt/format.h>
#include <nonstd/span.hpp>

using namespace nx::core;

#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
namespace nx::core::meshing_utilities::detail
{
namespace
{
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables) Per-thread state arms and records transfer failures.
thread_local usize GTransferFailureCountdown = 0;
thread_local bool GTransferFailureArmed = false;
thread_local bool GTransferFailureConsumed = false;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
} // namespace
void SetTransferEnrichmentFailureCountdown(usize allocationsBeforeFailure)
{
  GTransferFailureCountdown = allocationsBeforeFailure;
  GTransferFailureArmed = true;
  GTransferFailureConsumed = false;
}
bool TransferEnrichmentFailureConsumed()
{
  return GTransferFailureConsumed;
}
void ResetTransferEnrichmentFailure()
{
  GTransferFailureArmed = false;
  GTransferFailureConsumed = false;
}
void CheckTransferEnrichmentAllocation()
{
  if(GTransferFailureArmed && GTransferFailureCountdown-- == 0)
  {
    GTransferFailureArmed = false;
    GTransferFailureConsumed = true;
    throw std::bad_alloc{};
  }
}
} // namespace nx::core::meshing_utilities::detail
#endif

namespace
{
Result<> ReadCoordinatePage(const Float32AbstractDataStoreType& vertices, usize first, nonstd::span<float32> page)
{
  return vertices.copyIntoBuffer(first * 3, page);
}

Result<> ReadCoordinatePage(const ITemporaryRecordStore& vertices, usize first, nonstd::span<float32> page)
{
  const std::atomic_bool active{false};
  const usize count = page.size() / 3;
  const auto bytes = std::as_writable_bytes(std::span<float32>(page.data(), page.size()));
  auto read = vertices.read(first, count, {bytes.data(), bytes.size()}, active);
  if(read.invalid())
  {
    return ConvertResult(std::move(read));
  }
  if(read.value() != count)
  {
    return MergeResults(ConvertResult(std::move(read)), MakeErrorResult(-65901, "Temporary vertex coordinates returned fewer XYZ records than requested."));
  }
  return ConvertResult(std::move(read));
}

template <typename Store>
Result<> GatherCoordinatePages(const Store& vertices, usize vertexCount, nonstd::span<const IGeometry::MeshIndexType> indexes, nonstd::span<usize> order, nonstd::span<float32> gathered,
                               nonstd::span<float32> page)
{
  constexpr usize k_Maximum = std::numeric_limits<usize>::max();
  if(vertexCount > k_Maximum / 3 || indexes.size() > k_Maximum / 3 || order.size() < indexes.size() || gathered.size() < indexes.size() * 3 || page.size() % 3 != 0 ||
     (!indexes.empty() && page.empty()))
  {
    return MakeErrorResult(-65902, "Vertex-coordinate gather received invalid buffer sizes. Supply one order entry and three coordinates per vertex, and a whole-XYZ read page.");
  }
  for(usize request = 0; request < indexes.size(); ++request)
  {
    if(indexes[request] >= vertexCount)
    {
      return MakeErrorResult(-65903, fmt::format("Vertex-coordinate request {} references vertex {}, but the vertex count is {}.", request, indexes[request], vertexCount));
    }
    order[request] = request;
  }
  if(indexes.empty())
  {
    return {};
  }
  const auto requests = order.first(indexes.size());
  std::ranges::sort(requests, [&indexes](usize left, usize right) { return indexes[left] < indexes[right]; });
  const usize capacity = page.size() / 3;
  usize loadedPage = k_Maximum;
  Result<> result;
  for(usize request = 0; request < indexes.size(); ++request)
  {
    const usize ordinal = order[request];
    const usize vertex = static_cast<usize>(indexes[ordinal]);
    const usize first = (vertex / capacity) * capacity;
    if(first != loadedPage)
    {
      const usize count = std::min(capacity, vertexCount - first);
      auto readResult = ReadCoordinatePage(vertices, first, page.first(count * 3));
      if(readResult.invalid())
      {
        auto failure = meshing_utilities::detail::PreserveTransferFailure(result, std::move(readResult));
        meshing_utilities::detail::AppendTransferFailureContext(failure,
                                                                [&] { return MakeErrorResult(-65904, fmt::format("Error reading vertex-coordinate page at vertex {} ({} vertices).", first, count)); });
        return failure;
      }
      result = MergeResults(std::move(result), std::move(readResult));
      loadedPage = first;
    }
    const auto coordinates = page.subspan((vertex - first) * 3, 3);
    const auto destination = gathered.subspan(ordinal * 3, 3);
    std::ranges::copy(coordinates, destination.begin());
  }
  return result;
}

/**
 * @brief Sorts indices with a bottom-up merge sort that checks for cancel while it runs.
 * @param values Indices to sort. They stay a permutation of the input when the sort stops.
 * @param less Strict weak order on the indices.
 * @param shouldCancel Stops the sort; the order of values is then unspecified.
 *
 * std::sort cannot stop part way. A store that is read through the accessor, such as an
 * out-of-core store, would keep reading for the whole sort after a cancel request.
 * Here at most k_CheckInterval comparisons run after the request.
 */
template <class LessT>
void CancellableMergeSort(std::vector<IGeometry::MeshIndexType>& values, LessT less, const std::atomic_bool& shouldCancel)
{
  constexpr usize k_RunSize = 32;
  constexpr usize k_CheckInterval = 1024;
  const usize count = values.size();
  for(usize begin = 0; begin < count; begin += k_RunSize)
  {
    if(shouldCancel)
    {
      return;
    }
    const auto first = values.begin() + static_cast<std::ptrdiff_t>(begin);
    std::sort(first, first + static_cast<std::ptrdiff_t>(std::min(k_RunSize, count - begin)), less);
  }
  if(count <= k_RunSize)
  {
    return;
  }

  std::vector<IGeometry::MeshIndexType> merged(count);
  usize comparisons = 0;
  for(usize width = k_RunSize; width < count; width *= 2)
  {
    for(usize begin = 0; begin < count; begin += 2 * width)
    {
      const usize middle = std::min(begin + width, count);
      const usize end = std::min(begin + 2 * width, count);
      usize left = begin;
      usize right = middle;
      usize out = begin;
      while(left < middle && right < end)
      {
        // values still holds the complete previous pass, so returning here keeps a permutation.
        if(++comparisons % k_CheckInterval == 0 && shouldCancel)
        {
          return;
        }
        merged[out++] = less(values[right], values[left]) ? values[right++] : values[left++];
      }
      std::copy(values.begin() + static_cast<std::ptrdiff_t>(left), values.begin() + static_cast<std::ptrdiff_t>(middle), merged.begin() + static_cast<std::ptrdiff_t>(out));
      out += middle - left;
      std::copy(values.begin() + static_cast<std::ptrdiff_t>(right), values.begin() + static_cast<std::ptrdiff_t>(end), merged.begin() + static_cast<std::ptrdiff_t>(out));
    }
    values.swap(merged);
  }
}
} // namespace

Result<> meshing_utilities::detail::GatherVertexCoordinates(const Float32AbstractDataStoreType& vertices, nonstd::span<const IGeometry::MeshIndexType> indexes, nonstd::span<usize> order,
                                                            nonstd::span<float32> gathered, nonstd::span<float32> page)
{
  if(vertices.getNumberOfComponents() != 3)
  {
    return MakeErrorResult(-65900, "Vertex-coordinate gather requires three-component XYZ tuples.");
  }
  return GatherCoordinatePages(vertices, RequireTupleCount(vertices.getNumberOfTuples()), indexes, order, gathered, page);
}

Result<> meshing_utilities::detail::GatherVertexCoordinates(const ITemporaryRecordStore& vertices, nonstd::span<const IGeometry::MeshIndexType> indexes, nonstd::span<usize> order,
                                                            nonstd::span<float32> gathered, nonstd::span<float32> page)
{
  if(vertices.recordSize() != 3 * sizeof(float32) || vertices.recordCount() > std::numeric_limits<usize>::max() || page.size() / 3 > vertices.maxRecordsPerBatch())
  {
    return MakeErrorResult(-65905, "Temporary vertex-coordinate gather requires addressable XYZ records and a page no larger than the provider batch limit.");
  }
  return GatherCoordinatePages(vertices, static_cast<usize>(vertices.recordCount()), indexes, order, gathered, page);
}

meshing_utilities::SortedVerticesList meshing_utilities::OrderSharedVertices(const nx::core::INodeGeometry0D& geom, const std::atomic_bool& shouldCancel)
{
  const FloatVec3Type sideLengths = geom.getBoundingBox().sideLengths();
  // The first axis wins a tie in extent.
  const auto axis = static_cast<AxialAlignment>(std::distance(sideLengths.begin(), std::ranges::max_element(sideLengths)));
  return {.axis = axis, .ordering = OrderSharedVerticesAlongAxis(axis, geom.getVerticesRef().getDataStoreRef(), shouldCancel)};
}

std::vector<IGeometry::MeshIndexType> meshing_utilities::OrderSharedVerticesAlongAxis(nx::core::meshing_utilities::AxialAlignment axis,
                                                                                      const INodeGeometry0D::SharedVertexListType::StoreType& vertexList, const std::atomic_bool& shouldCancel)
{
  std::vector<IGeometry::MeshIndexType> sorted(RequireTupleCount(vertexList.getNumberOfTuples()));
  std::iota(sorted.begin(), sorted.end(), 0);
  if(shouldCancel)
  {
    return sorted;
  }

  const auto compare = [axis](const auto& vertices, IGeometry::MeshIndexType lhs, IGeometry::MeshIndexType rhs) {
    for(usize c = 0; c < 3; ++c)
    {
      const usize offset = (static_cast<usize>(axis) + c) % 3;
      const float32 left = vertices[lhs * 3 + offset];
      const float32 right = vertices[rhs * 3 + offset];
      // NaNs follow numbers on each axis to preserve a strict weak order.
      const bool leftNaN = std::isnan(left);
      const bool rightNaN = std::isnan(right);
      if(leftNaN != rightNaN)
      {
        return !leftNaN;
      }
      if(left < right)
      {
        return true;
      }
      if(left > right)
      {
        return false;
      }
    }
    // The first input instance precedes all copies, including signed zeros.
    return lhs < rhs;
  };
  if(const auto* storePtr = dynamic_cast<const DataStore<float32>*>(&vertexList); vertexList.getStoreType() == IDataStore::StoreType::InMemory && storePtr != nullptr)
  {
    // This resident buffer stays alive and unchanged until the synchronous sort joins.
    // Workers read only the buffer, never the store API.
    const float32* dataPtr = storePtr->data();
    const auto residentCompare = [dataPtr, &compare](IGeometry::MeshIndexType lhs, IGeometry::MeshIndexType rhs) { return compare(dataPtr, lhs, rhs); };
#ifdef SIMPLNX_ENABLE_MULTICORE
    tbb::parallel_sort(sorted.begin(), sorted.end(), residentCompare);
#else
    std::sort(sorted.begin(), sorted.end(), residentCompare);
#endif
  }
  else
  {
    // Other stores may mutate internal state even on reads; keep their access serial.
    // Their reads can be slow (disk I/O), so this sort stops soon after a cancel request.
    CancellableMergeSort(sorted, [&vertexList, &compare](IGeometry::MeshIndexType lhs, IGeometry::MeshIndexType rhs) { return compare(vertexList, lhs, rhs); }, shouldCancel);
  }
  return sorted;
}

bool meshing_utilities::HasDuplicateVertices(const IGeometry::SharedVertexListType::StoreType& verts, const nx::core::meshing_utilities::SortedVerticesList& sortedVertices)
{
  for(usize i = 1; i < sortedVertices.ordering.size(); ++i)
  {
    const IGeometry::MeshIndexType previous = sortedVertices.ordering[i - 1] * 3;
    const IGeometry::MeshIndexType current = sortedVertices.ordering[i] * 3;
    if(verts[previous] == verts[current] && verts[previous + 1] == verts[current + 1] && verts[previous + 2] == verts[current + 2])
    {
      return true;
    }
  }
  return false;
}
