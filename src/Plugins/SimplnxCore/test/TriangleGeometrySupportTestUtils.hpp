#pragma once

#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace nx::core
{
class Arguments;
class IFilter;

namespace triangle_geometry_support_test
{
inline const DataPath k_MeshGeomPath({"Triangles"});
inline const DataPath k_MeshFacePath = k_MeshGeomPath.createChildPath("FaceData");
using SupportListType = TriangleGeom::ElementDynamicListType;
using SupportIndexType = IGeometry::MeshIndexType;

enum class SupportKind
{
  VertexIncidence,
  FaceNeighbors
};

inline constexpr int32 k_InjectedError = -56991;
// A selected bulk read or resize fails after the test installs this store.
template <typename T>
class InjectedFailureStore : public DataStore<T>
{
public:
  using DataStore<T>::DataStore;
  ~InjectedFailureStore() noexcept override = default;
  InjectedFailureStore(const InjectedFailureStore&) = delete;
  InjectedFailureStore(InjectedFailureStore&&) = delete;
  InjectedFailureStore& operator=(const InjectedFailureStore&) = delete;
  InjectedFailureStore& operator=(InjectedFailureStore&&) = delete;

  bool reject_resize = false;
  usize failing_read = 0;
  mutable std::vector<std::pair<usize, usize>> reads;

  Result<> resizeTuples(const ShapeType& shape) override
  {
    return reject_resize ? MakeErrorResult(k_InjectedError, "injected resize failure") : DataStore<T>::resizeTuples(shape);
  }

  Result<> copyIntoBuffer(usize start, nonstd::span<T> buffer) const override
  {
    reads.emplace_back(start, buffer.size());
    return reads.size() == failing_read ? MakeErrorResult(k_InjectedError, "injected face read failure") : DataStore<T>::copyIntoBuffer(start, buffer);
  }
};

struct SupportSnapshot
{
  std::optional<DataObject::IdType> id;
  std::optional<DataObject::IdType> association;
  std::weak_ptr<const SupportListType> object;
  std::vector<DataPath> paths;
  std::vector<std::vector<SupportIndexType>> lists;
};

/** @brief Records the geometry association, object identity, paths and list values without extending the object's lifetime. */
SupportSnapshot CaptureSupportSnapshot(const DataStructure& dataStructure, SupportKind kind);
void RequireSupportSnapshot(const DataStructure& dataStructure, SupportKind kind, const SupportSnapshot& expected);
void CreateSupportData(DataStructure& dataStructure, SupportKind kind, const std::vector<std::vector<SupportIndexType>>& lists, bool associate = true);

template <typename T>
DataArray<T>& CreateSupportFixtureArray(DataStructure& dataStructure, const DataPath& path, usize tuples, usize components, DataObject::IdType parent)
{
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, path, {tuples}, {components});
  REQUIRE(store != nullptr);
  store->fill(T{});
  auto* arrayPtr = DataArray<T>::Create(dataStructure, path.getTargetName(), std::move(store), parent);
  REQUIRE(arrayPtr != nullptr);
  return *arrayPtr;
}

void ApplySupportFixtureActions(DataStructure& dataStructure, const IFilter& filter, const Arguments& args);
void RequireInjectedFailure(const Result<>& result, const std::string& message);
void RequireSupportFixtureOocStores(const DataStructure& dataStructure, const std::vector<DataPath>& paths);

/** @brief Keeps the saved DREAM3D file separate from the backing stores and removes it after the test. */
class SupportSaveFile
{
public:
  explicit SupportSaveFile(const std::string& label);
  ~SupportSaveFile() noexcept;
  SupportSaveFile(const SupportSaveFile&) = delete;
  SupportSaveFile(SupportSaveFile&&) = delete;
  SupportSaveFile& operator=(const SupportSaveFile&) = delete;
  SupportSaveFile& operator=(SupportSaveFile&&) = delete;

  const std::filesystem::path path;
};
} // namespace triangle_geometry_support_test
} // namespace nx::core
