#include "NormalizeImage.hpp"

#include "NXImageProcessing/utils/ImageFilterTemplateExecutors.hpp"

#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"

using namespace nx::core;

namespace
{
struct NormalizeOperation
{
  template <class T>
  Result<image_processing::ArrayStatistics<T>> computeStatistics(const AbstractDataStore<T>& inputStore, const std::atomic_bool& shouldCancel) const
  {
    return image_processing::ComputeNormalizeStatistics(inputStore, shouldCancel);
  }

  template <class T>
  Result<> validate(const image_processing::ArrayStatistics<T>& /*stats*/) const
  {
    return {};
  }
  template <class T, class U>
  auto makeMapOp(const image_processing::ArrayStatistics<T>& stats) const
  {
    const float64 mean = stats.mean;
    const float64 sigma = stats.sigma;
    return [mean, sigma](T value) -> U { return static_cast<U>((static_cast<float64>(value) - mean) / sigma); };
  }
};
} // namespace

// -----------------------------------------------------------------------------
NormalizeImage::NormalizeImage(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, const NormalizeImageInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_MessageHandler(messageHandler)
, m_ShouldCancel(shouldCancel)
, m_InputValues(inputValues)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> NormalizeImage::operator()()
{
  const NormalizeOperation operation{};
  return image_processing::ExecuteTwoPassImageFilter<image_processing::AllNumeric, image_processing::AlwaysFloat64Type>(m_DataStructure, m_InputValues->input_array_path,
                                                                                                                        m_InputValues->output_array_path, operation, m_ShouldCancel, m_MessageHandler);
}
