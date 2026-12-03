#include "simplnx/Utilities/ImageProcessing/ConnectedComponentEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingOperationTypes.hpp"

#include <optional>
#include <utility>

namespace nx::core::image_processing::detail
{
namespace
{
std::optional<LabelConversionHandling>& LastLabelPolicy() noexcept
{
  static thread_local std::optional<LabelConversionHandling> lastPolicy;
  return lastPolicy;
}
} // namespace

void RecordConnectedComponentPolicyForTesting(LabelConversionHandling handling) noexcept
{
  LastLabelPolicy() = handling;
}

std::optional<LabelConversionHandling> TakeConnectedComponentPolicyForTesting() noexcept
{
  return std::exchange(LastLabelPolicy(), std::nullopt);
}
} // namespace nx::core::image_processing::detail
