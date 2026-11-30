#include "ImageFilterIntegrationTestUtils.hpp"

#include "NXImageProcessing/Filters/BinaryThresholdImageFilter.hpp"
#include "NXImageProcessing/Filters/ConnectedComponentImageFilter.hpp"
#include "SimplnxCore/Filters/ComputeArrayStatisticsFilter.hpp"
#include "SimplnxCore/Filters/ConvertDataFilter.hpp"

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
#include <cmath>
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

void CheckSmoothingGradient(bool isStep, const std::vector<float32>& values, const std::vector<float32>& edges)
{
  REQUIRE(values.size() == 64);
  REQUIRE(edges.size() == 64);
  if(isStep)
  {
    // Smoothing spreads the edge into both neighboring columns while keeping the dark side on the left.
    REQUIRE(values[6] > 1.0e-3F);
    REQUIRE(values[6] < 0.5F);
    REQUIRE(values[9] > 0.5F);
    REQUIRE(values[9] < 1.0F - 1.0e-3F);
  }
  for(usize row = 0; row < 4; ++row)
  {
    const usize rowOffset = row * 16;
    for(usize column = 0; column < 16; ++column)
    {
      const usize index = rowOffset + column;
      CAPTURE(column, row);
      REQUIRE(std::isfinite(values[index]));
      REQUIRE(std::isfinite(edges[index]));
      if(!isStep)
      {
        REQUIRE(values[index] == Approx(4).margin(1.0e-6));
        REQUIRE(std::abs(edges[index]) <= 1.0e-6);
      }
      else
      {
        // Reflection/complement and row invariance are independent of the recursive implementation.
        const usize reflectedIndex = rowOffset + 15 - column;
        REQUIRE(values[index] + values[reflectedIndex] == Approx(1).margin(1.0e-5));
        REQUIRE(values[index] == Approx(values[column]).margin(1.0e-5));
        REQUIRE(edges[index] == Approx(edges[reflectedIndex]).margin(1.0e-5));
        REQUIRE(edges[index] == Approx(edges[column]).margin(1.0e-5));
        const usize left = rowOffset + (column == 0 ? 0 : column - 1);
        const usize right = rowOffset + std::min<usize>(15, column + 1);
        const float64 expectedGradient = 0.5 * std::abs(static_cast<float64>(values[right]) - values[left]);
        REQUIRE(edges[index] == Approx(expectedGradient).margin(1.0e-5));
        REQUIRE(edges[index] <= edges[rowOffset + 7] + 1.0e-5F);
        REQUIRE(edges[rowOffset + 7] > 0);
        REQUIRE(edges[rowOffset + 7] == Approx(edges[rowOffset + 8]).margin(1.0e-5));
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
