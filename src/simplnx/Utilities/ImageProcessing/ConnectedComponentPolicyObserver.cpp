#include "simplnx/Utilities/ImageProcessing/ConnectedComponentEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingOperationTypes.hpp"

#include <optional>
#include <utility>

namespace nx::core::image_processing::detail
{
namespace
{
std::optional<ConnectedComponentLabelLimitHandling>& LastLabelPolicy() noexcept
{
  static thread_local std::optional<ConnectedComponentLabelLimitHandling> lastPolicy;
  return lastPolicy;
}
} // namespace

void RecordConnectedComponentPolicyForTesting(ConnectedComponentLabelLimitHandling handling) noexcept
{
  LastLabelPolicy() = handling;
}

std::optional<ConnectedComponentLabelLimitHandling> TakeConnectedComponentPolicyForTesting() noexcept
{
  return std::exchange(LastLabelPolicy(), std::nullopt);
}
} // namespace nx::core::image_processing::detail
