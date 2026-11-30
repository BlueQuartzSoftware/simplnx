#include <algorithm>
#include <catch2/catch.hpp>

#include "simplnx/Core/Application.hpp"
#include "simplnx/Filter/FilterList.hpp"
#include "simplnx/Plugin/AbstractPlugin.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

using namespace nx::core;

TEST_CASE("NXImageProcessing::Plugin loads", "[NXImageProcessing]")
{
  unit_test::LoadPlugins();
  const auto plugins = Application::Instance()->getFilterList()->getLoadedPlugins();
  const bool found = std::ranges::any_of(plugins, [](const AbstractPlugin* plugin) { return plugin->getName() == "NXImageProcessing"; });
  REQUIRE(found);
}
