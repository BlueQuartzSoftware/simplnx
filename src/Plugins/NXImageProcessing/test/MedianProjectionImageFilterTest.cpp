#include "ProjectionFilterTestUtils.hpp"
#include "UnaryFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/MedianProjectionImageFilter.hpp"

#include <memory>

using namespace nx::core;

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden tests (plan Task 5) -- duplicate each ITKMedianProjectionImageTest.cpp case on
// OUR ITK-free filter: the output md5 must equal ITK's committed hash. The filter is type-preserving and the
// projected median selects an existing sample, so the hash is bit-exact.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MedianProjectionImageFilter: ITK real-image golden (default in-place)", "[NXImageProcessing][ItkGolden][MedianProjectionImageFilter]")
{
  projection_test::RunProjectionMd5ItkGolden<MedianProjectionImageFilter>("RA-Float.nrrd", /*projectionDimension=*/0, /*removeOriginalGeometry=*/true, "86de48c070480cb9809e28715f6e70e1");
}
TEST_CASE("NXImageProcessing::MedianProjectionImageFilter: ITK real-image golden (new geometry)", "[NXImageProcessing][ItkGolden][MedianProjectionImageFilter]")
{
  projection_test::RunProjectionMd5ItkGolden<MedianProjectionImageFilter>("RA-Float.nrrd", /*projectionDimension=*/0, /*removeOriginalGeometry=*/false, "86de48c070480cb9809e28715f6e70e1");
}
TEST_CASE("NXImageProcessing::MedianProjectionImageFilter: ITK real-image golden (dimensional)", "[NXImageProcessing][ItkGolden][MedianProjectionImageFilter]")
{
  projection_test::RunProjectionMd5ItkGolden<MedianProjectionImageFilter>("RA-Float.nrrd", /*projectionDimension=*/2, /*removeOriginalGeometry=*/true, "0990f0f6c63ea9d63b701ed7c2467de7");
}
TEST_CASE("NXImageProcessing::MedianProjectionImageFilter: ITK real-image golden (short)", "[NXImageProcessing][ItkGolden][MedianProjectionImageFilter]")
{
  projection_test::RunProjectionMd5ItkGolden<MedianProjectionImageFilter>("Ramp-Up-Short.nrrd", /*projectionDimension=*/1, /*removeOriginalGeometry=*/true, "9fcc7164f3294811cbf2d875b0e494d1");
}

TEST_CASE("NXImageProcessing::MedianProjectionImageFilter: preflight rejects a non-scalar input", "[NXImageProcessing][MedianProjectionImageFilter]")
{
  ip_test::RequirePreflightRejectsNonScalarInput<MedianProjectionImageFilter, float32>();
}
