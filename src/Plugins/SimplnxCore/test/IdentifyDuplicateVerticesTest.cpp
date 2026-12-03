#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <numeric>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "simplnx/DataStructure/DataStore.hpp"

#include "SimplnxCore/Filters/Algorithms/IdentifyDuplicateVertices.hpp"
#include "SimplnxCore/Filters/IdentifyDuplicateVerticesFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/Meshing/VertexUtilities.hpp"

using namespace nx::core;

namespace
{
const DataPath k_CompDupPath = DataPath({"computed duplicates mask"});

void GenerateVertexGeom(DataStructure& dataStructure)
{
  // Create a Vertex Geometry grid for the Scan Data
  VertexGeom* vertexGeomPtr = VertexGeom::Create(dataStructure, constants::k_VertexGeometry);

  Float32ArrayType* vertListPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "SharedVertexList", std::vector<usize>{25}, {3});

  float32 xVal = 0.0f;
  float32 yVal = 0.0f;
  float32 zVal = 0.0f;
  for(usize i = 0; i < vertListPtr->getNumberOfTuples(); i++)
  {
    vertListPtr->setValue((i * 3) + 0, xVal);
    vertListPtr->setValue((i * 3) + 1, yVal);
    vertListPtr->setValue((i * 3) + 2, zVal);

    xVal += 1.0f;
    yVal += 1.0f;
    zVal += 1.0f;
  }

  vertexGeomPtr->setVertices(*vertListPtr);
}
} // namespace

TEST_CASE("SimplnxCore::IdentifyDuplicateVerticesFilter: Has Duplicates", "[SimplnxCore][IdentifyDuplicateVerticesFilter]")
{
  DataStructure dataStructure = {};
  GenerateVertexGeom(dataStructure);
  dataStructure.exportHierarchyAsText(std::cout);
  const std::array<usize, 4> dupIndices = {5, 6, 13, 24};
  {
    auto& vertexList = dataStructure.getDataRefAs<VertexGeom>(DataPath({constants::k_VertexGeometry})).getVerticesRef();

    // Make sure that we are in bounds
    REQUIRE(vertexList.getNumberOfTuples() > 24);

    // Create duplicates
    for(usize tupIndex : dupIndices)
    {
      usize currentVert = tupIndex * 3;
      usize prevVert = (tupIndex - 1) * 3;

      vertexList[currentVert] = vertexList[prevVert];
      vertexList[currentVert + 1] = vertexList[prevVert + 1];
      vertexList[currentVert + 2] = vertexList[prevVert + 2];
    }
  }

  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    IdentifyDuplicateVerticesFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(IdentifyDuplicateVerticesFilter::k_InputGeomPath_Key, std::make_any<DataPath>(DataPath({constants::k_VertexGeometry})));
    args.insertOrAssign(IdentifyDuplicateVerticesFilter::k_DuplicateMaskPath_Key, std::make_any<DataPath>(k_CompDupPath));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.valid());

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    REQUIRE(executeResult.result.valid());
  }

  auto& duplicates = dataStructure.getDataRefAs<UInt8ArrayType>(k_CompDupPath);

  usize count = 0;
  for(usize i = 0; i < duplicates.getNumberOfTuples(); i++)
  {
    if(duplicates[i] != 0)
    {
      count++;
    }
  }

  REQUIRE(count == 4);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::IdentifyDuplicateVerticesFilter: No Duplicates", "[SimplnxCore][IdentifyDuplicateVerticesFilter]")
{
  DataStructure dataStructure = {};
  GenerateVertexGeom(dataStructure);

  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    IdentifyDuplicateVerticesFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(IdentifyDuplicateVerticesFilter::k_InputGeomPath_Key, std::make_any<DataPath>(DataPath({constants::k_VertexGeometry})));
    args.insertOrAssign(IdentifyDuplicateVerticesFilter::k_DuplicateMaskPath_Key, std::make_any<DataPath>(k_CompDupPath));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.valid());

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    REQUIRE(executeResult.result.valid());
  }

  auto& duplicates = dataStructure.getDataRefAs<UInt8ArrayType>(k_CompDupPath);

  usize count = 0;
  for(usize i = 0; i < duplicates.getNumberOfTuples(); i++)
  {
    if(duplicates[i] != 0)
    {
      count++;
    }
  }

  REQUIRE(count == 0);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::IdentifyDuplicateVerticesFilter: Coordinate ties", "[SimplnxCore][IdentifyDuplicateVerticesFilter][L19]")
{
  unit_test::LoadPlugins();
  const bool largerCloud = GENERATE(false, true);
  const usize uniqueCount = largerCloud ? 170 : 9;
  const usize tupleCount = largerCloud ? 260 : 18;
  const usize columns = largerCloud ? 17 : 3;
  CAPTURE(largerCloud);
  for(usize permutation = 0; permutation < 4; ++permutation)
  {
    CAPTURE(permutation);
    DataStructure data;
    auto* geom = VertexGeom::Create(data, "Combined");
    REQUIRE(geom != nullptr);
    geom->setUnits(IGeometry::LengthUnit::Micrometer);
    auto* vertices = unit_test::CreateTestDataArray<float32>(data, "Vertices", {tupleCount}, {3}, geom->getId());
    std::vector<usize> pointIds(tupleCount);
    for(usize i = 0; i < tupleCount; ++i)
    {
      const usize input = permutation < 2 ? (i + permutation) % tupleCount : (tupleCount - 1 - i + permutation) % tupleCount;
      const usize point = input % uniqueCount;
      pointIds[i] = point;
      (*vertices)[3 * i] = 0.5f + static_cast<float32>(point % columns);
      (*vertices)[3 * i + 1] = 0.5f + static_cast<float32>(point / columns);
      (*vertices)[3 * i + 2] = 0.5f;
    }
    geom->setVertices(*vertices);
    const auto sorted = meshing_utilities::OrderSharedVertices(*geom, std::atomic_bool{false});
    CHECK(meshing_utilities::HasDuplicateVertices(vertices->getDataStoreRef(), sorted));
    IdentifyDuplicateVerticesFilter filter;
    Arguments args;
    args.insertOrAssign(IdentifyDuplicateVerticesFilter::k_InputGeomPath_Key, std::make_any<DataPath>(DataPath({"Combined"})));
    args.insertOrAssign(IdentifyDuplicateVerticesFilter::k_DuplicateMaskPath_Key, std::make_any<DataPath>(DataPath({"Duplicates"})));
    auto result = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const auto& mask = data.getDataRefAs<UInt8ArrayType>(DataPath({"Duplicates"}));
    // Each grid permutation lists all nine coordinates before their second copies.
    const std::array<uint8, 18> expectedGridMask = {0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    std::vector<usize> flagsPerPoint(uniqueCount);
    usize flags = 0;
    std::vector<bool> seen(uniqueCount, false);
    for(usize i = 0; i < tupleCount; ++i)
    {
      CAPTURE(i);
      CHECK(mask[i] == (seen[pointIds[i]] ? 1 : 0));
      if(!largerCloud)
      {
        CHECK(mask[i] == expectedGridMask[i]);
      }
      seen[pointIds[i]] = true;
      if(mask[i] != 0)
      {
        ++flags;
        ++flagsPerPoint[pointIds[i]];
      }
    }
    CHECK(flags == tupleCount - uniqueCount);
    for(usize point = 0; point < uniqueCount; ++point)
    {
      CAPTURE(point);
      CHECK(flagsPerPoint[point] == (point < tupleCount - uniqueCount ? 1 : 0));
    }
    unit_test::CheckArraysInheritTupleDims(data);
  }
}

TEST_CASE("SimplnxCore::IdentifyDuplicateVerticesFilter: Exact equality", "[SimplnxCore][IdentifyDuplicateVerticesFilter][L19]")
{
  unit_test::LoadPlugins();
  const float32 nan = std::numeric_limits<float32>::quiet_NaN();
  const float32 inf = std::numeric_limits<float32>::infinity();
  const float32 next = std::nextafter(0.5f, 1.0f);
  // Neighbouring floats differ; signed zeros match; NaNs never match.
  const std::array<std::array<float32, 3>, 12> points = {
      {{0.5f, 0, 0}, {next, 0, 0}, {-0.0f, 2, 0}, {0.0f, 2, 0}, {nan, 0, 0}, {nan, 0, 0}, {0.5f, 0, 0}, {inf, 3, 0}, {inf, 3, 0}, {-inf, 3, 0}, {0.5f, 0, 0}, {10, 0, 0}}};
  const std::array<uint8, 12> expected = {0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
  for(usize axis = 0; axis < 3; ++axis)
  {
    CAPTURE(axis);
    DataStructure data;
    auto* geom = VertexGeom::Create(data, "Combined");
    REQUIRE(geom != nullptr);
    auto* vertices = unit_test::CreateTestDataArray<float32>(data, "Vertices", {points.size()}, {3}, geom->getId());
    for(usize i = 0; i < points.size(); ++i)
    {
      for(usize c = 0; c < 3; ++c)
      {
        (*vertices)[3 * i + (c + axis) % 3] = points[i][c];
      }
    }
    geom->setVertices(*vertices);
    const auto sorted = meshing_utilities::OrderSharedVertices(*geom, std::atomic_bool{false});
    CHECK(meshing_utilities::HasDuplicateVertices(vertices->getDataStoreRef(), sorted));
    // NaNs sort after numbers on their axis; ties retain input index order.
    const std::array<usize, 12> expectedOrderX = {9, 2, 3, 0, 6, 10, 1, 11, 7, 8, 4, 5};
    if(axis == 0)
    {
      CHECK(sorted.ordering == std::vector<IGeometry::MeshIndexType>(expectedOrderX.begin(), expectedOrderX.end()));
    }
    IdentifyDuplicateVerticesFilter filter;
    Arguments args;
    args.insertOrAssign(IdentifyDuplicateVerticesFilter::k_InputGeomPath_Key, std::make_any<DataPath>(DataPath({"Combined"})));
    args.insertOrAssign(IdentifyDuplicateVerticesFilter::k_DuplicateMaskPath_Key, std::make_any<DataPath>(DataPath({"Duplicates"})));
    auto result = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const auto& mask = data.getDataRefAs<UInt8ArrayType>(DataPath({"Duplicates"}));
    for(usize i = 0; i < expected.size(); ++i)
    {
      CAPTURE(i);
      CHECK(mask[i] == expected[i]);
    }
  }
}

TEST_CASE("SimplnxCore::IdentifyDuplicateVerticesFilter: Shared exact cases", "[SimplnxCore][IdentifyDuplicateVerticesFilter][L19]")
{
  unit_test::LoadPlugins();
  DataStructure data;
  auto* vertices = unit_test::CreateTestDataArray<float32>(data, "Vertices", {3}, {3});
  for(usize axis = 0; axis < 3; ++axis)
  {
    CAPTURE(axis);
    const auto alignment = static_cast<meshing_utilities::AxialAlignment>(axis);
    const auto hasDuplicates = [&]() {
      const meshing_utilities::SortedVerticesList sorted = {alignment, meshing_utilities::OrderSharedVerticesAlongAxis(alignment, vertices->getDataStoreRef(), std::atomic_bool{false})};
      return meshing_utilities::HasDuplicateVertices(vertices->getDataStoreRef(), sorted);
    };
    vertices->fill(0);
    (*vertices)[axis] = 0.5f;
    (*vertices)[3 + axis] = 0.5f;
    (*vertices)[3 + (axis + 1) % 3] = 1;
    (*vertices)[6 + axis] = std::nextafter(0.5f, 1.0f);
    CHECK_FALSE(hasDuplicates());
    (*vertices)[6 + axis] = 0.5f;
    CHECK(hasDuplicates());
    (*vertices)[axis] = -0.0f;
    (*vertices)[6 + axis] = +0.0f;
    CHECK(hasDuplicates());
    (*vertices)[axis] = std::numeric_limits<float32>::quiet_NaN();
    (*vertices)[6 + axis] = std::numeric_limits<float32>::quiet_NaN();
    CHECK_FALSE(hasDuplicates());
    (*vertices)[axis] = std::numeric_limits<float32>::infinity();
    (*vertices)[6 + axis] = std::numeric_limits<float32>::infinity();
    CHECK(hasDuplicates());
  }
  const meshing_utilities::SortedVerticesList empty = {meshing_utilities::AxialAlignment::X, {}};
  const meshing_utilities::SortedVerticesList singleton = {meshing_utilities::AxialAlignment::X, {0}};
  CHECK_FALSE(meshing_utilities::HasDuplicateVertices(vertices->getDataStoreRef(), empty));
  CHECK_FALSE(meshing_utilities::HasDuplicateVertices(vertices->getDataStoreRef(), singleton));
  auto resizeResult = vertices->resizeTuples({0});
  SIMPLNX_RESULT_REQUIRE_VALID(resizeResult);
  CHECK(meshing_utilities::OrderSharedVerticesAlongAxis(meshing_utilities::AxialAlignment::X, vertices->getDataStoreRef(), std::atomic_bool{false}).empty());
}

TEST_CASE("SimplnxCore::IdentifyDuplicateVerticesFilter: Cancel after sorting", "[SimplnxCore][IdentifyDuplicateVerticesFilter][L19]")
{
  DataStructure data;
  auto* geom = VertexGeom::Create(data, "Mesh");
  REQUIRE(geom != nullptr);
  auto* vertices = unit_test::CreateTestDataArray<float32>(data, "Vertices", {2}, {3}, geom->getId());
  vertices->fill(0);
  geom->setVertices(*vertices);
  auto* mask = unit_test::CreateTestDataArray<uint8>(data, "Mask", {2}, {1});
  mask->fill(0);
  IdentifyDuplicateVerticesInputValues inputs;
  inputs.target_geometry_path = DataPath({"Mesh"});
  inputs.duplicates_mask_path = DataPath({"Mask"});
  const std::atomic_bool cancel = true;
  const IFilter::MessageHandler handler;
  auto result = IdentifyDuplicateVertices(data, handler, cancel, &inputs)();
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK((*mask)[0] == 0);
  CHECK((*mask)[1] == 0);
}

TEST_CASE("SimplnxCore::IdentifyDuplicateVerticesFilter: Store ordering equivalence", "[SimplnxCore][IdentifyDuplicateVerticesFilter][P19]")
{
  // An OOC-style test double exercises accessor dispatch without requiring a disk-store plugin.
  class AccessorStore : public DataStore<float32>
  {
  public:
    using DataStore<float32>::DataStore;
    IDataStore::StoreType getStoreType() const override
    {
      return IDataStore::StoreType::OutOfCore;
    }
    float32 getValue(usize index) const override
    {
      Reads.fetch_add(1);
      if(std::this_thread::get_id() != Owner)
      {
        WorkerRead.store(true);
      }
      return DataStore<float32>::getValue(index);
    }
    const std::thread::id Owner = std::this_thread::get_id();
    mutable std::atomic_size_t Reads = 0;
    mutable std::atomic_bool WorkerRead = false;
  };
  constexpr usize k_Count = 3072;
  DataStore<float32> resident({k_Count}, {3}, 0);
  AccessorStore accessor({k_Count}, {3}, 0);
  std::vector<std::array<float32, 3>> points(k_Count);
  for(usize i = 0; i < k_Count; ++i)
  {
    const usize point = (i * 197) % 257;
    points[i] = {static_cast<float32>(point % 7), static_cast<float32>((point / 7) % 5), static_cast<float32>(point / 35)};
    if(i % 19 == 0)
    {
      points[i][i % 3] = std::numeric_limits<float32>::quiet_NaN();
    }
    if(i % 23 == 0)
    {
      points[i][i % 3] = std::numeric_limits<float32>::infinity();
    }
    if(i % 29 == 0)
    {
      points[i][i % 3] = -std::numeric_limits<float32>::infinity();
    }
    if(i % 11 == 0)
    {
      points[i] = {i % 2 == 0 ? -0.0f : +0.0f, 0, 0};
    }
    for(usize c = 0; c < 3; ++c)
    {
      resident.setValue(3 * i + c, points[i][c]);
      accessor.setValue(3 * i + c, points[i][c]);
    }
  }
  REQUIRE(resident.getStoreType() == IDataStore::StoreType::InMemory);
  REQUIRE(accessor.getStoreType() == IDataStore::StoreType::OutOfCore);
  for(usize axis = 0; axis < 3; ++axis)
  {
    CAPTURE(axis);
    // Independent brute-force rank oracle: count all smaller keys, never sort an expected array.
    // Canonical NaN keys follow numbers; signed zeros compare equal. Index resolves every tie.
    const auto key = [&](usize i) {
      const auto coordinate = [&](usize c) {
        const float32 value = points[i][(axis + c) % 3];
        return std::pair{std::isnan(value), std::isnan(value) ? 0.0f : value};
      };
      return std::tuple{coordinate(0), coordinate(1), coordinate(2), i};
    };
    std::vector<IGeometry::MeshIndexType> expected(k_Count);
    for(usize i = 0; i < k_Count; ++i)
    {
      usize rank = 0;
      const auto current = key(i);
      for(usize j = 0; j < k_Count; ++j)
      {
        rank += key(j) < current ? 1 : 0;
      }
      expected[rank] = i;
    }
    const auto alignment = static_cast<meshing_utilities::AxialAlignment>(axis);
    const std::atomic_bool cancel = false;
    const auto fast = meshing_utilities::OrderSharedVerticesAlongAxis(alignment, resident, cancel);
    const auto serial = meshing_utilities::OrderSharedVerticesAlongAxis(alignment, accessor, cancel);
    CHECK(fast == expected);
    CHECK(serial == expected);
    CHECK(accessor.Reads.load() > 0);
    CHECK_FALSE(accessor.WorkerRead.load());
  }

  // A small input can finish on one thread even in a parallel sort.
  // This larger input makes worker threads read the store if the accessor path ever becomes parallel.
  constexpr usize k_LargeCount = 131072;
  DataStore<float32> largeResident({k_LargeCount}, {3}, 0);
  AccessorStore largeAccessor({k_LargeCount}, {3}, 0);
  for(usize i = 0; i < 3 * k_LargeCount; ++i)
  {
    const auto value = static_cast<float32>((i * 7919) % 1021);
    largeResident.setValue(i, value);
    largeAccessor.setValue(i, value);
  }
  const std::atomic_bool cancel = false;
  const auto largeFast = meshing_utilities::OrderSharedVerticesAlongAxis(meshing_utilities::AxialAlignment::X, largeResident, cancel);
  const auto largeSerial = meshing_utilities::OrderSharedVerticesAlongAxis(meshing_utilities::AxialAlignment::X, largeAccessor, cancel);
  CHECK(largeSerial == largeFast);
  CHECK(largeAccessor.Reads.load() > 0);
  CHECK_FALSE(largeAccessor.WorkerRead.load());
}

TEST_CASE("SimplnxCore::IdentifyDuplicateVerticesFilter: Ordering uses the widest axis", "[SimplnxCore][IdentifyDuplicateVerticesFilter][L19]")
{
  struct Case
  {
    std::vector<std::array<float32, 3>> points;
    meshing_utilities::AxialAlignment axis;
    std::vector<IGeometry::MeshIndexType> ordering;
  };
  // Expected orders are written by hand from the key (widest axis, next axis, axis after that, input index).
  // An X-first order would give {0, 1}, {2, 0, 1} and {0, 1, 2} for the first three cases.
  const auto testCase = GENERATE(Case{{{0, 10, 0}, {1, 0, 0}}, meshing_utilities::AxialAlignment::Y, {1, 0}},
                                 // Y ties for v1 and v2, then Z ties, then X puts v2 first.
                                 Case{{{0, 10, 0}, {1, 0, 0}, {0, 0, 0}}, meshing_utilities::AxialAlignment::Y, {2, 1, 0}},
                                 // Z is primary, then X: v1 and v2 tie on Z, and X puts v2 (X=0) before v1 (X=1).
                                 Case{{{0, 1, 10}, {1, 0, 0}, {0, 1, 0}}, meshing_utilities::AxialAlignment::Z, {2, 1, 0}},
                                 // X and Y have the same extent; X is the first axis and wins the tie.
                                 Case{{{0, 5, 0}, {5, 0, 0}}, meshing_utilities::AxialAlignment::X, {0, 1}});
  DataStructure data;
  auto* geom = VertexGeom::Create(data, "Mesh");
  REQUIRE(geom != nullptr);
  auto* vertices = unit_test::CreateTestDataArray<float32>(data, "Vertices", {testCase.points.size()}, {3}, geom->getId());
  REQUIRE(vertices != nullptr);
  for(usize i = 0; i < testCase.points.size(); ++i)
  {
    for(usize c = 0; c < 3; ++c)
    {
      (*vertices)[3 * i + c] = testCase.points[i][c];
    }
  }
  geom->setVertices(*vertices);
  const auto sorted = meshing_utilities::OrderSharedVertices(*geom, std::atomic_bool{false});
  CHECK(sorted.axis == testCase.axis);
  CHECK(sorted.ordering == testCase.ordering);
}

TEST_CASE("SimplnxCore::IdentifyDuplicateVerticesFilter: Serial ordering stops after cancel", "[SimplnxCore][IdentifyDuplicateVerticesFilter][P19]")
{
  // An OOC-style test double that requests cancel when a chosen number of reads is reached.
  class CancelingStore : public DataStore<float32>
  {
  public:
    using DataStore<float32>::DataStore;
    IDataStore::StoreType getStoreType() const override
    {
      return IDataStore::StoreType::OutOfCore;
    }
    float32 getValue(usize index) const override
    {
      if(++Reads == CancelAtRead && CancelPtr != nullptr)
      {
        CancelPtr->store(true);
      }
      return DataStore<float32>::getValue(index);
    }
    mutable usize Reads = 0;
    usize CancelAtRead = 0;
    std::atomic_bool* CancelPtr = nullptr;
  };
  constexpr usize k_Count = 10000;
  CancelingStore store({k_Count}, {3}, 0);
  for(usize i = 0; i < k_Count; ++i)
  {
    // Distinct X values in a scrambled order; Y and Z are zero.
    store.setValue(3 * i, static_cast<float32>((i * 7919) % 10007));
  }

  std::atomic_bool cancel = false;
  const auto complete = meshing_utilities::OrderSharedVerticesAlongAxis(meshing_utilities::AxialAlignment::X, store, cancel);
  const usize totalReads = store.Reads;
  REQUIRE(std::ranges::is_sorted(complete, [&store](auto lhs, auto rhs) { return store.DataStore<float32>::getValue(3 * lhs) < store.DataStore<float32>::getValue(3 * rhs); }));

  // A request during the first short runs, and two during the merge passes.
  const usize cancelAtRead = GENERATE_COPY(usize{20}, totalReads / 2, totalReads * 9 / 10);
  CAPTURE(totalReads, cancelAtRead);
  store.Reads = 0;
  store.CancelAtRead = cancelAtRead;
  store.CancelPtr = &cancel;
  const auto canceled = meshing_utilities::OrderSharedVerticesAlongAxis(meshing_utilities::AxialAlignment::X, store, cancel);
  REQUIRE(cancel.load());
  // The sort checks cancel at least every 1024 comparisons, and each comparison reads at most six values.
  CHECK(store.Reads - cancelAtRead <= 6 * 1024);
  CHECK(store.Reads < totalReads);
  auto permutation = canceled;
  std::ranges::sort(permutation);
  std::vector<IGeometry::MeshIndexType> identity(k_Count);
  std::iota(identity.begin(), identity.end(), 0);
  CHECK(permutation == identity);
}
