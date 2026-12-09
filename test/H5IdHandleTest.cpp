#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/DataStructure/ScalarData.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/FileIO.hpp"
#include "simplnx/unit_test/simplnx_test_dirs.hpp"

#include <catch2/catch.hpp>
#include <hdf5.h>

#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
struct HandleFixtureFile
{
  fs::path path;

  ~HandleFixtureFile()
  {
    std::error_code error;
    fs::remove(path, error);
  }
};

HandleFixtureFile MakeWrapperFixture(const std::string& name)
{
  const fs::path directory{unit_test::k_BinaryTestOutputDir.view()};
  fs::create_directories(directory);
  return {directory / name};
}

class FileOwnershipProbe : public hdf5::FileIO
{
public:
  explicit FileOwnershipProbe(hdf5::FileIO&& file)
  : FileIO(std::move(file))
  {
  }

  using FileIO::isOpen;

  hid_t releaseFileId()
  {
    const hid_t fileId = getId();
    setId(0);
    return fileId;
  }
};

class DatasetOwnershipProbe : public hdf5::DatasetIO
{
public:
  using DatasetIO::DatasetIO;
  using DatasetIO::isOpen;
};

herr_t CountHdf5Errors(hid_t /*errorStack*/, void* count)
{
  ++*static_cast<int*>(count);
  return 0;
}

auto InstallCountingHandler(int& count)
{
  H5E_auto2_t previousHandlerPtr = nullptr;
  void* previousDataPtr = nullptr;
  REQUIRE(H5Eget_auto2(H5E_DEFAULT, &previousHandlerPtr, &previousDataPtr) >= 0);
  REQUIRE(H5Eset_auto2(H5E_DEFAULT, CountHdf5Errors, &count) >= 0);
  return MakeScopeGuard([previousHandlerPtr, previousDataPtr]() noexcept { H5Eset_auto2(H5E_DEFAULT, previousHandlerPtr, previousDataPtr); });
}

void CheckClosed(auto& handle)
{
  const hid_t raw = handle.get();
  REQUIRE(H5Iis_valid(raw) > 0);
  REQUIRE(handle.close() >= 0);
  REQUIRE(H5Iis_valid(raw) == 0);
}
} // namespace

TEST_CASE("H5IdHandle: destructor closes the id", "[simplnx][HDF5][H5IdHandle]")
{
  const hid_t raw = H5Screate(H5S_SCALAR);
  {
    const hdf5::DataspaceIdHandle handle{raw};
    REQUIRE(handle.isValid());
    REQUIRE(H5Iis_valid(raw) > 0);
  }
  REQUIRE(H5Iis_valid(raw) == 0);
}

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
  const fs::path dataDir{unit_test::k_BinaryTestOutputDir.view()};
  fs::create_directories(dataDir);
  const HandleFixtureFile fixture{dataDir / "H5IdHandleTest.h5"};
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
  const fs::path dataDir{unit_test::k_BinaryTestOutputDir.view()};
  fs::create_directories(dataDir);
  const HandleFixtureFile fixture{dataDir / "H5ErrorPrintingGuard.h5"};
  const auto file = hdf5::FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());

  int count = 0;
  const auto restoreHandler = InstallCountingHandler(count);
  {
    const hdf5::H5ErrorPrintingGuard guard;
    REQUIRE(H5Dopen(file.getId(), "missing", H5P_DEFAULT) < 0);
    REQUIRE(count == 0);
  }
  REQUIRE(H5Dopen(file.getId(), "missing", H5P_DEFAULT) < 0);
  REQUIRE(count == 1);
}

TEST_CASE("HDF5 wrappers: probing missing objects reports no HDF5 error", "[simplnx][HDF5][DatasetIO]")
{
  const fs::path dataDir{unit_test::k_BinaryTestOutputDir.view()};
  fs::create_directories(dataDir);
  const HandleFixtureFile fixture{dataDir / "H5MissingDataset.h5"};
  auto file = hdf5::FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());

  int count = 0;
  const auto restoreHandler = InstallCountingHandler(count);

  SECTION("DatasetIO::open probes a missing dataset")
  {
    const hdf5::DatasetIO dataset(file.getId(), "missing");
    REQUIRE(dataset.getId() < 0);
    REQUIRE(count == 0);
  }

  SECTION("GroupIO::getObjectType probes a missing group")
  {
    REQUIRE_FALSE(file.openGroup("missingGroup").isValid());
    REQUIRE(count == 0);
  }

  SECTION("ObjectIO::readScalarAttribute probes a missing attribute")
  {
    const auto group = file.createGroup("existingGroup");
    REQUIRE(group.isValid());
    REQUIRE(count == 0);
    const auto result = group.readScalarAttribute<int32>("missingAttribute");
    REQUIRE(result.invalid());
    REQUIRE(count == 0);
  }
}

TEST_CASE("FileIO: move assignment closes the replaced file", "[simplnx][HDF5][FileIO]")
{
  const auto sourceFixture = MakeWrapperFixture("FileMoveSource.h5");
  const auto targetFixture = MakeWrapperFixture("FileMoveTarget.h5");
  auto source = hdf5::FileIO::WriteFile(sourceFixture.path);
  auto target = hdf5::FileIO::WriteFile(targetFixture.path);
  const hid_t sourceId = source.getId();
  const hid_t replacedId = target.getId();
  REQUIRE(H5Iis_valid(sourceId) > 0);
  REQUIRE(H5Iis_valid(replacedId) > 0);
  target = std::move(source);
  REQUIRE(H5Iis_valid(replacedId) == 0);
  REQUIRE(target.getId() == sourceId);
  REQUIRE(H5Iis_valid(sourceId) > 0);
}

TEST_CASE("DatasetIO: a moved-from wrapper does not close the moved id", "[simplnx][HDF5][DatasetIO]")
{
  const auto fixture = MakeWrapperFixture("DatasetMove.h5");
  auto file = hdf5::FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());
  std::optional<hdf5::DatasetIO> target;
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

TEST_CASE("DatasetIO: releaseId gives up ownership", "[simplnx][HDF5][DatasetIO]")
{
  const auto fixture = MakeWrapperFixture("DatasetRelease.h5");
  auto file = hdf5::FileIO::WriteFile(fixture.path);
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
  std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
  hdf5::DatasetIdHandle owner{datasetId};
  REQUIRE(H5Iis_valid(owner.get()) > 0);
}

TEST_CASE("FileIO: close reports success and a second close does nothing", "[simplnx][HDF5][FileIO]")
{
  const auto fixture = MakeWrapperFixture("FileClose.h5");
  FileOwnershipProbe file(hdf5::FileIO::WriteFile(fixture.path));
  REQUIRE(file.isOpen());
  const hid_t fileId = file.getId();
  REQUIRE(file.close().valid());
  REQUIRE_FALSE(file.isOpen());
  REQUIRE(H5Iis_valid(fileId) == 0);
  REQUIRE(file.close().valid());
  REQUIRE_FALSE(file.isOpen());
}

TEST_CASE("FileIO: a subclass can still disown its id with setId(0)", "[simplnx][HDF5][FileIO]")
{
  const auto fixture = MakeWrapperFixture("FileDisown.h5");
  hid_t fileId = H5I_INVALID_HID;
  {
    FileOwnershipProbe file(hdf5::FileIO::WriteFile(fixture.path));
    REQUIRE(file.isOpen());
    fileId = file.getId();
    REQUIRE(file.releaseFileId() == fileId);
    REQUIRE_FALSE(file.isOpen());
  }
  std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
  hdf5::FileIdHandle owner{fileId};
  REQUIRE(H5Iis_valid(owner.get()) > 0);
}

TEST_CASE("Attribute writes and reads leave no open ids", "[simplnx][HDF5][H5IdHandle]")
{
  const auto fixture = MakeWrapperFixture("AttributeIdCounts.h5");
  auto file = hdf5::FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());
  auto group = file.createGroup("group");
  REQUIRE(group.isValid());
  auto dataset = group.createDataset("dataset");
  REQUIRE(dataset.createEmptyDataset<int32>({2}).valid());
  const hid_t fileId = file.getId();
  const auto checkAttributes = [fileId](hdf5::ObjectIO& object) {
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

TEST_CASE("DatasetIO: getTypeId returns an owning handle", "[simplnx][HDF5][DatasetIO][H5IdHandle]")
{
  const auto fixture = MakeWrapperFixture("DatasetTypeHandle.h5");
  auto file = hdf5::FileIO::WriteFile(fixture.path);
  REQUIRE(file.isValid());
  auto dataset = file.createDataset("data");
  REQUIRE(dataset.createEmptyDataset<int32>({1}).valid());

  auto returnedType = dataset.getTypeId();
  const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
  hid_t raw = H5I_INVALID_HID;
  {
    const auto type = std::move(returnedType);
    raw = type.get();
    REQUIRE(H5Iis_valid(raw) > 0);
  }
  REQUIRE(H5Iis_valid(raw) == 0);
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
  REQUIRE(hdf5::FileIO::WriteFile(fixture.path).isValid());
}
