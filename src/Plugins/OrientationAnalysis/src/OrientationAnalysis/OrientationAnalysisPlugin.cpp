#include "OrientationAnalysisPlugin.hpp"
#include "OrientationAnalysisLegacyUUIDMapping.hpp"

#include "OrientationAnalysis/OrientationAnalysis_filter_registration.hpp"

using namespace nx::core;

namespace
{
// Plugin Uuid
constexpr AbstractPlugin::IdType k_ID = *Uuid::FromString("c09cf01b-014e-5adb-84eb-ea76fc79eeb1");
} // namespace

OrientationAnalysisPlugin::OrientationAnalysisPlugin()
: AbstractPlugin(k_ID, "OrientationAnalysis", "<<--Description was not read-->>", "BlueQuartz Software, LLC")
{
  std::vector<::FilterCreationFuncType> filterFuncs = ::GetPluginFilterList();
  for(const auto& filterFunc : filterFuncs)
  {
    addFilter(filterFunc);
  }
}

OrientationAnalysisPlugin::~OrientationAnalysisPlugin() = default;

AbstractPlugin::SIMPLMapType OrientationAnalysisPlugin::getSimplToSimplnxMap() const
{
  return nx::core::k_SimplToOrientationAnalysis;
}

SIMPLNX_DEF_PLUGIN(OrientationAnalysisPlugin)
