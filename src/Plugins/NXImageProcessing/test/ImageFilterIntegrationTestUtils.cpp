#include "ImageFilterIntegrationTestUtils.hpp"

#include "NXImageProcessing/Filters/BinaryThresholdImageFilter.hpp"
#include "NXImageProcessing/Filters/ConnectedComponentImageFilter.hpp"
#include "NXImageProcessing/Filters/ThresholdMaximumConnectedComponentsImageFilter.hpp"
#include "SimplnxCore/Filters/ComputeArrayStatisticsFilter.hpp"
#include "SimplnxCore/Filters/ConvertDataFilter.hpp"
#include "UnaryFilterTestUtils.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/FilterList.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <limits>
#include <string>

namespace image_integration
{
// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx result assertion macros.
std::vector<float32> MakeSmoothingSignal(bool isStep)
{
  std::vector<float32> signal(64, 4.0F);
  if(isStep)
  {
    for(usize index = 0; index < signal.size(); ++index)
    {
      signal[index] = index % 16 < 8 ? 0.0F : 1.0F;
    }
  }
  return signal;
}

void CheckSmoothingGradient(bool isStep, const std::vector<float32>& smoothed, const std::vector<float32>& gradient)
{
  REQUIRE(smoothed.size() == 64);
  REQUIRE(gradient.size() == 64);
  if(isStep)
  {
    // Smoothing spreads the edge into both neighboring columns while keeping the dark side on the left.
    REQUIRE(smoothed[6] > 1.0e-3F);
    REQUIRE(smoothed[6] < 0.5F);
    REQUIRE(smoothed[9] > 0.5F);
    REQUIRE(smoothed[9] < 1.0F - 1.0e-3F);
  }
  for(usize row = 0; row < 4; ++row)
  {
    const usize rowOffset = row * 16;
    for(usize column = 0; column < 16; ++column)
    {
      const usize index = rowOffset + column;
      CAPTURE(column, row);
      REQUIRE(std::isfinite(smoothed[index]));
      REQUIRE(std::isfinite(gradient[index]));
      if(!isStep)
      {
        REQUIRE(smoothed[index] == Approx(4).margin(1.0e-6));
        REQUIRE(std::abs(gradient[index]) <= 1.0e-6);
      }
      else
      {
        // Reflection/complement and row invariance are independent of the recursive implementation.
        const usize reflectedIndex = rowOffset + 15 - column;
        REQUIRE(smoothed[index] + smoothed[reflectedIndex] == Approx(1).margin(1.0e-5));
        REQUIRE(smoothed[index] == Approx(smoothed[column]).margin(1.0e-5));
        REQUIRE(gradient[index] == Approx(gradient[reflectedIndex]).margin(1.0e-5));
        REQUIRE(gradient[index] == Approx(gradient[column]).margin(1.0e-5));
        const usize left = rowOffset + (column == 0 ? 0 : column - 1);
        const usize right = rowOffset + std::min<usize>(15, column + 1);
        const float64 expectedGradient = 0.5 * std::abs(static_cast<float64>(smoothed[right]) - smoothed[left]);
        REQUIRE(gradient[index] == Approx(expectedGradient).margin(1.0e-5));
        REQUIRE(gradient[index] <= gradient[rowOffset + 7] + 1.0e-5F);
        REQUIRE(gradient[rowOffset + 7] > 0);
        REQUIRE(gradient[rowOffset + 7] == Approx(gradient[rowOffset + 8]).margin(1.0e-5));
      }
    }
  }
}

void ExecuteChecked(const IFilter& filter, DataStructure& dataStructure, const Arguments& args)
{
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
}

DataPath ConvertToFloat32(DataStructure& dataStructure, const DataPath& input)
{
  const auto filter = Application::Instance()->getFilterList()->createFilter(FilterTraits<ConvertDataFilter>::uuid);
  REQUIRE(filter != nullptr);
  auto args = filter->getDefaultArguments();
  args.insertOrAssign(ConvertDataFilter::k_ScalarType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<uint64>(DataType::float32)));
  args.insertOrAssign(ConvertDataFilter::k_ArrayToConvertPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(ConvertDataFilter::k_ConvertedArrayName_Key, std::make_any<std::string>("Converted"));
  args.insertOrAssign(ConvertDataFilter::k_DeleteOriginal_Key, std::make_any<bool>(false));
  ExecuteChecked(*filter, dataStructure, args);
  return input.replaceName("Converted");
}

DataPath Components(DataStructure& dataStructure, const DataPath& input, const std::string& name)
{
  const ConnectedComponentImageFilter filter;
  auto args = ImageArguments(filter, input, name);
  args.insertOrAssign(ConnectedComponentImageFilter::k_FullyConnected_Key, std::make_any<bool>(false));
  ExecuteChecked(filter, dataStructure, args);
  return input.replaceName(name);
}

StoreExpectation::StoreExpectation(IDataStore::StoreType expectedType)
: m_ExpectedType(expectedType)
{
}

void StoreExpectation::requireExpectedStore(const IDataArray& array) const
{
  CAPTURE(array.getName());
  REQUIRE(array.getIDataStoreRef().getStoreType() == m_ExpectedType);
}

DataPath Select(DataStructure& dataStructure, const DataPath& input, float64 lower, float64 upper, const std::string& name)
{
  const BinaryThresholdImageFilter filter;
  auto args = ImageArguments(filter, input, name);
  args.insertOrAssign(BinaryThresholdImageFilter::k_LowerThreshold_Key, std::make_any<float64>(lower));
  args.insertOrAssign(BinaryThresholdImageFilter::k_UpperThreshold_Key, std::make_any<float64>(upper));
  args.insertOrAssign(BinaryThresholdImageFilter::k_InsideValue_Key, std::make_any<uint8>(1));
  args.insertOrAssign(BinaryThresholdImageFilter::k_OutsideValue_Key, std::make_any<uint8>(0));
  ExecuteChecked(filter, dataStructure, args);
  return input.replaceName(name);
}

DataPath ComputeMaskedMean(DataStructure& dataStructure, const DataPath& input, const DataPath& mask)
{
  const ComputeArrayStatisticsFilter filter;
  const DataPath stats({"Phase Statistics"});
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(mask));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(stats));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_MeanArrayName_Key, std::make_any<std::string>("Phase Fraction"));
  ExecuteChecked(filter, dataStructure, args);
  return stats.createChildPath("Phase Fraction");
}

void CheckThresholdComponents(IDataStore::StoreType storeType)
{
  const StoreExpectation expectedStore{storeType};
  const usize variant = GENERATE(usize{0}, usize{1}, usize{2}, usize{3});
  const auto inf = std::numeric_limits<float64>::infinity();
  DataStructure dataStructure;
  const bool noFinite = variant >= 2;
  const uint8 outside = variant == 3 ? 7 : 0;
  const auto input =
      noFinite ? ip_test::BuildScalarValuesImage<float64>(dataStructure, {std::numeric_limits<float64>::quiet_NaN(), -inf, inf}) : ip_test::BuildScalarValuesImage<int32>(dataStructure, {100, 102});
  const ShapeType shape{1, 1, noFinite ? usize{3} : usize{2}};
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  auto args = ImageArguments(filter, input, "Thresholded");
  args.insertOrAssign(ThresholdMaximumConnectedComponentsImageFilter::k_MinimumObjectSizeInPixels_Key, std::make_any<uint32>(0));
  const std::array<float64, 4> upperBounds{65536, 99, 65536, 65536};
  args.insertOrAssign(ThresholdMaximumConnectedComponentsImageFilter::k_UpperBoundary_Key, std::make_any<float64>(upperBounds.at(variant)));
  args.insertOrAssign(ThresholdMaximumConnectedComponentsImageFilter::k_InsideValue_Key, std::make_any<uint8>(1));
  args.insertOrAssign(ThresholdMaximumConnectedComponentsImageFilter::k_OutsideValue_Key, std::make_any<uint8>(outside));
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().size() == (variant == 1 ? 1 : 0));
  if(variant == 1)
  {
    REQUIRE(result.result.warnings().front().code == -28615);
    REQUIRE(result.result.warnings().front().message.find("empty native intensity band") != std::string::npos);
  }
  const auto thresholded = input.replaceName("Thresholded");
  const std::vector<uint8> expected = variant == 0 ? std::vector<uint8>{0, 1} : std::vector<uint8>(noFinite ? 3 : 2, outside);
  REQUIRE(Read<uint8>(dataStructure, thresholded, shape, expectedStore) == expected);
  if(outside == 7)
  {
    // CC treats all nonzero values as foreground, including the documented expert Outside Value.
    const auto direct = Components(dataStructure, thresholded, "DirectComponents");
    REQUIRE(Read<uint32>(dataStructure, direct, shape, expectedStore) == std::vector<uint32>{1, 1, 1});
  }
  const auto desired = Select(dataStructure, thresholded, 1, 1, "DesiredInside");
  const std::vector<uint8> expectedDesired = variant == 0 ? std::vector<uint8>{0, 1} : std::vector<uint8>(noFinite ? 3 : 2, 0);
  REQUIRE(Read<uint8>(dataStructure, desired, shape, expectedStore) == expectedDesired);
  const auto labels = Components(dataStructure, desired, "Components");
  const std::vector<uint32> expectedLabels = variant == 0 ? std::vector<uint32>{0, 1} : std::vector<uint32>(noFinite ? 3 : 2, 0);
  REQUIRE(Read<uint32>(dataStructure, labels, shape, expectedStore) == expectedLabels);
  REQUIRE(Read<uint8>(dataStructure, thresholded, shape, expectedStore) == expected);
  if(noFinite)
  {
    const auto sourceValues = Read<float64>(dataStructure, input, shape, expectedStore);
    REQUIRE(std::isnan(sourceValues[0]));
    REQUIRE(sourceValues[1] == -inf);
    REQUIRE(sourceValues[2] == inf);
  }
  else
  {
    REQUIRE(Read<int32>(dataStructure, input, shape, expectedStore) == std::vector<int32>{100, 102});
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

void SetGeometry(DataStructure& dataStructure)
{
  ImageGeom* geometryPtr = nullptr;
  REQUIRE_NOTHROW(geometryPtr = &dataStructure.getDataRefAs<ImageGeom>(DataPath({"Image Geometry"})));
  const auto spacingResult = geometryPtr->setSpacing({1, 2, 3});
  SIMPLNX_RESULT_REQUIRE_VALID(spacingResult);
  const auto originResult = geometryPtr->setOrigin({4, 5, 6});
  SIMPLNX_RESULT_REQUIRE_VALID(originResult);
  geometryPtr->setUnits(IGeometry::LengthUnit::Millimeter);
}

void CheckGeometry(DataStructure& dataStructure, const SizeVec3Type& dimensions)
{
  const ImageGeom* geometryPtr = nullptr;
  REQUIRE_NOTHROW(geometryPtr = &dataStructure.getDataRefAs<ImageGeom>(DataPath({"Image Geometry"})));
  REQUIRE(geometryPtr->getDimensions() == dimensions);
  REQUIRE(geometryPtr->getSpacing() == FloatVec3Type{1, 2, 3});
  REQUIRE(geometryPtr->getOrigin() == FloatVec3Type{4, 5, 6});
  REQUIRE(geometryPtr->getUnits() == IGeometry::LengthUnit::Millimeter);
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)
} // namespace image_integration
