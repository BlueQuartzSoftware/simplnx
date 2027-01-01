#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/ScalarData.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/UnitTest/FailCloseVfd.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"
#include "simplnx/unit_test/simplnx_test_dirs.hpp"

#include <catch2/catch.hpp>
#include <hdf5.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
struct HandleFixtureFile
{
  fs::path path;

  /** @brief Owns cleanup of the fixture path. */
  explicit HandleFixtureFile(fs::path filePath)
  : path(std::move(filePath))
  {
  }

  HandleFixtureFile(const HandleFixtureFile&) = delete;
  HandleFixtureFile& operator=(const HandleFixtureFile&) = delete;
  HandleFixtureFile(HandleFixtureFile&&) = delete;
  HandleFixtureFile& operator=(HandleFixtureFile&&) = delete;

  ~HandleFixtureFile() noexcept
  {
    std::error_code error;
    fs::remove(path, error);
  }
};

HandleFixtureFile MakeWrapperFixture(const std::string& name)
{
  const fs::path directory{unit_test::k_BinaryTestOutputDir.view()};
  fs::create_directories(directory);
  return HandleFixtureFile{directory / name};
}

class FileOwnershipProbe : public hdf5::H5FileIO
{
public:
  explicit FileOwnershipProbe(hdf5::H5FileIO&& file)
  : H5FileIO(std::move(file))
  {
  }

  /** @brief Adopts the native test file after its path has been stored successfully. */
  FileOwnershipProbe(const fs::path& path, hdf5::FileIdHandle& file)
  : H5FileIO(path, file.get())
  {
    file.release();
  }

  using H5FileIO::isOpen;
};

class DatasetOwnershipProbe : public hdf5::H5DatasetIO
{
public:
  using H5DatasetIO::H5DatasetIO;
  using H5DatasetIO::isOpen;
};

herr_t CountHdf5Errors(hid_t /*errorStack*/, void* count)
{
  ++*static_cast<int*>(count);
  return 0;
}

struct CloseObservations
{
  usize attempts = 0;
  usize locked = 0;
};

/** @brief Records lock ownership on the HDF5 calling thread using a mutex probe from a different thread. */
herr_t ObserveCloseError(hid_t /*errorStack*/, void* data) noexcept
{
  auto& counts = *static_cast<CloseObservations*>(data);
  ++counts.attempts;
  try
  {
    const bool locked = std::async(std::launch::async, [] {
                          const std::unique_lock probe(hdf5::support::ApiLock(), std::try_to_lock);
                          return !probe.owns_lock();
                        }).get();
    if(locked)
    {
      ++counts.locked;
    }
  } catch(...)
  {
    // Leave the attempt uncounted as locked if the observer could not run.
    return -1;
  }
  return 0;
}

/** @brief Installs a test error handler and restores the previous handler and its data on scope exit. */
auto InstallErrorHandler(H5E_auto2_t handler, void* data)
{
  const std::lock_guard lock(hdf5::support::ApiLock());
  H5E_auto2_t previousHandlerPtr = nullptr;
  void* previousDataPtr = nullptr;
  REQUIRE(H5Eget_auto2(H5E_DEFAULT, &previousHandlerPtr, &previousDataPtr) >= 0);
  REQUIRE(H5Eset_auto2(H5E_DEFAULT, handler, data) >= 0);
  return MakeScopeGuard([previousHandlerPtr, previousDataPtr]() noexcept {
    const std::lock_guard restoreLock(hdf5::support::ApiLock());
    H5Eset_auto2(H5E_DEFAULT, previousHandlerPtr, previousDataPtr);
  });
}

void CheckClosed(auto& handle)
{
  const hid_t raw = handle.get();
  REQUIRE(H5Iis_valid(raw) > 0);
  REQUIRE(handle.close() >= 0);
  REQUIRE(H5Iis_valid(raw) == 0);
}
} // namespace

TEST_CASE("H5IdHandle: release gives up ownership without closing", "[simplnx][HDF5][H5IdHandle]")
{
  const hid_t raw = H5Screate(H5S_SCALAR);
  {
    hdf5::DataspaceIdHandle handle{raw};
    REQUIRE(handle.release() == raw);
    REQUIRE_FALSE(handle.isValid());
    REQUIRE(handle.get() == H5I_INVALID_HID);
  }
  REQUIRE(H5Iis_valid(raw) > 0);
  {
    const hdf5::DataspaceIdHandle owner{raw};
  }
  REQUIRE(H5Iis_valid(raw) == 0);
}

TEST_CASE("H5IdHandle: close closes once", "[simplnx][HDF5][H5IdHandle]")
{
  const hid_t raw = H5Screate(H5S_SCALAR);
  hdf5::DataspaceIdHandle handle{raw};
  REQUIRE(H5Iis_valid(raw) > 0);
  REQUIRE(handle.close() >= 0);
  REQUIRE_FALSE(handle.isValid());
  REQUIRE(H5Iis_valid(raw) == 0);
  REQUIRE(handle.close() == 0);
}

TEST_CASE("H5IdHandle: invalid ids are never closed", "[simplnx][HDF5][H5IdHandle]")
{
  const auto checkEmpty = [](hdf5::DataspaceIdHandle handle) {
    REQUIRE_FALSE(handle.isValid());
    REQUIRE(handle.get() == H5I_INVALID_HID);
    REQUIRE(handle.close() == 0);
  };
  checkEmpty(hdf5::DataspaceIdHandle{});
  checkEmpty(hdf5::DataspaceIdHandle{-1});
  checkEmpty(hdf5::DataspaceIdHandle{0});
}

TEST_CASE("H5IdHandle: move construction transfers ownership", "[simplnx][HDF5][H5IdHandle]")
{
  const hid_t raw = H5Screate(H5S_SCALAR);
  hdf5::DataspaceIdHandle source{raw};
  const hdf5::DataspaceIdHandle target{std::move(source)};
  REQUIRE_FALSE(source.isValid()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move): a moved handle is empty.
  REQUIRE(target.get() == raw);
  REQUIRE(H5Iis_valid(raw) > 0);
}

TEST_CASE("H5IdHandle: move assignment closes the replaced id", "[simplnx][HDF5][H5IdHandle]")
{
  const hid_t aRaw = H5Screate(H5S_SCALAR);
  hdf5::DataspaceIdHandle a{aRaw};
  const hid_t bRaw = H5Screate(H5S_SCALAR);
  hdf5::DataspaceIdHandle b{bRaw};
  REQUIRE(H5Iis_valid(bRaw) > 0);
  b = std::move(a);
  REQUIRE_FALSE(a.isValid()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move): a moved handle is empty.
  REQUIRE(b.get() == aRaw);
  REQUIRE(H5Iis_valid(aRaw) > 0);
  REQUIRE(H5Iis_valid(bRaw) == 0);
}

TEST_CASE("H5IdHandle: self move assignment keeps the id", "[simplnx][HDF5][H5IdHandle]")
{
  const hid_t raw = H5Screate(H5S_SCALAR);
  hdf5::DataspaceIdHandle a{raw};
  auto& same = a;
  a = std::move(same);
  REQUIRE(a.get() == raw);
  REQUIRE(H5Iis_valid(raw) > 0);
}

TEST_CASE("H5IdHandle: every named handle closes its kind of id", "[simplnx][HDF5][H5IdHandle]")
{
  const auto fixture = MakeWrapperFixture("H5IdHandleTest.h5");
  hdf5::FileIdHandle file{H5Fcreate(fixture.path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
  REQUIRE(file.isValid());
  hdf5::GroupIdHandle group{H5Gcreate(file.get(), "group", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT)};
  REQUIRE(group.isValid());
  hdf5::DataspaceIdHandle space{H5Screate(H5S_SCALAR)};
  REQUIRE(space.isValid());
  hdf5::DatatypeIdHandle type{H5Tcopy(H5T_NATIVE_INT)};
  REQUIRE(type.isValid());
  hdf5::PropertyListIdHandle properties{H5Pcreate(H5P_DATASET_CREATE)};
  REQUIRE(properties.isValid());
  hdf5::DatasetIdHandle dataset{H5Dcreate(group.get(), "dataset", type.get(), space.get(), H5P_DEFAULT, properties.get(), H5P_DEFAULT)};
  REQUIRE(dataset.isValid());
  hdf5::AttributeIdHandle attribute{H5Acreate(dataset.get(), "attribute", type.get(), space.get(), H5P_DEFAULT, H5P_DEFAULT)};

  CheckClosed(attribute);
  CheckClosed(dataset);
  CheckClosed(properties);
  CheckClosed(type);
  CheckClosed(space);
  CheckClosed(group);
  CheckClosed(file);
}

TEST_CASE("H5ErrorPrintingGuard: silences errors and restores the previous handler", "[simplnx][HDF5][H5ErrorPrintingGuard]")
{
  const auto fixture = MakeWrapperFixture("H5ErrorPrintingGuard.h5");
  const auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());

  int count = 0;
  const auto restoreHandler = InstallErrorHandler(CountHdf5Errors, &count);
  {
    const hdf5::H5ErrorPrintingGuard printingGuard;
    REQUIRE(H5Dopen(file.getId(), "missing", H5P_DEFAULT) < 0);
    REQUIRE(count == 0);
  }
  REQUIRE(H5Dopen(file.getId(), "missing", H5P_DEFAULT) < 0);
  REQUIRE(count == 1);
}

TEST_CASE("HDF5 wrappers: probing missing objects reports no HDF5 error", "[simplnx][HDF5][H5DatasetIO][H5ContainerIO]")
{
  const auto fixture = MakeWrapperFixture("H5MissingDataset.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());

  int count = 0;
  const auto restoreHandler = InstallErrorHandler(CountHdf5Errors, &count);

  SECTION("H5DatasetIO::open probes a missing dataset")
  {
    const hdf5::H5DatasetIO dataset(file.getId(), "missing");
    REQUIRE(dataset.getId() < 0);
    REQUIRE(count == 0);
  }

  SECTION("H5ContainerIO::getObjectType probes a missing group")
  {
    REQUIRE_FALSE(file.openGroup("missingGroup").isValid());
    REQUIRE(count == 0);
  }

  SECTION("H5ObjectIO::readScalarAttribute probes a missing attribute")
  {
    const auto group = file.createGroup("existingGroup");
    REQUIRE(group.isValid());
    REQUIRE(count == 0);
    const auto result = group.readScalarAttribute<int32>("missingAttribute");
    REQUIRE(result.invalid());
    REQUIRE(count == 0);
  }
}

TEST_CASE("H5ContainerIO: file and group moves preserve marker location and ownership", "[simplnx][HDF5][H5FileIO][H5GroupIO]")
{
  const auto sourceFixture = MakeWrapperFixture("ContainerMoveSource.h5");
  const auto targetFixture = MakeWrapperFixture("ContainerMoveTarget.h5");
  const bool assign = GENERATE(false, true);
  const bool group = GENERATE(false, true);
  CAPTURE(assign, group);

  auto exerciseMove = [&]<class WrapperT>(WrapperT& source, WrapperT& previous) {
    REQUIRE(source.isValid());
    REQUIRE(previous.isValid());
    const hid_t sourceId = source.getId();
    const hid_t previousId = previous.getId();
    {
      const std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
      REQUIRE(H5Iis_valid(sourceId) > 0);
      REQUIRE(H5Iis_valid(previousId) > 0);
    }
    const auto name = source.getNamePath();
    const auto parentId = source.getParentId();
    std::optional<WrapperT> destination;
    if(assign)
    {
      destination.emplace(std::move(previous));
      *destination = std::move(source);
      const std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
      REQUIRE(H5Iis_valid(previousId) == 0);
    }
    else
    {
      destination.emplace(std::move(source));
      REQUIRE(previous.getId() == previousId);
    }
    REQUIRE_FALSE(source.isValid()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move): the source no longer owns the id.
    WrapperT& self = *destination;
    *destination = std::move(self);
    REQUIRE(destination->getId() == sourceId);
    REQUIRE(destination->getFilePath() == sourceFixture.path);
    REQUIRE(destination->getNamePath() == name);
    REQUIRE(destination->getParentId() == parentId);
    const auto written = destination->writeScalarAttribute("marker", int32{73});
    SIMPLNX_RESULT_REQUIRE_VALID(written);
    const auto closed = destination->close();
    SIMPLNX_RESULT_REQUIRE_VALID(closed);
    const std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
    REQUIRE(H5Iis_valid(sourceId) == 0);
  };

  {
    auto sourceFile = hdf5::H5FileIO::WriteFile(sourceFixture.path);
    auto targetFile = hdf5::H5FileIO::WriteFile(targetFixture.path);
    if(group)
    {
      auto source = sourceFile.createGroup("source");
      auto target = targetFile.createGroup("target");
      exerciseMove(source, target);
    }
    else
    {
      exerciseMove(sourceFile, targetFile);
    }
    const auto sourceClosed = sourceFile.close();
    SIMPLNX_RESULT_REQUIRE_VALID(sourceClosed);
    const auto targetClosed = targetFile.close();
    SIMPLNX_RESULT_REQUIRE_VALID(targetClosed);
  }

  const auto sourceFile = hdf5::H5FileIO::ReadFile(sourceFixture.path);
  const auto targetFile = hdf5::H5FileIO::ReadFile(targetFixture.path);
  REQUIRE(sourceFile.isValid());
  REQUIRE(targetFile.isValid());
  auto checkMarker = [](const hdf5::H5ContainerIO& source, const hdf5::H5ContainerIO& target) {
    REQUIRE(source.isValid());
    REQUIRE(target.isValid());
    const auto value = source.readScalarAttribute<int32>("marker");
    SIMPLNX_RESULT_REQUIRE_VALID(value);
    REQUIRE(value.value() == 73);
    REQUIRE_FALSE(target.hasAttribute("marker"));
  };
  if(group)
  {
    checkMarker(sourceFile.openGroup("source"), targetFile.openGroup("target"));
    REQUIRE_FALSE(sourceFile.hasAttribute("marker"));
    REQUIRE_FALSE(targetFile.hasAttribute("marker"));
  }
  else
  {
    checkMarker(sourceFile, targetFile);
  }
}

TEST_CASE("H5ContainerIO: navigate from a file or a group", "[simplnx][HDF5][H5ContainerIO]")
{
  const auto fixture = MakeWrapperFixture("ContainerNavigation.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  auto parent = file.createGroup("parent");
  auto navigate = [](hdf5::H5ContainerIO& container, int32 marker) {
    const std::vector<int32> expected{marker};
    {
      auto child = container.createGroup("child");
      REQUIRE(child.isValid());
      auto dataset = container.createDataset("values");
      const auto written = dataset.writeSpan<int32>({1}, expected);
      SIMPLNX_RESULT_REQUIRE_VALID(written);
    }
    const auto& reader = std::as_const(container);
    REQUIRE(reader.openGroup("child").isValid());
    REQUIRE(reader.openDataset("values").readAsVector<int32>() == expected);
  };
  navigate(file, 13);
  navigate(parent, 29);
  REQUIRE(file.openDataset("values").readAsVector<int32>() == std::vector<int32>{13});
  REQUIRE(file.openGroup("parent").openDataset("values").readAsVector<int32>() == std::vector<int32>{29});
  const auto parentClosed = parent.close();
  SIMPLNX_RESULT_REQUIRE_VALID(parentClosed);
  const auto fileClosed = file.close();
  SIMPLNX_RESULT_REQUIRE_VALID(fileClosed);
}

TEST_CASE("H5DatasetIO: a moved-from wrapper does not close the moved id", "[simplnx][HDF5][H5DatasetIO]")
{
  const auto fixture = MakeWrapperFixture("DatasetMove.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());
  std::optional<hdf5::H5DatasetIO> target;
  hid_t datasetId = H5I_INVALID_HID;
  {
    auto source = file.createDataset("data");
    const std::vector<int32> values = {42};
    REQUIRE(source.writeSpan<int32>({1}, values).valid());
    datasetId = source.getId();
    target.emplace(std::move(source));
  }
  REQUIRE(H5Iis_valid(datasetId) > 0);
  REQUIRE(target->getId() == datasetId);
  target.reset();
  REQUIRE(H5Iis_valid(datasetId) == 0);
}

TEST_CASE("H5DatasetIO: releaseId gives up ownership", "[simplnx][HDF5][H5DatasetIO]")
{
  const auto fixture = MakeWrapperFixture("DatasetRelease.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());
  hid_t datasetId = H5I_INVALID_HID;
  {
    DatasetOwnershipProbe dataset(file.getId(), "data");
    const std::vector<int32> values = {42};
    REQUIRE(dataset.writeSpan<int32>({1}, values).valid());
    datasetId = dataset.getId();
    REQUIRE(dataset.releaseId() == datasetId);
    REQUIRE_FALSE(dataset.isOpen());
    REQUIRE(dataset.releaseId() == H5I_INVALID_HID);
  }
  const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
  hdf5::DatasetIdHandle owner{datasetId};
  REQUIRE(H5Iis_valid(owner.get()) > 0);
}

TEST_CASE("H5FileIO: closing or releasing a reader cannot reopen the path for writing", "[simplnx][HDF5][H5FileIO]")
{
  const auto fixture = MakeWrapperFixture("ClosedReader.h5");
  auto writer = hdf5::H5FileIO::WriteFile(fixture.path);
  REQUIRE(writer.isValid());
  const auto written = writer.writeStringAttribute("marker", "original");
  SIMPLNX_RESULT_REQUIRE_VALID(written);
  const auto closed = writer.close();
  SIMPLNX_RESULT_REQUIRE_VALID(closed);

  auto reader = hdf5::H5FileIO::ReadFile(fixture.path);
  REQUIRE(reader.isValid());
  SECTION("closed")
  {
    const auto result = reader.close();
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  SECTION("released")
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    hdf5::FileIdHandle owner{reader.releaseId()};
    REQUIRE(owner.isValid());
    REQUIRE(owner.close() >= 0);
  }
  REQUIRE(reader.getId() == H5I_INVALID_HID);
  const auto overwrite = reader.writeStringAttribute("marker", "changed");
  SIMPLNX_RESULT_REQUIRE_INVALID(overwrite);
  REQUIRE(overwrite.errors().front().code == -20635);
  const auto scalar = reader.writeScalarAttribute<int32>("scalar", 7);
  SIMPLNX_RESULT_REQUIRE_INVALID(scalar);
  REQUIRE(scalar.errors().front().code == -20633);
  const auto vector = reader.writeVectorAttribute<int32>("vector", {1, 2});
  SIMPLNX_RESULT_REQUIRE_INVALID(vector);
  REQUIRE(vector.errors().front().code == -20634);
  REQUIRE_FALSE(reader.hasAttribute("marker"));
  REQUIRE_FALSE(reader.isValid());
  auto check = hdf5::H5FileIO::ReadFile(fixture.path);
  const auto marker = check.readStringAttribute("marker");
  SIMPLNX_RESULT_REQUIRE_VALID(marker);
  REQUIRE(marker.value() == "original");
}

TEST_CASE("H5DatasetIO: duplicate string writes preserve the original owner", "[simplnx][HDF5][H5DatasetIO]")
{
  const auto fixture = MakeWrapperFixture("StringDatasetOwnership.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  auto dataset = file.createDataset("strings");
  const auto written = dataset.writeVectorOfStrings({"first"});
  SIMPLNX_RESULT_REQUIRE_VALID(written);
  const hid_t original = dataset.getId();
  REQUIRE(original > 0);
  const auto duplicate = dataset.writeVectorOfStrings({"second"});
  SIMPLNX_RESULT_REQUIRE_INVALID(duplicate);
  REQUIRE(duplicate.errors().front().code == -20614);
  REQUIRE(dataset.getId() == original);
  const auto datasetClose = dataset.close();
  SIMPLNX_RESULT_REQUIRE_VALID(datasetClose);
  const auto fileClose = file.close();
  SIMPLNX_RESULT_REQUIRE_VALID(fileClose);
}

#if SIMPLNX_BUILD_TESTS
TEST_CASE("HDF5 GetDatasetType reports a failed close and releases both identifiers", "[simplnx][HDF5][H5IdHandle]")
{
  const auto fixture = MakeWrapperFixture("DatasetTypeClose.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  auto dataset = file.createDataset("values");
  const auto created = dataset.createEmptyDataset<int32>({2});
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const auto closed = dataset.close();
  SIMPLNX_RESULT_REQUIRE_VALID(closed);
  const auto fileId = file.getId();
  const auto reset = MakeScopeGuard([]() noexcept { hdf5::FailNextIdCloseForTesting(H5I_BADID); });
  hdf5::FailNextIdCloseForTesting(H5I_DATASET);
  const hid_t returnedId = hdf5::support::GetDatasetType(fileId, "values");
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::DatatypeIdHandle returnedType{returnedId};
    REQUIRE(returnedId < 0);
    REQUIRE(H5Fget_obj_count(fileId, H5F_OBJ_ALL) == 1);
  }
  const auto fileClose = file.close();
  SIMPLNX_RESULT_REQUIRE_VALID(fileClose);
}
#endif

TEST_CASE("HDF5 group attributes accept paths with a trailing slash", "[simplnx][HDF5][H5ObjectIO]")
{
  const auto fixture = MakeWrapperFixture("GroupPathAttributes.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());
  {
    auto group = file.createGroup("g");
    const auto numeric = group.writeScalarAttribute<int32>("answer", 42);
    SIMPLNX_RESULT_REQUIRE_VALID(numeric);
    const auto text = group.writeStringAttribute("label", "ok");
    SIMPLNX_RESULT_REQUIRE_VALID(text);
  }

  const std::string path = GENERATE("g", "g/", "/g/");
  CAPTURE(path);
  const auto group = file.openGroup(path);
  REQUIRE(group.isValid());
  const auto answer = group.readScalarAttribute<int32>("answer");
  SIMPLNX_RESULT_REQUIRE_VALID(answer);
  CHECK(answer.value() == 42);
  const auto label = group.readStringAttribute("label");
  SIMPLNX_RESULT_REQUIRE_VALID(label);
  CHECK(label.value() == "ok");
  const auto missingNumbers = group.readVectorAttribute<int32>("missing");
  SIMPLNX_RESULT_REQUIRE_INVALID(missingNumbers);
  const auto missingText = group.readStringAttribute("missing");
  SIMPLNX_RESULT_REQUIRE_INVALID(missingText);
  REQUIRE(missingText.errors().size() == 1);
  CHECK(missingText.errors().front().code == -445);
}

TEST_CASE("HDF5 DataStructureReader accepts equivalent group paths", "[simplnx][HDF5][DataStructureReader]")
{
  Application::GetOrCreateInstance();
  const auto fixture = MakeWrapperFixture("GroupPathStructure.h5");
  DataStructure original;
  REQUIRE(DataGroup::Create(original, "Child") != nullptr);
  const auto written = hdf5::DataStructureWriter::WriteFile(original, fixture.path);
  SIMPLNX_RESULT_REQUIRE_VALID(written);
  const auto file = hdf5::H5FileIO::ReadFile(fixture.path);
  const std::string path = GENERATE("DataStructure", "DataStructure/", "/DataStructure/");
  CAPTURE(path);
  const auto group = file.openGroup(path);
  REQUIRE(group.isValid());
  hdf5::DataStructureReader reader;
  const auto loaded = reader.readGroup(group, false);
  SIMPLNX_RESULT_REQUIRE_VALID(loaded);
  CHECK(loaded.value().getNextId() == original.getNextId());
  CHECK(loaded.value().containsData(DataPath({"Child"})));
}

TEST_CASE("HDF5 auxiliary metadata cannot redirect a hard link", "[simplnx][HDF5][DataStructureWriter]")
{
  Application::GetOrCreateInstance();
  const auto fixture = MakeWrapperFixture("AuxiliaryMetadata.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  auto first = file.createGroup("First");
  auto second = file.createGroup("Second");
  DataStructure original;
  const auto* groupPtr = DataGroup::Create(original, "Shared");
  REQUIRE(groupPtr != nullptr);
  hdf5::DataStructureWriter writer;
  const auto written = writer.writeDataObject(groupPtr, first);
  SIMPLNX_RESULT_REQUIRE_VALID(written);

  // A NeighborList writes its auxiliary counts from a separate DataStructure.
  DataStructure temporary;
  const auto* countsPtr = ScalarData<int32>::Create(temporary, "Counts", 0);
  REQUIRE(countsPtr != nullptr);
  REQUIRE(countsPtr->getId() == groupPtr->getId());
  auto counts = first.createDataset("Counts");
  const auto created = counts.createEmptyDataset<int32>({1});
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const auto metadata = writer.writeObjectAttributes(*countsPtr, counts, false);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  const auto importable = counts.readScalarAttribute<int32>("Importable");
  SIMPLNX_RESULT_REQUIRE_VALID(importable);
  CHECK(importable.value() == 0);

  const auto linked = writer.writeDataObject(groupPtr, second);
  SIMPLNX_RESULT_REQUIRE_VALID(linked);
  CHECK(second.isGroup("Shared"));
  CHECK_FALSE(second.exists("Counts"));
}

#if SIMPLNX_BUILD_TESTS
TEST_CASE("HDF5 writers propagate required metadata close failures", "[simplnx][HDF5][DataStructureWriter]")
{
  Application::GetOrCreateInstance();
  const auto fixture = MakeWrapperFixture("MetadataClose.h5");
  const auto disarm = MakeScopeGuard([]() noexcept { hdf5::FailNextIdCloseForTesting(H5I_BADID); });
  DataStructure structure;

  SECTION("NextObjectId is required even for an empty structure")
  {
    hdf5::FailNextIdCloseForTesting(H5I_ATTR);
    const auto result = hdf5::DataStructureWriter::WriteFile(structure, fixture.path);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors().front().code == -20630);
    CHECK_THAT(result.errors().front().message, Catch::Matchers::Contains("NextObjectId"));
  }

  SECTION("TupleDims is required before writing an attribute matrix")
  {
    const auto* matrixPtr = AttributeMatrix::Create(structure, "AM", TupleShapeType({1}));
    REQUIRE(matrixPtr != nullptr);
    auto file = hdf5::H5FileIO::WriteFile(fixture.path);
    hdf5::DataStructureWriter writer;
    hdf5::FailNextIdCloseForTesting(H5I_ATTR);
    const auto result = writer.writeDataObject(matrixPtr, file);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors().front().code == -20631);
    CHECK_THAT(result.errors().front().message, Catch::Matchers::Contains("TupleDims"));
  }

  SECTION("A failed final close prevents linking to the incomplete dataset")
  {
    const auto* scalarPtr = ScalarData<int32>::Create(structure, "Value", 42);
    REQUIRE(scalarPtr != nullptr);
    auto file = hdf5::H5FileIO::WriteFile(fixture.path);
    auto first = file.createGroup("First");
    auto second = file.createGroup("Second");
    hdf5::DataStructureWriter writer;
    hdf5::FailNextIdCloseForTesting(H5I_DATASET);
    const auto failure = writer.writeDataObject(scalarPtr, first);
    SIMPLNX_RESULT_REQUIRE_INVALID(failure);
    REQUIRE(failure.errors().size() == 1);
    CHECK(failure.errors().front().code == -20622);

    const auto marker = first.openDataset("Value").writeStringAttribute("Incomplete", "yes");
    SIMPLNX_RESULT_REQUIRE_VALID(marker);
    const auto retry = writer.writeDataObject(scalarPtr, second);
    SIMPLNX_RESULT_REQUIRE_VALID(retry);
    auto dataset = second.openDataset("Value");
    REQUIRE(dataset.exists());
    CHECK_FALSE(dataset.hasAttribute("Incomplete"));
  }

  SECTION("A retry writes the object instead of linking to a failed write")
  {
    const auto* objectPtr = DataGroup::Create(structure, "Child");
    REQUIRE(objectPtr != nullptr);
    auto file = hdf5::H5FileIO::WriteFile(fixture.path);
    auto first = file.createGroup("First");
    auto second = file.createGroup("Second");
    hdf5::DataStructureWriter writer;
    hdf5::FailNextIdCloseForTesting(H5I_ATTR);
    const auto failure = writer.writeDataObject(objectPtr, first);
    SIMPLNX_RESULT_REQUIRE_INVALID(failure);
    REQUIRE(failure.errors().size() == 1);
    CHECK(failure.errors().front().code == -20632);
    CHECK_THAT(failure.errors().front().message, Catch::Matchers::Contains("ObjectType"));
    const auto retry = writer.writeDataObject(objectPtr, second);
    SIMPLNX_RESULT_REQUIRE_VALID(retry);
    const auto child = second.openGroup("Child");
    const auto id = child.readScalarAttribute<DataObject::IdType>("ObjectId");
    SIMPLNX_RESULT_REQUIRE_VALID(id);
    CHECK(id.value() == objectPtr->getId());
    CHECK_FALSE(first.openGroup("Child").hasAttribute("ObjectId"));
  }
}
#endif

TEST_CASE("Attribute writes and reads leave no open ids", "[simplnx][HDF5][H5IdHandle]")
{
  const auto fixture = MakeWrapperFixture("AttributeIdCounts.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());
  auto group = file.createGroup("group");
  REQUIRE(group.isValid());
  auto dataset = group.createDataset("dataset");
  REQUIRE(dataset.createEmptyDataset<int32>({2}).valid());
  const hid_t fileId = file.getId();
  const auto checkAttributes = [fileId](hdf5::H5ObjectIO& object) {
    const std::vector<int32> values{3, 5};
    REQUIRE(object.writeScalarAttribute<int32>("scalar", 7).valid());
    REQUIRE(object.writeVectorAttribute("vector", values).valid());
    REQUIRE(object.writeStringAttribute("string", "value").valid());
    REQUIRE(object.readScalarAttribute<int32>("scalar").value() == 7);
    REQUIRE(object.readVectorAttribute<int32>("vector").value() == values);
    REQUIRE(object.readStringAttribute("string").value() == "value");
    REQUIRE(object.readVectorAttribute<int32>("string").invalid());
    REQUIRE_FALSE(object.getAttributeNameByIndex(0).empty());
    object.deleteAttribute("scalar");
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    REQUIRE(H5Fget_obj_count(fileId, H5F_OBJ_ATTR) == 0);
  };
  checkAttributes(group);
  checkAttributes(dataset);
}

TEST_CASE("H5ObjectIO: attribute writers report a failed create", "[simplnx][HDF5][H5ObjectIO]")
{
  const auto fixture = MakeWrapperFixture("AttributeCreateFailure.h5");
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());
  auto group = file.createGroup("group");
  REQUIRE(group.isValid());

  const auto scalarResult = group.writeScalarAttribute<int32>("", 7);
  REQUIRE(scalarResult.invalid());
  REQUIRE(scalarResult.errors().front().code == -20633);

  const auto vectorResult = group.writeVectorAttribute<int32>("", {1, 2, 3});
  REQUIRE(vectorResult.invalid());
  REQUIRE(vectorResult.errors().front().code == -20634);

  const auto stringResult = group.writeStringAttribute("", "text");
  REQUIRE(stringResult.invalid());
  REQUIRE(stringResult.errors().front().code == -20635);

  const hid_t fileId = file.getId();
  const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
  REQUIRE(H5Fget_obj_count(fileId, H5F_OBJ_ATTR) == 0);
}

TEST_CASE("dream3d::WriteFile leaves no open HDF5 ids", "[simplnx][HDF5][H5IdHandle]")
{
  unit_test::LoadPlugins();
  const auto fixture = MakeWrapperFixture("WriteFileIdCounts.dream3d");
  DataStructure dataStructure;
  auto* geometryPtr = VertexGeom::Create(dataStructure, "Geometry");
  REQUIRE(geometryPtr != nullptr);
  const auto parentId = geometryPtr->getId();
  auto* verticesPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Vertices", {2}, {3}, parentId);
  REQUIRE(verticesPtr != nullptr);
  geometryPtr->setVertices(*verticesPtr);
  auto* neighborsPtr = unit_test::CreateTestNeighborList<int32>(dataStructure, "Neighbors", 2, parentId);
  REQUIRE(neighborsPtr != nullptr);
  neighborsPtr->addEntry(0, 1);
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Labels", {2}, {"a", "b"}, parentId) != nullptr);
  REQUIRE(ScalarData<int32>::Create(dataStructure, "Scalar", 7, parentId) != nullptr);

  const auto countOpenIds = [] {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    return H5Fget_obj_count(H5F_OBJ_ALL, H5F_OBJ_ALL);
  };
  const auto before = countOpenIds();
  REQUIRE(before >= 0);
  const auto result = dream3d::WriteFile(fixture.path, dataStructure, Pipeline{}, false);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(countOpenIds() == before);
  REQUIRE(hdf5::H5FileIO::WriteFile(fixture.path).isValid());
}

// Base references support navigation. Only concrete wrappers transfer ownership.
static_assert(!std::is_move_constructible_v<hdf5::H5ObjectIO>);
static_assert(!std::is_move_assignable_v<hdf5::H5ObjectIO>);
static_assert(!std::is_move_constructible_v<hdf5::H5ContainerIO>);
static_assert(!std::is_move_assignable_v<hdf5::H5ContainerIO>);
static_assert(std::is_move_constructible_v<hdf5::H5FileIO>);
static_assert(std::is_move_assignable_v<hdf5::H5FileIO>);
static_assert(std::is_move_constructible_v<hdf5::H5GroupIO>);
static_assert(std::is_move_assignable_v<hdf5::H5GroupIO>);
static_assert(std::is_move_constructible_v<hdf5::H5DatasetIO>);
static_assert(std::is_move_assignable_v<hdf5::H5DatasetIO>);
static_assert(!std::is_convertible_v<hdf5::H5FileIO*, hdf5::H5GroupIO*>);
static_assert(!std::is_constructible_v<hdf5::H5FileIO, hdf5::H5GroupIO&&>);
static_assert(!std::is_assignable_v<hdf5::H5FileIO&, hdf5::H5GroupIO&&>);
static_assert(std::is_convertible_v<hdf5::H5FileIO&, hdf5::H5ContainerIO&>);
static_assert(!std::is_convertible_v<hdf5::H5GroupIO*, hdf5::H5FileIO*>);
static_assert(!std::is_constructible_v<hdf5::H5GroupIO, hdf5::H5FileIO&&>);
static_assert(!std::is_assignable_v<hdf5::H5GroupIO&, hdf5::H5FileIO&&>);
static_assert(std::is_convertible_v<hdf5::H5GroupIO&, hdf5::H5ContainerIO&>);

TEST_CASE("H5IdHandle: a failed close keeps an id that HDF5 keeps open", "[simplnx][HDF5][H5IdHandle]")
{
  const auto fixture = MakeWrapperFixture("HandleFailedCloseKeepsId.h5");
  const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
  const hdf5::PropertyListIdHandle fapl{H5Pcreate(H5P_FILE_ACCESS)};
  REQUIRE(fapl.isValid());
  // With H5F_CLOSE_SEMI, H5Fclose() fails while an object in the file is open, and the file id stays valid.
  REQUIRE(H5Pset_fclose_degree(fapl.get(), H5F_CLOSE_SEMI) >= 0);
  hdf5::FileIdHandle file{H5Fcreate(fixture.path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, fapl.get())};
  REQUIRE(file.isValid());
  const hid_t fileId = file.get();
  hdf5::GroupIdHandle group{H5Gcreate(fileId, "group", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT)};
  REQUIRE(group.isValid());

  herr_t failedStatus = 0;
  {
    const hdf5::H5ErrorPrintingGuard printingGuard;
    failedStatus = file.close();
  }
  REQUIRE(failedStatus < 0);
  REQUIRE(H5Iis_valid(fileId) > 0);
  REQUIRE(file.isValid());
  REQUIRE(file.get() == fileId);

  REQUIRE(group.close() >= 0);
  REQUIRE(file.close() >= 0);
  REQUIRE_FALSE(file.isValid());
  REQUIRE(H5Iis_valid(fileId) == 0);
}

TEST_CASE("H5FileIO: destructor and move assignment hold the HDF5 lock when a close fails", "[simplnx][HDF5][H5FileIO]")
{
  const bool replace = GENERATE(false, true);
  CAPTURE(replace);
  const auto fixture = MakeWrapperFixture("FileTerminalClose.h5");
  std::optional<hdf5::H5FileIO> owner;
  {
    const std::lock_guard lock(hdf5::support::ApiLock());
    // A lock attempt in either empty move replacement or empty destruction would deadlock here.
    auto checkEmptyCleanup = []<class WrapperT>(WrapperT destination) {
      destination = WrapperT{};
      REQUIRE_FALSE(destination.isValid());
    };
    checkEmptyCleanup(hdf5::H5FileIO{});
    checkEmptyCleanup(hdf5::H5GroupIO{});
    checkEmptyCleanup(hdf5::H5DatasetIO{});

    const hdf5::PropertyListIdHandle fapl{H5Pcreate(H5P_FILE_ACCESS)};
    REQUIRE(fapl.isValid());
    REQUIRE(H5Pset_fclose_degree(fapl.get(), H5F_CLOSE_SEMI) >= 0);
    hdf5::FileIdHandle file{H5Fcreate(fixture.path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, fapl.get())};
    REQUIRE(file.isValid());
    owner.emplace(FileOwnershipProbe(fixture.path, file));
  }
  const hid_t fileId = owner->getId();
  auto group = owner->createGroup("group");
  REQUIRE(group.isValid());
  CloseObservations observations;
  {
    const auto restoreHandler = InstallErrorHandler(ObserveCloseError, &observations);
    if(replace)
    {
      *owner = hdf5::H5FileIO{};
    }
    else
    {
      owner.reset();
    }
  }
  const auto groupClose = group.close();
  SIMPLNX_RESULT_REQUIRE_VALID(groupClose);
  const std::lock_guard lock(hdf5::support::ApiLock());
  // H5F_CLOSE_SEMI left the file open. Reclaim it before checking the observations.
  REQUIRE(H5Iis_valid(fileId) > 0);
  hdf5::FileIdHandle file{fileId};
  REQUIRE(file.close() >= 0);
  REQUIRE(H5Iis_valid(fileId) == 0);
  REQUIRE(observations.attempts > 0);
  REQUIRE(observations.locked == observations.attempts);
}

TEST_CASE("H5FileIO: close refuses while an object in the file is open", "[simplnx][HDF5][H5FileIO]")
{
  const auto fixture = MakeWrapperFixture("FileCloseWithOpenChild.h5");
  FileOwnershipProbe file(hdf5::H5FileIO::WriteFile(fixture.path));
  REQUIRE(file.isOpen());
  const hid_t fileId = file.getId();
  auto group = file.createGroup("group");
  REQUIRE(group.isValid());

  const auto refused = file.close();
  SIMPLNX_RESULT_REQUIRE_INVALID(refused);
  REQUIRE(refused.errors().front().code == -20623);
  REQUIRE(file.isOpen());
  REQUIRE(H5Iis_valid(fileId) > 0);

  const auto groupCloseResult = group.close();
  SIMPLNX_RESULT_REQUIRE_VALID(groupCloseResult);
  const auto fileCloseResult = file.close();
  SIMPLNX_RESULT_REQUIRE_VALID(fileCloseResult);
  REQUIRE_FALSE(file.isOpen());
  REQUIRE(H5Iis_valid(fileId) == 0);
  const auto secondClose = file.close();
  SIMPLNX_RESULT_REQUIRE_VALID(secondClose);
  REQUIRE_FALSE(file.isOpen());
}

namespace
{
DataStructure MakeCloseTestStructure(const std::string& groupName)
{
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, groupName);
  REQUIRE(groupPtr != nullptr);
  REQUIRE(unit_test::CreateTestDataArray<int32>(dataStructure, "Values", {4}, {1}, groupPtr->getId()) != nullptr);
  return dataStructure;
}

/**
 * @brief Runs a writer while every file close fails and requires that the writer reports -20620.
 * @param write The writer to run. Every file it creates or opens through H5FileIO uses the failing driver.
 */
void RequireWriterReportsFailedClose(const std::function<Result<>()>& write)
{
  const hid_t driverId = unit_test::fail_close_vfd::RegisterFailCloseVfd();
  REQUIRE(driverId >= 0);
  const int32 failuresBefore = unit_test::fail_close_vfd::SCloseFailureCount.load();
  Result<> result;
  {
    const unit_test::fail_close_vfd::FailCloseArmGuard armGuard(driverId);
    result = write();
  }
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(unit_test::fail_close_vfd::SCloseFailureCount.load() > failuresBefore);
  const auto& errors = result.errors();
  REQUIRE(std::ranges::any_of(errors, [](const Error& error) { return error.code == -20620; }));
}
} // namespace

TEST_CASE("Writers report a failed file close", "[simplnx][HDF5][H5FileIO]")
{
  unit_test::LoadPlugins();
  const DataStructure dataStructure = MakeCloseTestStructure("Values");

  SECTION("dream3d::WriteFile reports the close and skips the XDMF file")
  {
    const auto fixture = MakeWrapperFixture("WriterCloseFailure.dream3d");
    const fs::path xdmfPath = fs::path(fixture.path).replace_extension(".xdmf");
    std::error_code errorCode;
    fs::remove(xdmfPath, errorCode);
    RequireWriterReportsFailedClose([&]() { return dream3d::WriteFile(fixture.path, dataStructure, Pipeline{}, true); });
    REQUIRE_FALSE(fs::exists(xdmfPath));
  }
  SECTION("DataStructureWriter::WriteFile")
  {
    const auto fixture = MakeWrapperFixture("WriterCloseFailure.h5");
    RequireWriterReportsFailedClose([&]() { return hdf5::DataStructureWriter::WriteFile(dataStructure, fixture.path); });
  }
  SECTION("dream3d::WriteRecoveryFile with all data")
  {
    const auto fixture = MakeWrapperFixture("WriterCloseFailureFullRecovery.dream3d");
    RequireWriterReportsFailedClose([&]() { return dream3d::WriteRecoveryFile(fixture.path, dataStructure, Pipeline{}); });
  }
  SECTION("dream3d::WriteRecoveryFile with a user data path")
  {
    const auto fixture = MakeWrapperFixture("WriterCloseFailureRedirectRecovery.dream3d");
    const fs::path userDataPath = fs::path(fixture.path).replace_extension(".user.dream3d");
    RequireWriterReportsFailedClose([&]() { return dream3d::WriteRecoveryFile(fixture.path, dataStructure, Pipeline{}, userDataPath); });
  }
  SECTION("dream3d::AppendFile and DataStructureWriter::AppendFile")
  {
    const auto fixture = MakeWrapperFixture("WriterCloseFailureAppend.dream3d");
    const auto firstFixtureResult = dream3d::WriteFile(fixture.path, MakeCloseTestStructure("Existing"));
    SIMPLNX_RESULT_REQUIRE_VALID(firstFixtureResult);
    const DataStructure appendStructure = MakeCloseTestStructure("Appended");
    RequireWriterReportsFailedClose([&]() { return dream3d::AppendFile(fixture.path, appendStructure, DataPath({"Appended"})); });

    const auto secondFixtureResult = dream3d::WriteFile(fixture.path, MakeCloseTestStructure("Existing"));
    SIMPLNX_RESULT_REQUIRE_VALID(secondFixtureResult);
    RequireWriterReportsFailedClose([&]() { return hdf5::DataStructureWriter::AppendFile(fixture.path, appendStructure, DataPath({"Appended"})); });
  }
}

TEST_CASE("H5DatasetIO: CloseChunkedDataset reports a failed dataset close", "[simplnx][HDF5][H5DatasetIO]")
{
  const auto fixture = MakeWrapperFixture("ChunkedCloseFailure.h5");
  const hid_t driverId = unit_test::fail_close_vfd::RegisterFailCloseVfd();
  REQUIRE(driverId >= 0);
  const unit_test::fail_close_vfd::DriverRouteGuard routeGuard(driverId);
  auto file = hdf5::H5FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());
  {
    // A chunked layout keeps written chunks in the HDF5 chunk cache until the dataset closes.
    const hid_t fileId = file.getId();
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hsize_t dims = 4;
    const hdf5::DataspaceIdHandle space{H5Screate_simple(1, &dims, nullptr)};
    const hdf5::PropertyListIdHandle dcpl{H5Pcreate(H5P_DATASET_CREATE)};
    REQUIRE(H5Pset_chunk(dcpl.get(), 1, &dims) >= 0);
    const hdf5::DatasetIdHandle created{H5Dcreate2(fileId, "data", H5T_NATIVE_INT32, space.get(), H5P_DEFAULT, dcpl.get(), H5P_DEFAULT)};
    REQUIRE(created.isValid());
  }
  auto dataset = file.openDataset("data");
  auto chunkInfo = dataset.initChunkedDataset<int32>({4}, {4});
  SIMPLNX_RESULT_REQUIRE_VALID(chunkInfo);
  const std::vector<int32> values = {1, 2, 3, 4};
  const std::vector<usize> offset = {0};
  const auto writeResult = dataset.writeChunk<int32>(chunkInfo.value(), {4}, values, {4}, {4}, offset);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  // Close the wrapper first, so the chunk handles hold the last reference and their close writes the buffered data.
  const auto wrapperCloseResult = dataset.close();
  SIMPLNX_RESULT_REQUIRE_VALID(wrapperCloseResult);

  const int32 failuresBefore = unit_test::fail_close_vfd::SWriteFailureCount.load();
  SECTION("Explicit close reports the failed write")
  {
    Result<> closeResult;
    {
      const unit_test::fail_close_vfd::FailWriteArmGuard armGuard;
      closeResult = hdf5::H5DatasetIO::CloseChunkedDataset(chunkInfo.value());
    }
    SIMPLNX_RESULT_REQUIRE_INVALID(closeResult);
    REQUIRE(closeResult.errors().front().code == -20624);
  }
  SECTION("Destructor holds the lock when it closes the last dataset reference")
  {
    const bool replace = GENERATE(false, true);
    CAPTURE(replace);
    std::optional<hdf5::ChunkedDataInfo> owner{std::move(chunkInfo.value())};
    CloseObservations observations;
    {
      const auto restoreHandler = InstallErrorHandler(ObserveCloseError, &observations);
      const unit_test::fail_close_vfd::FailWriteArmGuard armGuard;
      if(replace)
      {
        *owner = hdf5::ChunkedDataInfo{};
      }
      else
      {
        owner.reset();
      }
    }
    REQUIRE(observations.attempts > 0);
    REQUIRE(observations.locked == observations.attempts);
  }
  REQUIRE(unit_test::fail_close_vfd::SWriteFailureCount.load() > failuresBefore);
}
