// NxPythonEmbed formats sets of plugin names.
#include <fmt/ranges.h>

#include "NxPythonEmbed/NxPythonEmbed.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

int main(int argc, char** argv)
{
  if(argc == 3 && std::string_view(argv[2]) == "--no-callback")
  {
    nx::python::SetupPythonEnvironmentVars();
  }
  else
  {
    nx::python::SetupPythonEnvironmentVars([](const std::string& message) { std::cout << message << '\n'; });
  }

  const std::string_view expected = argc > 1 ? argv[1] : "";
  // Old POSIX putenv retained the destroyed "PYTHONHOME=<prefix>" string. Reuse
  // allocations of that size and keep them occupied until after the environment read.
  const std::vector<std::string> replacements(32, std::string(std::string_view("PYTHONHOME=").size() + expected.size(), 'x'));
  const char* actual = std::getenv("PYTHONHOME");
  if(argc > 1 ? actual != nullptr && expected == actual : actual == nullptr)
  {
    return EXIT_SUCCESS;
  }

  std::cerr << "Expected PYTHONHOME " << (argc > 1 ? expected : "<unset>") << ", got " << (actual == nullptr ? "<unset>" : actual) << '\n';
  return EXIT_FAILURE;
}
