#include "NXImageProcessing/utils/ImageFilterExecutors.hpp"

#include <catch2/catch.hpp>

#include <atomic>
#include <type_traits>

using namespace nx::core;

TEST_CASE("NXImageProcessing::ImageFilterExecutors: Exported functions link", "[NXImageProcessing][ImageFilterExecutors]")
{
  auto* volatile maskImageFilterPtr = &image_processing::ExecuteMaskImageFilter;
  REQUIRE(maskImageFilterPtr != nullptr);
  auto* volatile adaptiveHistogramEqualizationImageFilterPtr = &image_processing::ExecuteAdaptiveHistogramEqualizationImageFilter;
  REQUIRE(adaptiveHistogramEqualizationImageFilterPtr != nullptr);
  auto* volatile morphologyImageFilterPtr = &image_processing::ExecuteMorphologyImageFilter;
  REQUIRE(morphologyImageFilterPtr != nullptr);
  auto* volatile objectMorphologyImageFilterPtr = &image_processing::ExecuteObjectMorphologyImageFilter;
  REQUIRE(objectMorphologyImageFilterPtr != nullptr);
  auto* volatile binaryMorphologyImageFilterPtr = &image_processing::ExecuteBinaryMorphologyImageFilter;
  REQUIRE(binaryMorphologyImageFilterPtr != nullptr);
  auto* volatile morphologyCompositeImageFilterPtr = &image_processing::ExecuteMorphologyCompositeImageFilter;
  REQUIRE(morphologyCompositeImageFilterPtr != nullptr);
  auto* volatile binaryMorphologyCompositeImageFilterPtr = &image_processing::ExecuteBinaryMorphologyCompositeImageFilter;
  REQUIRE(binaryMorphologyCompositeImageFilterPtr != nullptr);
  auto* volatile morphologicalReconstructionImageFilterPtr = &image_processing::ExecuteMorphologicalReconstructionImageFilter;
  REQUIRE(morphologicalReconstructionImageFilterPtr != nullptr);
  auto* volatile reconstructionOpenCloseImageFilterPtr = &image_processing::ExecuteReconstructionOpenCloseImageFilter;
  REQUIRE(reconstructionOpenCloseImageFilterPtr != nullptr);
  auto* volatile binaryOpeningByReconstructionImageFilterPtr = &image_processing::ExecuteBinaryOpeningByReconstructionImageFilter;
  REQUIRE(binaryOpeningByReconstructionImageFilterPtr != nullptr);
  auto* volatile valuedRegionalExtremaImageFilterPtr = &image_processing::ExecuteValuedRegionalExtremaImageFilter;
  REQUIRE(valuedRegionalExtremaImageFilterPtr != nullptr);
  auto* volatile regionalExtremaImageFilterPtr = &image_processing::ExecuteRegionalExtremaImageFilter;
  REQUIRE(regionalExtremaImageFilterPtr != nullptr);
  auto* volatile signedMaurerDistanceMapImageFilterPtr = &image_processing::ExecuteSignedMaurerDistanceMapImageFilter;
  REQUIRE(signedMaurerDistanceMapImageFilterPtr != nullptr);
  auto* volatile danielssonDistanceMapImageFilterPtr = &image_processing::ExecuteDanielssonDistanceMapImageFilter;
  REQUIRE(danielssonDistanceMapImageFilterPtr != nullptr);
  auto* volatile signedDanielssonDistanceMapImageFilterPtr = &image_processing::ExecuteSignedDanielssonDistanceMapImageFilter;
  REQUIRE(signedDanielssonDistanceMapImageFilterPtr != nullptr);
  auto* volatile isoContourDistanceImageFilterPtr = &image_processing::ExecuteIsoContourDistanceImageFilter;
  REQUIRE(isoContourDistanceImageFilterPtr != nullptr);
  auto* volatile gradientMagnitudeRecursiveGaussianImageFilterPtr = &image_processing::ExecuteGradientMagnitudeRecursiveGaussianImageFilter;
  REQUIRE(gradientMagnitudeRecursiveGaussianImageFilterPtr != nullptr);
  auto* volatile gradientMagnitudeImageFilterPtr = &image_processing::ExecuteGradientMagnitudeImageFilter;
  REQUIRE(gradientMagnitudeImageFilterPtr != nullptr);
  auto* volatile laplacianRecursiveGaussianImageFilterPtr = &image_processing::ExecuteLaplacianRecursiveGaussianImageFilter;
  REQUIRE(laplacianRecursiveGaussianImageFilterPtr != nullptr);
  auto* volatile smoothingRecursiveGaussianImageFilterPtr = &image_processing::ExecuteSmoothingRecursiveGaussianImageFilter;
  REQUIRE(smoothingRecursiveGaussianImageFilterPtr != nullptr);
  auto* volatile discreteGaussianImageFilterPtr = &image_processing::ExecuteDiscreteGaussianImageFilter;
  REQUIRE(discreteGaussianImageFilterPtr != nullptr);
  auto* volatile approximateSignedDistanceMapImageFilterPtr = &image_processing::ExecuteApproximateSignedDistanceMapImageFilter;
  REQUIRE(approximateSignedDistanceMapImageFilterPtr != nullptr);
  auto* volatile connectedComponentImageFilterPtr = &image_processing::ExecuteConnectedComponentImageFilter;
  REQUIRE(connectedComponentImageFilterPtr != nullptr);
  auto* volatile zeroCrossingImageFilterPtr = &image_processing::ExecuteZeroCrossingImageFilter;
  REQUIRE(zeroCrossingImageFilterPtr != nullptr);
  auto* volatile doubleThresholdImageFilterPtr = &image_processing::ExecuteDoubleThresholdImageFilter;
  REQUIRE(doubleThresholdImageFilterPtr != nullptr);
  auto* volatile relabelComponentImageFilterPtr = &image_processing::ExecuteRelabelComponentImageFilter;
  REQUIRE(relabelComponentImageFilterPtr != nullptr);
  auto* volatile binaryThinningImageFilterPtr = &image_processing::ExecuteBinaryThinningImageFilter;
  REQUIRE(binaryThinningImageFilterPtr != nullptr);
  auto* volatile thresholdMaximumConnectedComponentsImageFilterPtr = &image_processing::ExecuteThresholdMaximumConnectedComponentsImageFilter;
  REQUIRE(thresholdMaximumConnectedComponentsImageFilterPtr != nullptr);
  auto* volatile thresholdWithOptionsPtr = &image_processing::ExecuteThresholdMaximumConnectedComponentsImageFilterWithOptions;
  REQUIRE(thresholdWithOptionsPtr != nullptr);
  using MarkerExecutorType = Result<> (*)(DataStructure&, const DataPath&, const DataPath&, const DataPath&, const DataPath&, bool, bool, const std::atomic_bool&, const IFilter::MessageHandler&,
                                          image_processing::LabelConversionHandling);
  static_assert(std::is_same_v<decltype(&image_processing::ExecuteMorphologicalWatershedFromMarkersImageFilter), MarkerExecutorType>);
  MarkerExecutorType volatile morphologicalWatershedFromMarkersImageFilterPtr = &image_processing::ExecuteMorphologicalWatershedFromMarkersImageFilter;
  REQUIRE(morphologicalWatershedFromMarkersImageFilterPtr != nullptr);
  auto* volatile morphologicalWatershedImageFilterPtr = &image_processing::ExecuteMorphologicalWatershedImageFilter;
  REQUIRE(morphologicalWatershedImageFilterPtr != nullptr);
}
