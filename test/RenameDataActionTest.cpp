#include "simplnx/Filter/Actions/RenameDataAction.hpp"

#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

using namespace nx::core;

TEST_CASE("simplnx::RenameDataAction: clone keeps every setting", "[simplnx][RenameDataAction]")
{
  const DataPath sourcePath({"Group", "Source"});
  const bool overwrite = GENERATE(true, false);
  CAPTURE(overwrite);
  const RenameDataAction action(sourcePath, "Renamed", overwrite);
  const auto clonePtr = action.clone();
  const auto* typedClonePtr = dynamic_cast<const RenameDataAction*>(clonePtr.get());
  REQUIRE(typedClonePtr != nullptr);
  CHECK(typedClonePtr->path() == sourcePath);
  CHECK(typedClonePtr->newName() == "Renamed");
  CHECK(typedClonePtr->overwrite() == overwrite);
}

TEST_CASE("simplnx::RenameDataAction: missing source", "[simplnx][RenameDataAction]")
{
  DataStructure dataStructure;
  const RenameDataAction action(DataPath({"Missing"}), "New", true);
  const auto result = action.apply(dataStructure, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == -6609);
}
