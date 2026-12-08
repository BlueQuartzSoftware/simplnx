#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/unit_test/simplnx_test_dirs.hpp"

#include <catch2/catch.hpp>
#include <hdf5.h>

#include <filesystem>
#include <system_error>
#include <utility>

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
