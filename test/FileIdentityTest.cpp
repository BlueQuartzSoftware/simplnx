#include "simplnx/Common/FileIdentity.hpp"
#include "simplnx/Common/AtomicFile.hpp"
#include "simplnx/Common/FileReplacement.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/StaleFileError.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/PositionalFileIO.hpp"
#include "simplnx/unit_test/simplnx_test_dirs.hpp"

#include <catch2/catch.hpp>
#include <hdf5.h>

#include <fstream>
#ifndef _WIN32
#include <sys/xattr.h>
#endif

using namespace nx::core;
namespace fs = std::filesystem;

TEST_CASE("FileIdentity: Handles, links and metadata changes identify the same file", "[simplnx][FileIdentity]")
{
  auto transaction = AtomicFile::Create(fs::path(unit_test::k_BinaryTestOutputDir.view()) / "identity.bin");
  SIMPLNX_RESULT_REQUIRE_VALID(transaction);
  const auto path = transaction.value().tempFilePath();
  std::ofstream(path) << "abc";
  const auto link = path.parent_path() / "alias";
  const auto original = FileIdentity::FromPath(path);
  SIMPLNX_RESULT_REQUIRE_VALID(original);
  CHECK(original.value().size == 3);
  auto stable = original.value();
  stable.stable_ids = true;
  auto different = stable;
  different.file_id[0] ^= 1;
  CHECK_FALSE(stable.samePhysicalFile(different));
  different = stable;
  ++different.volume;
  CHECK_FALSE(stable.samePhysicalFile(different));
  different = stable;
  ++different.modified.seconds;
  CHECK(stable.samePhysicalFile(different));
  CHECK_FALSE(stable.sameFileAndContents(different));
  {
    const auto first = detail::OpenFileForRead(path.string());
    const auto second = detail::OpenFileForRead(path.string());
    const auto close = MakeScopeGuard([&]() noexcept {
      detail::CloseFileHandle(first);
      detail::CloseFileHandle(second);
    });
    const auto a = FileIdentity::FromHandle(first);
    const auto b = FileIdentity::FromHandle(second);
    SIMPLNX_RESULT_REQUIRE_VALID(a);
    SIMPLNX_RESULT_REQUIRE_VALID(b);
    CHECK(a.value().sameFileAndContents(b.value()));
    CHECK(a.value().samePhysicalFile(original.value()));
  }

  fs::create_hard_link(path, link);
#ifndef _WIN32
  fs::permissions(path, fs::perms::owner_exec, fs::perm_options::add);
#ifdef __APPLE__
  const int status = setxattr(path.c_str(), "user.identity", "x", 1, 0, 0);
#else
  const int status = setxattr(path.c_str(), "user.identity", "x", 1, 0);
#endif
  INFO("Extended attribute result " << status);
#endif
  const auto alias = FileIdentity::FromPath(link);
  SIMPLNX_RESULT_REQUIRE_VALID(alias);
  CHECK(original.value().sameFileAndContents(alias.value()));

  std::ofstream(path, std::ios::app) << "d";
  const auto changed = FileIdentity::FromPath(path);
  SIMPLNX_RESULT_REQUIRE_VALID(changed);
  CHECK_FALSE(original.value().sameFileAndContents(changed.value()));
  if(original.value().stable_ids)
  {
    CHECK(original.value().samePhysicalFile(changed.value()));
  }
  const auto replacement = path.parent_path() / "new";
  std::ofstream(replacement) << "replacement";
  REQUIRE_FALSE(InstallReplacementFile(replacement, path).error);
  const auto replaced = FileIdentity::FromPath(path);
  SIMPLNX_RESULT_REQUIRE_VALID(replaced);
  CHECK_FALSE(changed.value().samePhysicalFile(replaced.value()));
}

TEST_CASE("FileIdentity: Unstable volumes compare size and times", "[simplnx][FileIdentity]")
{
  const FileIdentity first{.volume = 1, .size = 10, .modified = {.seconds = 3}, .birth = FileIdentity::Timestamp{.seconds = 2}};
  auto other = first;
  other.volume = 2;
  other.file_id[0] = 9;
  CHECK(first.sameFileAndContents(other));
  other.birth->seconds = 1;
  CHECK_FALSE(first.samePhysicalFile(other));
  other.birth->seconds = 2;
  other.modified.nanoseconds = 4;
  CHECK_FALSE(first.samePhysicalFile(other));
}

TEST_CASE("FileIdentity: Only a sec2 HDF5 file provides a descriptor", "[simplnx][FileIdentity]")
{
  auto transaction = AtomicFile::Create(fs::path(unit_test::k_BinaryTestOutputDir.view()) / "identity.h5");
  SIMPLNX_RESULT_REQUIRE_VALID(transaction);
  const auto path = transaction.value().tempFilePath();
  const bool memory = GENERATE(false, true);
  const hid_t properties = H5Pcreate(H5P_FILE_ACCESS);
  REQUIRE(properties >= 0);
  const auto closeProperties = MakeScopeGuard([&]() noexcept { H5Pclose(properties); });
  if(memory)
  {
    REQUIRE(H5Pset_fapl_core(properties, 4096, false) >= 0);
  }
  const hid_t file = H5Fcreate(path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, properties);
  REQUIRE(file >= 0);
  const auto close = MakeScopeGuard([&]() noexcept { H5Fclose(file); });
  const auto identity = FileIdentity::FromHdf5(file);
  if(memory)
  {
    REQUIRE(identity.invalid());
    CHECK(identity.errors().front().code == -93804);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(identity);
    const auto native = FileIdentity::FromPath(path);
    SIMPLNX_RESULT_REQUIRE_VALID(native);
    CHECK(identity.value().sameFileAndContents(native.value()));
  }
}

TEST_CASE("StaleFileError: Result conversion preserves diagnostics and other exceptions", "[simplnx][StaleFile]")
{
  const bool stable = GENERATE(false, true);
  const StaleFileError stale("source.h5", "/array", stable);
  const auto failed = ConvertStaleFileError([&]() -> Result<int32> { throw StaleFileError("source.h5", "/array", stable); });
  SIMPLNX_RESULT_REQUIRE_INVALID(failed)
  REQUIRE(failed.errors().size() == 1);
  CHECK(failed.errors().front().code == stale.code());
  CHECK(failed.errors().front().message == stale.what());
  const auto valid = ConvertStaleFileError([]() -> Result<int32> {
    Result<int32> result{42};
    result.warnings().push_back({.code = -1, .message = "retained"});
    return result;
  });
  SIMPLNX_RESULT_REQUIRE_VALID(valid)
  CHECK(valid.value() == 42);
  REQUIRE(valid.warnings().size() == 1);
  CHECK(valid.warnings().front().message == "retained");
  CHECK_THROWS_AS(ConvertStaleFileError([]() -> Result<> { throw std::logic_error("other"); }), std::logic_error);
}
