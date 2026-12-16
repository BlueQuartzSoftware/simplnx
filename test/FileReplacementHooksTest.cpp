#include "simplnx/Common/AtomicFile.hpp"
#include "simplnx/Common/FileIdentity.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/unit_test/simplnx_test_dirs.hpp"

#include <catch2/catch.hpp>

#include <fstream>
#include <mutex>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
constexpr int32 k_TestRefusal = -93820;
constexpr int32 k_TestCallbackFailure = -93821;

class RecordingManager : public IDataIOManager
{
public:
  explicit RecordingManager(std::string name)
  : m_Name(std::move(name))
  {
  }

  std::string formatName() const override
  {
    return m_Name;
  }

  Result<> onReplacementBegin(const fs::path& path, const FileIdentity& target) override
  {
    {
      const std::lock_guard lock(m_Mutex);
      events.push_back("begin");
      targets.push_back(target);
    }
    return prepare ? prepare(path) : Result<>{};
  }

  void onReplacementEnd(bool renamed) noexcept override
  {
    const std::lock_guard lock(m_Mutex);
    events.push_back(renamed ? "installed" : "failed");
  }

  void recordCallback()
  {
    const std::lock_guard lock(m_Mutex);
    events.push_back("callback");
  }

  std::function<Result<>(const fs::path&)> prepare;
  std::vector<std::string> events;
  std::vector<FileIdentity> targets;

private:
  std::string m_Name;
  std::mutex m_Mutex;
};

std::shared_ptr<RecordingManager> RegisterRecorder(const std::string& name)
{
  auto manager = std::make_shared<RecordingManager>(name);
  const auto result = Application::GetOrCreateInstance()->getIOCollection().addIOManager(manager);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  return manager;
}
} // namespace

TEST_CASE("AtomicFile: Run replacement hooks around the rename and verified callback", "[simplnx][AtomicFile][DataIOCollection]")
{
  auto directory = AtomicFile::Create(fs::path(unit_test::k_BinaryTestOutputDir.view()) / "target.txt");
  SIMPLNX_RESULT_REQUIRE_VALID(directory);
  const auto path = directory.value().tempFilePath();
  auto transaction = AtomicFile::Create(path);
  SIMPLNX_RESULT_REQUIRE_VALID(transaction);
  const auto temporary = transaction.value().tempFilePath();
  std::ofstream(temporary) << "new data";
  auto first = RegisterRecorder("TestA");
  auto second = RegisterRecorder("TestB");
  const auto reset = MakeScopeGuard([&]() noexcept { second->prepare = {}; });

  SECTION("No manager holds a new file")
  {
    const auto result = transaction.value().commit();
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(first->events.empty());
    CHECK(second->events.empty());
    return;
  }

  std::ofstream(path) << "old";
  SECTION("A callback failure leaves the installed file and releases readers")
  {
    const auto result = transaction.value().commit([&](const fs::path& destination, const FileIdentity* previous, const FileIdentity& finalIdentity) {
      first->recordCallback();
      CHECK(destination == path);
      REQUIRE(previous != nullptr);
      CHECK(previous->size == 3);
      CHECK(finalIdentity.size == 8);
      CHECK_FALSE(fs::exists(temporary));
      CHECK(fs::file_size(path) == 8);
      return MakeErrorResult(k_TestCallbackFailure, "Callback failed");
    });
    REQUIRE(result.invalid());
    CHECK(result.errors().front().code == k_TestCallbackFailure);
    CHECK(first->events == std::vector<std::string>{"begin", "callback", "installed"});
    REQUIRE(first->targets.size() == 1);
    CHECK(first->targets.front().size == 3);
    CHECK(fs::file_size(path) == 8);
  }

  SECTION("A refused hold unwinds only managers already called")
  {
    const auto third = RegisterRecorder("TestC");
    second->prepare = [](const fs::path&) { return MakeErrorResult(k_TestRefusal, "Busy"); };
    const auto result = transaction.value().commit();
    REQUIRE(result.invalid());
    CHECK(result.errors().front().code == -93811);
    CHECK(first->events == std::vector<std::string>{"begin", "failed"});
    CHECK(second->events == first->events);
    CHECK(third->events.empty());
    CHECK(fs::file_size(path) == 3);
    CHECK_FALSE(fs::exists(temporary));
  }

  SECTION("A rename failure releases readers")
  {
    second->prepare = [&](const fs::path&) {
      fs::rename(temporary, temporary.parent_path() / "moved");
      return Result<>{};
    };
    const auto result = transaction.value().commit();
    REQUIRE(result.invalid());
    CHECK(result.errors().front().code == -15782);
    CHECK(first->events == std::vector<std::string>{"begin", "failed"});
    CHECK(fs::file_size(path) == 3);
  }

  SECTION("Without a callback, the installed file is not verified")
  {
    second->prepare = [&](const fs::path&) {
      std::ofstream(temporary, std::ios::app) << "!";
      return Result<>{};
    };
    const auto result = transaction.value().commit();
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.warnings().empty());
    CHECK(first->events == std::vector<std::string>{"begin", "installed"});
    CHECK(fs::file_size(path) == 9);
  }

  SECTION("A different installed file produces a warning and skips the callback")
  {
    second->prepare = [&](const fs::path&) {
      std::ofstream(temporary, std::ios::app) << "!";
      return Result<>{};
    };
    const auto result = transaction.value().commit([&](const auto&, const auto*, const auto&) {
      first->recordCallback();
      return Result<>{};
    });
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.warnings().size() == 1);
    CHECK(result.warnings().front().code == -93813);
    CHECK(first->events == std::vector<std::string>{"begin", "installed"});
    CHECK(fs::file_size(path) == 9);
  }
}

TEST_CASE("AtomicFile: A commit callback can create the Application", "[simplnx][AtomicFile][DataIOCollection]")
{
  Application::DeleteInstance();
  const auto path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "callback_creates_application.txt";
  std::ofstream(path) << "old";
  const auto commitOver = [&path](const AtomicFile::CommitCallback& callback) {
    auto transaction = AtomicFile::Create(path);
    SIMPLNX_RESULT_REQUIRE_VALID(transaction);
    std::ofstream(transaction.value().tempFilePath()) << "new data";
    return transaction.value().commit(callback);
  };

  // The Application constructor registers the observer while the commit holds its lock.
  bool created = false;
  const auto first = commitOver([&created](const auto&, const FileIdentity* previous, const auto&) {
    CHECK(previous == nullptr);
    created = Application::GetOrCreateInstance() != nullptr;
    return Result<>{};
  });
  SIMPLNX_RESULT_REQUIRE_VALID(first);
  REQUIRE(created);

  // The next commit notifies the registered observer.
  auto manager = RegisterRecorder("TestAfterCreation");
  const auto second = commitOver([](const auto&, const auto*, const auto&) { return Result<>{}; });
  SIMPLNX_RESULT_REQUIRE_VALID(second);
  CHECK(manager->events == std::vector<std::string>{"begin", "installed"});

  // After teardown the observer has expired, and a commit replaces the file without it.
  Application::DeleteInstance();
  manager->events.clear();
  const auto third = commitOver([](const auto&, const FileIdentity* previous, const auto&) {
    CHECK(previous == nullptr);
    return Result<>{};
  });
  SIMPLNX_RESULT_REQUIRE_VALID(third);
  CHECK(manager->events.empty());
  CHECK(fs::file_size(path) == 8);
}
