#include "simplnx/Utilities/ImageProcessing/IsoContourDistanceEngine.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <type_traits>
#include <utility>
#include <vector>

using namespace nx::core;
using namespace nx::core::image_processing;

namespace
{
usize AxisCoordinate(int axis, usize x, usize y, usize z)
{
  if(axis == 0)
  {
    return x;
  }
  return axis == 1 ? y : z;
}

usize FlatIndex(usize x, usize y, usize z, usize dimX, usize dimY)
{
  return (z * dimY + y) * dimX + x;
}

template <class T>
class CountingDataStore : public DataStore<T>
{
public:
  using TransferRangeType = std::pair<usize, usize>;
  using DataStore<T>::DataStore;

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    ++m_ReadCount;
    m_ReadValues += buffer.size();
    m_ReadRanges.emplace_back(startIndex, buffer.size());
    return DataStore<T>::copyIntoBuffer(startIndex, buffer);
  }

  Result<> copyFromBuffer(usize startIndex, nonstd::span<const T> buffer) override
  {
    ++m_WriteCount;
    m_WrittenValues += buffer.size();
    m_MaxWriteValues = std::max(m_MaxWriteValues, buffer.size());
    m_WriteRanges.emplace_back(startIndex, buffer.size());
    return DataStore<T>::copyFromBuffer(startIndex, buffer);
  }

  [[nodiscard]] usize readCount() const noexcept
  {
    return m_ReadCount;
  }

  [[nodiscard]] usize readValues() const noexcept
  {
    return m_ReadValues;
  }

  [[nodiscard]] usize writeCount() const noexcept
  {
    return m_WriteCount;
  }

  [[nodiscard]] usize writtenValues() const noexcept
  {
    return m_WrittenValues;
  }

  [[nodiscard]] usize maxWriteValues() const noexcept
  {
    return m_MaxWriteValues;
  }

  [[nodiscard]] const std::vector<TransferRangeType>& readRanges() const noexcept
  {
    return m_ReadRanges;
  }

  [[nodiscard]] const std::vector<TransferRangeType>& writeRanges() const noexcept
  {
    return m_WriteRanges;
  }

private:
  mutable usize m_ReadCount = 0;
  mutable usize m_ReadValues = 0;
  mutable std::vector<TransferRangeType> m_ReadRanges;
  usize m_WriteCount = 0;
  usize m_WrittenValues = 0;
  usize m_MaxWriteValues = 0;
  std::vector<TransferRangeType> m_WriteRanges;
};

template <class T>
class OocReportingDataStore : public CountingDataStore<T>
{
public:
  using CountingDataStore<T>::CountingDataStore;

  IDataStore::StoreType getStoreType() const override
  {
    return IDataStore::StoreType::OutOfCore;
  }
};

template <class T>
class CancelOnReadDataStore : public OocReportingDataStore<T>
{
public:
  CancelOnReadDataStore(ShapeType tupleShape, ShapeType componentShape, T initValue, std::atomic_bool& shouldCancel)
  : OocReportingDataStore<T>(std::move(tupleShape), std::move(componentShape), initValue)
  , m_ShouldCancel(shouldCancel)
  {
  }

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    Result<> result = OocReportingDataStore<T>::copyIntoBuffer(startIndex, buffer);
    if(result.valid())
    {
      m_ShouldCancel = true;
    }
    return result;
  }

private:
  std::atomic_bool& m_ShouldCancel;
};

template <class T>
class FailingReadDataStore : public OocReportingDataStore<T>
{
public:
  static constexpr int32 k_ErrorCode = -8630;
  using OocReportingDataStore<T>::OocReportingDataStore;

  Result<> copyIntoBuffer(usize /*unused*/, nonstd::span<T> /*unused*/) const override
  {
    return MakeErrorResult(k_ErrorCode, "The test input store rejected a bulk read.");
  }
};

template <class T>
class FailingWriteDataStore : public OocReportingDataStore<T>
{
public:
  static constexpr int32 k_ErrorCode = -8631;
  using OocReportingDataStore<T>::OocReportingDataStore;

  Result<> copyFromBuffer(usize /*unused*/, nonstd::span<const T> /*unused*/) override
  {
    return MakeErrorResult(k_ErrorCode, "The test output store rejected a bulk write.");
  }
};

// ScopedBudget sets the shared working-memory budget for one test.
// The destructor restores the previous budget after normal completion or a failed assertion.
class ScopedBudget
{
public:
  explicit ScopedBudget(uint64 budgetBytes)
  : m_Manager(CacheMemoryBudgetManager::Instance())
  , m_PreviousBudget(m_Manager.budgetBytes())
  {
    m_Manager.clear();
    m_Manager.setBudgetBytes(budgetBytes);
  }
  ~ScopedBudget()
  {
    m_Manager.setBudgetBytes(m_PreviousBudget);
  }
  ScopedBudget(const ScopedBudget&) = delete;
  ScopedBudget(ScopedBudget&&) = delete;
  ScopedBudget& operator=(const ScopedBudget&) = delete;
  ScopedBudget& operator=(ScopedBudget&&) = delete;

private:
  CacheMemoryBudgetManager& m_Manager;
  uint64 m_PreviousBudget;
};

template <class T>
std::vector<float32> ReferenceIsoContour(const std::vector<T>& field, usize dimX, usize dimY, usize dimZ, float64 levelSet, float64 farValue, FloatVec3Type spacing)
{
  using RealTType = image_processing::detail::IsoRealType<T>;
  const RealTType level = static_cast<RealTType>(levelSet);
  const float32 positiveFar = static_cast<float32>(farValue);
  const float32 negativeFar = -positiveFar;
  const std::array<double, 3> physicalSpacing = {static_cast<double>(spacing[0]), static_cast<double>(spacing[1]), static_cast<double>(spacing[2])};
  const int64 maxX = static_cast<int64>(dimX) - 1;
  const int64 maxY = static_cast<int64>(dimY) - 1;
  const int64 maxZ = static_cast<int64>(dimZ) - 1;
  const auto sampleIndex = [&](int64 x, int64 y, int64 z) {
    const usize clampedX = static_cast<usize>(std::clamp(x, int64{0}, maxX));
    const usize clampedY = static_cast<usize>(std::clamp(y, int64{0}, maxY));
    const usize clampedZ = static_cast<usize>(std::clamp(z, int64{0}, maxZ));
    return FlatIndex(clampedX, clampedY, clampedZ, dimX, dimY);
  };
  const auto sampleReal = [&](int64 x, int64 y, int64 z) -> RealTType { return static_cast<RealTType>(field[sampleIndex(x, y, z)]); };
  const auto sampleFloat = [&](int64 x, int64 y, int64 z) -> float32 { return static_cast<float32>(field[sampleIndex(x, y, z)]); };

  std::vector<float32> output(field.size());
  for(usize zIndex = 0; zIndex < dimZ; ++zIndex)
  {
    const int64 z = static_cast<int64>(zIndex);
    for(usize yIndex = 0; yIndex < dimY; ++yIndex)
    {
      const int64 y = static_cast<int64>(yIndex);
      for(usize xIndex = 0; xIndex < dimX; ++xIndex)
      {
        const int64 x = static_cast<int64>(xIndex);
        const RealTType center = sampleReal(x, y, z);
        float32 best = 0.0f;
        if(center > level)
        {
          best = positiveFar;
        }
        else if(center < level)
        {
          best = negativeFar;
        }

        const auto evaluateEdge = [&](int64 edgeX, int64 edgeY, int64 edgeZ, int32 axis, bool targetIsFirst) {
          const int64 neighborX = edgeX + (axis == 0 ? 1 : 0);
          const int64 neighborY = edgeY + (axis == 1 ? 1 : 0);
          const int64 neighborZ = edgeZ + (axis == 2 ? 1 : 0);
          const RealTType val0 = sampleReal(edgeX, edgeY, edgeZ) - level;
          const RealTType val1 = sampleReal(neighborX, neighborY, neighborZ) - level;
          const bool sign = val0 > RealTType{0};
          if(sign == (val1 > RealTType{0}))
          {
            return;
          }

          std::array<RealTType, 3> gradient0{};
          std::array<RealTType, 3> gradient1{};
          for(int32 gradientAxis = 0; gradientAxis < 3; ++gradientAxis)
          {
            const int64 gradientX = gradientAxis == 0 ? 1 : 0;
            const int64 gradientY = gradientAxis == 1 ? 1 : 0;
            const int64 gradientZ = gradientAxis == 2 ? 1 : 0;
            gradient0[gradientAxis] = sampleReal(edgeX + gradientX, edgeY + gradientY, edgeZ + gradientZ) - sampleReal(edgeX - gradientX, edgeY - gradientY, edgeZ - gradientZ);
            const float32 positive = sampleFloat(neighborX + gradientX, neighborY + gradientY, neighborZ + gradientZ);
            const float32 negative = sampleFloat(neighborX - gradientX, neighborY - gradientY, neighborZ - gradientZ);
            gradient1[gradientAxis] = static_cast<RealTType>(positive - negative);
          }

          const RealTType difference = sign ? val0 - val1 : val1 - val0;
          if(difference < std::numeric_limits<RealTType>::min())
          {
            return;
          }
          std::array<RealTType, 3> gradient{};
          RealTType norm = RealTType{0};
          for(int32 gradientAxis = 0; gradientAxis < 3; ++gradientAxis)
          {
            gradient[gradientAxis] = (gradient0[gradientAxis] * RealTType{0.5} + gradient1[gradientAxis] * RealTType{0.5}) / (RealTType{2} * physicalSpacing[static_cast<usize>(gradientAxis)]);
            norm += gradient[gradientAxis] * gradient[gradientAxis];
          }
          norm = std::sqrt(norm);
          if(norm < std::numeric_limits<RealTType>::min())
          {
            return;
          }

          const usize edgeAxis = static_cast<usize>(axis);
          const RealTType scale = std::abs(gradient[edgeAxis]) * physicalSpacing[edgeAxis] / norm / difference;
          const RealTType candidate = (targetIsFirst ? val0 : val1) * scale;
          if(std::abs(static_cast<double>(candidate)) < std::abs(static_cast<double>(best)))
          {
            best = static_cast<float32>(candidate);
          }
        };

        if(z > 0)
        {
          evaluateEdge(x, y, z - 1, 2, false);
        }
        if(y > 0)
        {
          evaluateEdge(x, y - 1, z, 1, false);
        }
        if(x > 0)
        {
          evaluateEdge(x - 1, y, z, 0, false);
        }
        if(x + 1 < static_cast<int64>(dimX))
        {
          evaluateEdge(x, y, z, 0, true);
        }
        if(y + 1 < static_cast<int64>(dimY))
        {
          evaluateEdge(x, y, z, 1, true);
        }
        if(z + 1 < static_cast<int64>(dimZ))
        {
          evaluateEdge(x, y, z, 2, true);
        }
        output[FlatIndex(xIndex, yIndex, zIndex, dimX, dimY)] = best;
      }
    }
  }
  return output;
}

enum class IsoFieldMode
{
  Dense,
  Band,
  Flat,
  Level
};

template <class T>
std::vector<T> MakeIsoField(usize dimX, usize dimY, usize dimZ, uint32 seed, IsoFieldMode mode)
{
  constexpr float64 k_LevelSet = 10.0;
  std::vector<T> field(dimX * dimY * dimZ);
  if(mode == IsoFieldMode::Flat)
  {
    std::fill(field.begin(), field.end(), static_cast<T>(15));
    return field;
  }
  if(mode == IsoFieldMode::Band)
  {
    const double centerX = (static_cast<double>(dimX) - 1.0) * 0.5;
    const double centerY = (static_cast<double>(dimY) - 1.0) * 0.5;
    const double centerZ = (static_cast<double>(dimZ) - 1.0) * 0.5;
    const double radius = static_cast<double>(std::min({dimX, dimY, dimZ})) / 3.0;
    const double radiusSquared = radius * radius;
    for(usize z = 0; z < dimZ; ++z)
    {
      for(usize y = 0; y < dimY; ++y)
      {
        for(usize x = 0; x < dimX; ++x)
        {
          const double deltaX = static_cast<double>(x) - centerX;
          const double deltaY = static_cast<double>(y) - centerY;
          const double deltaZ = static_cast<double>(z) - centerZ;
          field[FlatIndex(x, y, z, dimX, dimY)] = static_cast<T>(deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ <= radiusSquared ? 15 : 3);
        }
      }
    }
    return field;
  }

  std::mt19937 generator(seed);
  if constexpr(std::is_floating_point_v<T>)
  {
    std::uniform_real_distribution<float64> distribution(0.0, 20.0);
    for(T& value : field)
    {
      value = static_cast<T>(distribution(generator));
    }
  }
  else
  {
    std::uniform_int_distribution<int32> distribution(0, 20);
    for(T& value : field)
    {
      value = static_cast<T>(distribution(generator));
    }
  }
  if(mode == IsoFieldMode::Level)
  {
    for(usize index = 0; index < field.size(); index += 3)
    {
      field[index] = static_cast<T>(k_LevelSet);
    }
  }
  return field;
}

template <class T>
std::vector<float32> RunDirect(const std::vector<T>& field, const SizeVec3Type& dims, float64 levelSet, float64 farValue, FloatVec3Type spacing)
{
  DataStore<T> inputStore(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, T{});
  for(usize index = 0; index < field.size(); ++index)
  {
    inputStore.setValue(index, field[index]);
  }
  DataStore<float32> outputStore(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, 0.0f);
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};
  IsoContourDistance<T> engine(inputStore, outputStore, dims, levelSet, farValue, std::move(spacing), shouldCancel, messageHandler);
  const Result<> engineResult = engine();
  SIMPLNX_RESULT_REQUIRE_VALID(engineResult);
  std::vector<float32> output(field.size());
  for(usize index = 0; index < output.size(); ++index)
  {
    output[index] = outputStore.getValue(index);
  }
  return output;
}

struct IsoContourCountingResult
{
  using TransferRangeType = std::pair<usize, usize>;

  std::vector<float32> output;
  usize read_count = 0;
  usize read_values = 0;
  usize write_count = 0;
  usize written_values = 0;
  usize max_write_values = 0;
  std::vector<TransferRangeType> read_ranges;
  std::vector<TransferRangeType> write_ranges;
};

template <class T>
IsoContourCountingResult RunSlabCounting(const std::vector<T>& field, const SizeVec3Type& dims, uint64 budgetBytes, float64 levelSet, float64 farValue, FloatVec3Type spacing)
{
  ScopedBudget budget(budgetBytes);
  OocReportingDataStore<T> inputStore(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, T{});
  OocReportingDataStore<float32> outputStore(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, -999.0f);
  for(usize index = 0; index < field.size(); ++index)
  {
    inputStore.setValue(index, field[index]);
  }

  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};
  IsoContourDistance<T> engine(inputStore, outputStore, dims, levelSet, farValue, std::move(spacing), shouldCancel, messageHandler);
  const Result<> engineResult = engine();
  SIMPLNX_RESULT_REQUIRE_VALID(engineResult);
  std::vector<float32> output(field.size());
  for(usize index = 0; index < output.size(); ++index)
  {
    output[index] = outputStore.getValue(index);
  }
  REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
  return {std::move(output),           inputStore.readCount(),       inputStore.readValues(), outputStore.writeCount(),
          outputStore.writtenValues(), outputStore.maxWriteValues(), inputStore.readRanges(), outputStore.writeRanges()};
}

void RequireBitIdentical(const std::vector<float32>& actual, const std::vector<float32>& expected)
{
  REQUIRE(actual.size() == expected.size());
  for(usize index = 0; index < actual.size(); ++index)
  {
    CAPTURE(index);
    REQUIRE(std::bit_cast<uint32>(actual[index]) == std::bit_cast<uint32>(expected[index]));
  }
}

template <class T>
std::vector<float32> RunEngine(const std::vector<T>& field, usize dx, usize dy, usize dz, float64 levelSet, float64 farValue, FloatVec3Type spacing)
{
  return RunDirect(field, SizeVec3Type{dx, dy, dz}, levelSet, farValue, std::move(spacing));
}
} // namespace

TEMPLATE_TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: direct route matches the serial gather", "[NXImageProcessing][IsoContourDistanceEngine]", uint8, int16, float32, float64)
{
  using T = TestType;
  constexpr float64 k_LevelSet = 10.0;
  constexpr float64 k_FarValue = 100.0;
  const FloatVec3Type kUnitSpacing{1.0f, 1.0f, 1.0f};
  const std::array<SizeVec3Type, 10> dimensions = {SizeVec3Type{1, 1, 1}, SizeVec3Type{1, 1, 7}, SizeVec3Type{7, 1, 1},    SizeVec3Type{1, 5, 1},  SizeVec3Type{2, 2, 2},
                                                   SizeVec3Type{3, 3, 3}, SizeVec3Type{7, 6, 5}, SizeVec3Type{17, 13, 11}, SizeVec3Type{33, 9, 7}, SizeVec3Type{5, 40, 6}};
  constexpr std::array<IsoFieldMode, 4> k_Modes = {IsoFieldMode::Dense, IsoFieldMode::Band, IsoFieldMode::Flat, IsoFieldMode::Level};

  for(usize dimensionsIndex = 0; dimensionsIndex < dimensions.size(); ++dimensionsIndex)
  {
    const SizeVec3Type& dims = dimensions[dimensionsIndex];
    DYNAMIC_SECTION(dims[0] << "x" << dims[1] << "x" << dims[2])
    {
      for(const IsoFieldMode mode : k_Modes)
      {
        CAPTURE(mode);
        const std::vector<T> field = MakeIsoField<T>(dims[0], dims[1], dims[2], uint32{0x15C00001u} + static_cast<uint32>(dimensionsIndex), mode);
        const std::vector<float32> expected = ReferenceIsoContour(field, dims[0], dims[1], dims[2], k_LevelSet, k_FarValue, kUnitSpacing);
        const std::vector<float32> actual = RunDirect(field, dims, k_LevelSet, k_FarValue, kUnitSpacing);
        RequireBitIdentical(actual, expected);
      }
    }
  }

  if constexpr(std::is_same_v<T, uint8> || std::is_same_v<T, float64>)
  {
    const SizeVec3Type kDims{7, 6, 5};
    const FloatVec3Type kSpacing{0.5f, 2.0f, 1.25f};
    const std::vector<T> field = MakeIsoField<T>(kDims[0], kDims[1], kDims[2], uint32{0x15C0A115u}, IsoFieldMode::Dense);
    const std::vector<float32> expected = ReferenceIsoContour(field, kDims[0], kDims[1], kDims[2], k_LevelSet, k_FarValue, kSpacing);
    const std::vector<float32> actual = RunDirect(field, kDims, k_LevelSet, k_FarValue, kSpacing);
    RequireBitIdentical(actual, expected);
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: slab route matches the serial gather at every slab depth", "[NXImageProcessing][IsoContourDistanceEngine][WorkingMemory]", uint8,
                   float32)
{
  using T = TestType;
  constexpr float64 k_LevelSet = 10.0;
  constexpr float64 k_FarValue = 100.0;
  const FloatVec3Type kSpacing{1.0f, 1.0f, 1.0f};
  const std::array<SizeVec3Type, 5> dimensions = {SizeVec3Type{7, 6, 5}, SizeVec3Type{17, 13, 11}, SizeVec3Type{5, 40, 6}, SizeVec3Type{9, 8, 2}, SizeVec3Type{9, 8, 3}};
  constexpr std::array<IsoFieldMode, 2> k_Modes = {IsoFieldMode::Dense, IsoFieldMode::Band};

  for(usize dimensionsIndex = 0; dimensionsIndex < dimensions.size(); ++dimensionsIndex)
  {
    const SizeVec3Type& dims = dimensions[dimensionsIndex];
    const uint64 sliceValues = dims[0] * dims[1];
    const uint64 planeInputBytes = sliceValues * sizeof(T);
    const uint64 planeOutputBytes = sliceValues * sizeof(float32);
    const uint64 usefulBytes = dims[2] * (planeInputBytes + planeOutputBytes);
    const uint64 partialGrant = std::min(5 * planeInputBytes + planeOutputBytes - 1, usefulBytes - 1);
    std::vector<std::pair<uint64, usize>> budgets = {{4 * partialGrant, 1}};
    const uint64 twoCoreGrant = 6 * planeInputBytes + 2 * planeOutputBytes;
    if(twoCoreGrant < usefulBytes)
    {
      budgets.emplace_back(4 * twoCoreGrant, 2);
    }
    budgets.emplace_back(4 * usefulBytes, dims[2]);

    for(const IsoFieldMode mode : k_Modes)
    {
      const std::vector<T> field = MakeIsoField<T>(dims[0], dims[1], dims[2], uint32{0x15C05A81u} + static_cast<uint32>(dimensionsIndex), mode);
      const std::vector<float32> expected = ReferenceIsoContour(field, dims[0], dims[1], dims[2], k_LevelSet, k_FarValue, kSpacing);
      for(const auto& [budgetBytes, expectedCorePlanes] : budgets)
      {
        DYNAMIC_SECTION(dims[0] << "x" << dims[1] << "x" << dims[2] << " mode " << static_cast<int32>(mode) << " core " << expectedCorePlanes)
        {
          const auto plan = image_processing::detail::PlanIsoContourSlab<T>(dims, budgetBytes / 4);
          REQUIRE(plan.core_planes == expectedCorePlanes);
          const IsoContourCountingResult result = RunSlabCounting(field, dims, budgetBytes, k_LevelSet, k_FarValue, kSpacing);
          RequireBitIdentical(result.output, expected);
          REQUIRE(result.read_values == dims[2] * sliceValues);
          const usize numberOfSlabs = (dims[2] + expectedCorePlanes - 1) / expectedCorePlanes;
          std::vector<IsoContourCountingResult::TransferRangeType> expectedWriteRanges;
          for(usize z0 = 0; z0 < dims[2]; z0 += expectedCorePlanes)
          {
            expectedWriteRanges.emplace_back(z0 * sliceValues, std::min(expectedCorePlanes, dims[2] - z0) * sliceValues);
          }
          REQUIRE(result.read_count <= 2 * numberOfSlabs);
          REQUIRE(result.write_count == numberOfSlabs);
          REQUIRE(result.write_ranges == expectedWriteRanges);
          REQUIRE(result.max_write_values == plan.core_planes * sliceValues);
          if(plan.core_planes == dims[2])
          {
            REQUIRE(result.read_count == 1);
          }
        }
      }
    }
  }
}

// A pure-axis unit-slope ramp has one level-set crossing between the two planes that bracket the level set.
// The sub-pixel formula gives the exact signed physical distance for those two planes.
// Every other voxel stays at the signed far value. This test checks each axis, sign, and spacing weight.
TEMPLATE_TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: axis ramp == analytic signed distance", "[NXImageProcessing][IsoContourDistanceEngine]", uint8, int16, int32, float32, float64)
{
  using T = TestType;
  const int axis = GENERATE(0, 1, 2);
  const bool aniso = GENERATE(false, true);
  const FloatVec3Type spacing = aniso ? FloatVec3Type{2.0f, 1.5f, 3.0f} : FloatVec3Type{1.0f, 1.0f, 1.0f};
  constexpr float64 k_Level = 2.5;
  constexpr float32 k_Far = 10.0f;
  CAPTURE(axis, aniso);

  constexpr usize k_Dx = 6;
  constexpr usize k_Dy = 5;
  constexpr usize k_Dz = 4;
  std::vector<T> field(k_Dx * k_Dy * k_Dz, T{0});
  for(usize z = 0; z < k_Dz; ++z)
  {
    for(usize y = 0; y < k_Dy; ++y)
    {
      for(usize x = 0; x < k_Dx; ++x)
      {
        const usize coord = AxisCoordinate(axis, x, y, z);
        field[FlatIndex(x, y, z, k_Dx, k_Dy)] = static_cast<T>(coord);
      }
    }
  }

  const std::vector<float32> out = RunEngine<T>(field, k_Dx, k_Dy, k_Dz, k_Level, k_Far, spacing);
  const float32 sp = spacing[static_cast<usize>(axis)];

  for(usize z = 0; z < k_Dz; ++z)
  {
    for(usize y = 0; y < k_Dy; ++y)
    {
      for(usize x = 0; x < k_Dx; ++x)
      {
        const int64 coord = static_cast<int64>(AxisCoordinate(axis, x, y, z));
        const float32 got = out[FlatIndex(x, y, z, k_Dx, k_Dy)];
        INFO("axis " << axis << " coord " << coord << " aniso " << aniso);
        if(coord == 2 || coord == 3)
        {
          REQUIRE(got == Approx(static_cast<float32>((static_cast<float64>(coord) - k_Level)) * sp).epsilon(1e-5));
        }
        else if(coord < 2)
        {
          REQUIRE(got == -k_Far);
        }
        else
        {
          REQUIRE(got == k_Far);
        }
      }
    }
  }
}

// A field entirely above or below the level set has no crossing.
// Each voxel receives the applicable signed far value. A voxel on the level set receives zero.
TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: init and far regions", "[NXImageProcessing][IsoContourDistanceEngine]")
{
  constexpr usize k_Dx = 5;
  constexpr usize k_Dy = 4;
  constexpr usize k_Dz = 3;
  const float64 levelSet = GENERATE(0.0, 3.0, -1.0);
  const float64 farValue = GENERATE(10.0, 4.0);
  CAPTURE(levelSet, farValue);

  SECTION("all above -> +far")
  {
    std::vector<int32> field(k_Dx * k_Dy * k_Dz, static_cast<int32>(levelSet) + 5);
    const std::vector<float32> out = RunEngine<int32>(field, k_Dx, k_Dy, k_Dz, levelSet, farValue, FloatVec3Type{1.0f, 1.0f, 1.0f});
    for(float32 v : out)
    {
      REQUIRE(v == static_cast<float32>(farValue));
    }
  }
  SECTION("all below -> -far")
  {
    std::vector<int32> field(k_Dx * k_Dy * k_Dz, static_cast<int32>(levelSet) - 5);
    const std::vector<float32> out = RunEngine<int32>(field, k_Dx, k_Dy, k_Dz, levelSet, farValue, FloatVec3Type{1.0f, 1.0f, 1.0f});
    for(float32 v : out)
    {
      REQUIRE(v == -static_cast<float32>(farValue));
    }
  }
  SECTION("exactly on level set -> 0")
  {
    std::vector<float32> field(k_Dx * k_Dy * k_Dz, static_cast<float32>(levelSet));
    const std::vector<float32> out = RunEngine<float32>(field, k_Dx, k_Dy, k_Dz, levelSet, farValue, FloatVec3Type{1.0f, 1.0f, 1.0f});
    for(float32 v : out)
    {
      REQUIRE(v == 0.0f);
    }
  }
}

// Radial field: interior of the contour is negative, exterior positive, and all outputs are finite.
TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: radial sign + finiteness", "[NXImageProcessing][IsoContourDistanceEngine]")
{
  constexpr usize k_D = 15;
  const float64 c = 7.0;
  const float64 radius = 4.0;
  std::vector<float32> field(k_D * k_D * k_D);
  for(usize z = 0; z < k_D; ++z)
  {
    for(usize y = 0; y < k_D; ++y)
    {
      for(usize x = 0; x < k_D; ++x)
      {
        const float64 dxc = static_cast<float64>(x) - c;
        const float64 dyc = static_cast<float64>(y) - c;
        const float64 dzc = static_cast<float64>(z) - c;
        field[FlatIndex(x, y, z, k_D, k_D)] = static_cast<float32>(std::sqrt(dxc * dxc + dyc * dyc + dzc * dzc));
      }
    }
  }
  const std::vector<float32> out = RunEngine<float32>(field, k_D, k_D, k_D, radius, 100.0, FloatVec3Type{1.0f, 1.0f, 1.0f});
  for(float32 v : out)
  {
    REQUIRE(std::isfinite(v));
  }
  REQUIRE(out[FlatIndex(7, 7, 7, k_D, k_D)] < 0.0f); // center: deep interior
  REQUIRE(out[FlatIndex(0, 0, 0, k_D, k_D)] > 0.0f); // corner: far exterior
}

// Determinism: the same input yields byte-identical output on repeated runs.
TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: deterministic", "[NXImageProcessing][IsoContourDistanceEngine]")
{
  constexpr usize k_D = 12;
  std::vector<int16> field(k_D * k_D * k_D);
  for(usize i = 0; i < field.size(); ++i)
  {
    field[i] = static_cast<int16>((i * 7 + 3) % 11);
  }
  const std::vector<float32> a = RunEngine<int16>(field, k_D, k_D, k_D, 5.0, 10.0, FloatVec3Type{1.0f, 1.0f, 1.0f});
  const std::vector<float32> b = RunEngine<int16>(field, k_D, k_D, k_D, 5.0, 10.0, FloatVec3Type{1.0f, 1.0f, 1.0f});
  REQUIRE(a.size() == b.size());
  for(usize i = 0; i < a.size(); ++i)
  {
    REQUIRE(a[i] == b[i]);
  }
}

// A small grant makes the ring wrap across many slabs.
// The output must reproduce the analytic Z-ramp result.
TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: tall-volume streaming z-ramp", "[NXImageProcessing][IsoContourDistanceEngine]")
{
  constexpr usize k_Dx = 9;
  constexpr usize k_Dy = 8;
  constexpr usize k_Dz = 40;
  constexpr float32 k_Far = 50.0f;
  std::vector<int32> field(k_Dx * k_Dy * k_Dz);
  for(usize z = 0; z < k_Dz; ++z)
  {
    for(usize y = 0; y < k_Dy; ++y)
    {
      for(usize x = 0; x < k_Dx; ++x)
      {
        field[FlatIndex(x, y, z, k_Dx, k_Dy)] = static_cast<int32>(z);
      }
    }
  }
  constexpr uint64 k_PlaneInputBytes = k_Dx * k_Dy * sizeof(int32);
  constexpr uint64 k_PlaneOutputBytes = k_Dx * k_Dy * sizeof(float32);
  constexpr uint64 k_BudgetBytes = 4 * (5 * k_PlaneInputBytes + k_PlaneOutputBytes - 1);
  const IsoContourCountingResult result = RunSlabCounting(field, SizeVec3Type{k_Dx, k_Dy, k_Dz}, k_BudgetBytes, 2.5, k_Far, FloatVec3Type{1.0f, 1.0f, 1.0f});
  const std::vector<float32>& out = result.output;
  REQUIRE(result.read_values == field.size());
  REQUIRE(result.read_count <= 2 * k_Dz);
  for(usize z = 0; z < k_Dz; ++z)
  {
    const float32 got = out[FlatIndex(4, 4, z, k_Dx, k_Dy)];
    INFO("z " << z);
    if(z == 2 || z == 3)
    {
      REQUIRE(got == Approx(static_cast<float32>(z) - 2.5f).epsilon(1e-5));
    }
    else if(z < 2)
    {
      REQUIRE(got == -k_Far);
    }
    else
    {
      REQUIRE(got == k_Far);
    }
  }
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: validates stores and cancellation", "[NXImageProcessing][IsoContourDistanceEngine]")
{
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};

  SECTION("rejects mismatched stores")
  {
    DataStore<uint8> shortInput(ShapeType{63}, ShapeType{1}, uint8{0});
    DataStore<uint8> fullInput(ShapeType{64}, ShapeType{1}, uint8{0});
    DataStore<float32> shortOutput(ShapeType{63}, ShapeType{1}, 0.0f);
    DataStore<float32> fullOutput(ShapeType{64}, ShapeType{1}, 0.0f);

    IsoContourDistance<uint8> inputMismatch(shortInput, fullOutput, SizeVec3Type{4, 4, 4}, 0.0, 10.0, FloatVec3Type{1.0f, 1.0f, 1.0f}, shouldCancel, messageHandler);
    Result<> result = inputMismatch();
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == -8622);

    IsoContourDistance<uint8> outputMismatch(fullInput, shortOutput, SizeVec3Type{4, 4, 4}, 0.0, 10.0, FloatVec3Type{1.0f, 1.0f, 1.0f}, shouldCancel, messageHandler);
    result = outputMismatch();
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == -8623);
  }

  SECTION("pre-cancel preserves output")
  {
    constexpr float32 k_Poison = -12345.0f;
    DataStore<uint8> inputStore(ShapeType{4, 4, 4}, ShapeType{1}, uint8{1});
    DataStore<float32> outputStore(ShapeType{4, 4, 4}, ShapeType{1}, k_Poison);
    shouldCancel = true;
    IsoContourDistance<uint8> engine(inputStore, outputStore, SizeVec3Type{4, 4, 4}, 0.0, 10.0, FloatVec3Type{1.0f, 1.0f, 1.0f}, shouldCancel, messageHandler);
    const Result<> result = engine();
    REQUIRE(result.valid());
    for(const float32 value : outputStore)
    {
      REQUIRE(value == k_Poison);
    }
  }
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: slab plan derives the plane count from the grant", "[NXImageProcessing][IsoContourDistanceEngine]")
{
  constexpr uint64 k_MiB = 1024ULL * 1024ULL;
  const SizeVec3Type kLargeDims{512, 512, 128};

  const auto uint8Partial = image_processing::detail::PlanIsoContourSlab<uint8>(kLargeDims, 128 * k_MiB);
  REQUIRE(uint8Partial.core_planes == 101);
  REQUIRE(uint8Partial.input_planes == 105);
  REQUIRE(uint8Partial.input_bytes == 105ULL * 256 * 1024);
  REQUIRE(uint8Partial.output_bytes == 101 * k_MiB);

  const auto uint8Complete = image_processing::detail::PlanIsoContourSlab<uint8>(kLargeDims, 160 * k_MiB);
  REQUIRE(uint8Complete.core_planes == 128);
  REQUIRE(uint8Complete.input_planes == 128);
  REQUIRE(uint8Complete.input_bytes == 32 * k_MiB);
  REQUIRE(uint8Complete.output_bytes == 128 * k_MiB);

  const auto float64Partial = image_processing::detail::PlanIsoContourSlab<float64>(kLargeDims, 128 * k_MiB);
  REQUIRE(float64Partial.core_planes == 40);
  REQUIRE(float64Partial.input_planes == 44);
  REQUIRE(float64Partial.input_bytes == 44ULL * 2 * k_MiB);
  REQUIRE(float64Partial.output_bytes == 40 * k_MiB);

  const auto float64Thin = image_processing::detail::PlanIsoContourSlab<float64>(SizeVec3Type{1024, 1024, 2}, 20 * k_MiB);
  REQUIRE(float64Thin.core_planes == 1);
  REQUIRE(float64Thin.input_planes == 2);
  REQUIRE(float64Thin.input_bytes == 16 * k_MiB);
  REQUIRE(float64Thin.output_bytes == 4 * k_MiB);

  const SizeVec3Type kThreePlaneDims{9, 8, 3};
  constexpr uint64 k_ThreePlaneUsefulBytes = 3ULL * 9 * 8 * (sizeof(uint8) + sizeof(float32));
  const auto uint8Thin = image_processing::detail::PlanIsoContourSlab<uint8>(kThreePlaneDims, k_ThreePlaneUsefulBytes - 1);
  REQUIRE(uint8Thin.core_planes <= 2);
  REQUIRE(uint8Thin.input_planes == 3);

  const SizeVec3Type kSmallDims{5, 6, 7};
  const auto smallPartial = image_processing::detail::PlanIsoContourSlab<uint8>(kSmallDims, 512);
  REQUIRE(smallPartial.core_planes == 2);
  REQUIRE(smallPartial.input_planes == 6);
  REQUIRE(smallPartial.input_bytes == 180);
  REQUIRE(smallPartial.output_bytes == 240);

  const auto smallComplete = image_processing::detail::PlanIsoContourSlab<uint8>(kSmallDims, 2048);
  REQUIRE(smallComplete.core_planes == 7);
  REQUIRE(smallComplete.input_planes == 7);
  REQUIRE(smallComplete.input_bytes == 210);
  REQUIRE(smallComplete.output_bytes == 840);

  auto uint8Useful = image_processing::detail::IsoContourSlabUsefulBytes<uint8>(kLargeDims);
  SIMPLNX_RESULT_REQUIRE_VALID(uint8Useful);
  REQUIRE(uint8Useful.value() == 160 * k_MiB);
  auto float64Useful = image_processing::detail::IsoContourSlabUsefulBytes<float64>(kLargeDims);
  SIMPLNX_RESULT_REQUIRE_VALID(float64Useful);
  REQUIRE(float64Useful.value() == 384 * k_MiB);
  auto overflow = image_processing::detail::IsoContourSlabUsefulBytes<uint8>(SizeVec3Type{std::numeric_limits<usize>::max(), 2, 2});
  SIMPLNX_RESULT_REQUIRE_INVALID(overflow);
  REQUIRE(overflow.errors().front().code == -8626);
  auto zeroDimension = image_processing::detail::IsoContourSlabUsefulBytes<uint8>(SizeVec3Type{4, 4, 0});
  SIMPLNX_RESULT_REQUIRE_VALID(zeroDimension);
  REQUIRE(zeroDimension.value() == 0);
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: slab reservation follows the grant", "[NXImageProcessing][IsoContourDistanceEngine][WorkingMemory]")
{
  constexpr uint64 k_MiB = 1024ULL * 1024ULL;
  const SizeVec3Type kDims{512, 512, 128};
  auto usefulResult = image_processing::detail::IsoContourSlabUsefulBytes<uint8>(kDims);
  SIMPLNX_RESULT_REQUIRE_VALID(usefulResult);
  const usize usefulBytes = usefulResult.value();

  {
    ScopedBudget budget(512 * k_MiB);
    {
      auto reservation = ReserveWorkingMemory(usefulBytes, usefulBytes);
      REQUIRE(reservation.sizeBytes() == 128 * k_MiB);
      const auto plan = image_processing::detail::PlanIsoContourSlab<uint8>(kDims, reservation.sizeBytes());
      REQUIRE(plan.core_planes == 101);
      REQUIRE(plan.input_planes == 105);
    }
    REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
  }
  REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);

  {
    ScopedBudget budget(1024 * k_MiB);
    {
      auto reservation = ReserveWorkingMemory(usefulBytes, usefulBytes);
      REQUIRE(reservation.sizeBytes() == 160 * k_MiB);
      const auto plan = image_processing::detail::PlanIsoContourSlab<uint8>(kDims, reservation.sizeBytes());
      REQUIRE(plan.core_planes == 128);
      REQUIRE(plan.input_planes == 128);
    }
    REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
  }
  REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: slab route transfers follow the plan", "[NXImageProcessing][IsoContourDistanceEngine][WorkingMemory]")
{
  const SizeVec3Type kDims{5, 6, 7};
  const FloatVec3Type kSpacing{1.0f, 1.0f, 1.0f};
  const std::vector<uint8> field = MakeIsoField<uint8>(kDims[0], kDims[1], kDims[2], uint32{0x15C071A9u}, IsoFieldMode::Dense);
  const std::vector<float32> expected = ReferenceIsoContour(field, kDims[0], kDims[1], kDims[2], 10.0, 100.0, kSpacing);

  const IsoContourCountingResult partial = RunSlabCounting(field, kDims, 2048, 10.0, 100.0, kSpacing);
  RequireBitIdentical(partial.output, expected);
  const std::vector<IsoContourCountingResult::TransferRangeType> expectedPartialReads = {{0, 120}, {120, 60}, {180, 30}};
  const std::vector<IsoContourCountingResult::TransferRangeType> expectedPartialWrites = {{0, 60}, {60, 60}, {120, 60}, {180, 30}};
  REQUIRE(partial.read_ranges == expectedPartialReads);
  REQUIRE(partial.write_ranges == expectedPartialWrites);
  REQUIRE(partial.write_count == 4);
  REQUIRE(partial.read_values == 210);
  REQUIRE(partial.max_write_values == 60);

  const IsoContourCountingResult complete = RunSlabCounting(field, kDims, 8192, 10.0, 100.0, kSpacing);
  RequireBitIdentical(complete.output, expected);
  REQUIRE(complete.read_count == 1);
  REQUIRE(complete.write_count == 1);
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: slab route reads each input plane once", "[NXImageProcessing][IsoContourDistanceEngine][WorkingMemory]")
{
  const SizeVec3Type kDims{5, 6, 7};
  const FloatVec3Type kSpacing{1.0f, 1.0f, 1.0f};
  const std::vector<uint8> field = MakeIsoField<uint8>(kDims[0], kDims[1], kDims[2], uint32{0x15C091A9u}, IsoFieldMode::Dense);
  const IsoContourCountingResult result = RunSlabCounting(field, kDims, 2048, 10.0, 100.0, kSpacing);
  REQUIRE(result.read_values == 7ULL * 30);
  REQUIRE(result.written_values == 7ULL * 30);
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: direct route performs no bulk transfers", "[NXImageProcessing][IsoContourDistanceEngine]")
{
  const SizeVec3Type kDims{17, 13, 11};
  const FloatVec3Type kSpacing{1.0f, 1.0f, 1.0f};
  const std::vector<uint8> field = MakeIsoField<uint8>(kDims[0], kDims[1], kDims[2], uint32{0x15C0D17Eu}, IsoFieldMode::Dense);
  const std::vector<float32> expected = ReferenceIsoContour(field, kDims[0], kDims[1], kDims[2], 10.0, 100.0, kSpacing);
  CountingDataStore<uint8> inputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, uint8{0});
  CountingDataStore<float32> outputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, -999.0f);
  for(usize index = 0; index < field.size(); ++index)
  {
    inputStore.setValue(index, field[index]);
  }

  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};
  IsoContourDistance<uint8> engine(inputStore, outputStore, kDims, 10.0, 100.0, kSpacing, shouldCancel, messageHandler);
  const Result<> engineResult = engine();
  SIMPLNX_RESULT_REQUIRE_VALID(engineResult);
  std::vector<float32> actual(field.size());
  for(usize index = 0; index < actual.size(); ++index)
  {
    actual[index] = outputStore.getValue(index);
  }
  REQUIRE(inputStore.readCount() == 0);
  REQUIRE(outputStore.writeCount() == 0);
  RequireBitIdentical(actual, expected);
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: an OOC store overrides the forced in-core path", "[NXImageProcessing][IsoContourDistanceEngine][WorkingMemory]")
{
  ScopedBudget budget(2048);
  const SizeVec3Type kDims{5, 6, 7};
  const FloatVec3Type kSpacing{1.0f, 1.0f, 1.0f};
  const std::vector<uint8> field = MakeIsoField<uint8>(kDims[0], kDims[1], kDims[2], uint32{0x15C0F04Cu}, IsoFieldMode::Dense);
  OocReportingDataStore<uint8> inputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, uint8{0});
  OocReportingDataStore<float32> outputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, -999.0f);
  for(usize index = 0; index < field.size(); ++index)
  {
    inputStore.setValue(index, field[index]);
  }

  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};
  ForceInCoreAlgorithmGuard forceInCore;
  IsoContourDistance<uint8> engine(inputStore, outputStore, kDims, 10.0, 100.0, kSpacing, shouldCancel, messageHandler);
  const AlgorithmPathExecutionCounts countsBefore = GetAlgorithmPathExecutionCounts();
  const Result<> engineResult = engine();
  SIMPLNX_RESULT_REQUIRE_VALID(engineResult);
  const AlgorithmPathExecutionCounts countsAfter = GetAlgorithmPathExecutionCounts();
  REQUIRE(inputStore.readCount() > 0);
  REQUIRE(outputStore.writeCount() > 0);
  REQUIRE(countsAfter.in_core == countsBefore.in_core);
  REQUIRE(countsAfter.out_of_core == countsBefore.out_of_core + 1);
  REQUIRE(countsAfter.out_of_core_on_out_of_core_store == countsBefore.out_of_core_on_out_of_core_store + 1);
  REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: pre-cancelled run leaves the output untouched", "[NXImageProcessing][IsoContourDistanceEngine][WorkingMemory]")
{
  const SizeVec3Type kDims{9, 8, 7};
  constexpr float32 k_Poison = -999.0f;
  const FloatVec3Type kSpacing{1.0f, 1.0f, 1.0f};
  const std::vector<uint8> field = MakeIsoField<uint8>(kDims[0], kDims[1], kDims[2], uint32{0x15C0CA11u}, IsoFieldMode::Dense);
  std::atomic_bool shouldCancel{true};
  IFilter::MessageHandler messageHandler{};

  SECTION("direct route")
  {
    CountingDataStore<uint8> inputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, uint8{0});
    CountingDataStore<float32> outputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, k_Poison);
    for(usize index = 0; index < field.size(); ++index)
    {
      inputStore.setValue(index, field[index]);
    }
    IsoContourDistance<uint8> engine(inputStore, outputStore, kDims, 10.0, 100.0, kSpacing, shouldCancel, messageHandler);
    const Result<> result = engine();
    REQUIRE(result.valid());
    REQUIRE(inputStore.readCount() == 0);
    REQUIRE(outputStore.writeCount() == 0);
    for(const float32 value : outputStore)
    {
      REQUIRE(value == k_Poison);
    }
  }

  SECTION("slab route")
  {
    ScopedBudget budget(8192);
    OocReportingDataStore<uint8> inputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, uint8{0});
    OocReportingDataStore<float32> outputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, k_Poison);
    for(usize index = 0; index < field.size(); ++index)
    {
      inputStore.setValue(index, field[index]);
    }
    IsoContourDistance<uint8> engine(inputStore, outputStore, kDims, 10.0, 100.0, kSpacing, shouldCancel, messageHandler);
    const Result<> result = engine();
    REQUIRE(result.valid());
    REQUIRE(inputStore.readCount() == 0);
    REQUIRE(outputStore.writeCount() == 0);
    for(const float32 value : outputStore)
    {
      REQUIRE(value == k_Poison);
    }
    REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
  }
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: slab cancellation and transfer failures release the reservation", "[NXImageProcessing][IsoContourDistanceEngine][WorkingMemory]")
{
  ScopedBudget budget(2048);
  const SizeVec3Type kDims{5, 6, 7};
  constexpr float32 k_Poison = -999.0f;
  const FloatVec3Type kSpacing{1.0f, 1.0f, 1.0f};
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};

  SECTION("cancellation after the first read prevents output writes")
  {
    CancelOnReadDataStore<uint8> inputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, uint8{1}, shouldCancel);
    OocReportingDataStore<float32> outputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, k_Poison);
    IsoContourDistance<uint8> engine(inputStore, outputStore, kDims, 10.0, 100.0, kSpacing, shouldCancel, messageHandler);
    const Result<> result = engine();
    REQUIRE(result.valid());
    REQUIRE(inputStore.readCount() == 1);
    REQUIRE(outputStore.writeCount() == 0);
    REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
  }

  SECTION("read failure is returned")
  {
    FailingReadDataStore<uint8> inputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, uint8{1});
    OocReportingDataStore<float32> outputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, k_Poison);
    IsoContourDistance<uint8> engine(inputStore, outputStore, kDims, 10.0, 100.0, kSpacing, shouldCancel, messageHandler);
    const Result<> result = engine();
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == FailingReadDataStore<uint8>::k_ErrorCode);
    REQUIRE(outputStore.writeCount() == 0);
    REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
  }

  SECTION("write failure is returned")
  {
    OocReportingDataStore<uint8> inputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, uint8{1});
    FailingWriteDataStore<float32> outputStore(ShapeType{kDims[2], kDims[1], kDims[0]}, ShapeType{1}, k_Poison);
    IsoContourDistance<uint8> engine(inputStore, outputStore, kDims, 10.0, 100.0, kSpacing, shouldCancel, messageHandler);
    const Result<> result = engine();
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == FailingWriteDataStore<float32>::k_ErrorCode);
    REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
  }
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: 2D planner bounds row blocks and overwide tiles", "[NXImageProcessing][IsoContourDistanceEngine]")
{
  const auto benchmark = image_processing::detail::BuildIsoContour2DBufferPlan(5888, 5888, sizeof(uint8));
  REQUIRE(benchmark.valid);
  REQUIRE(benchmark.core_cols == 5888);
  REQUIRE(benchmark.core_rows > 1);
  REQUIRE(benchmark.resident_bytes <= image_processing::detail::k_IsoContour2DResidentLimit);

  for(const usize inputBytes : {sizeof(uint8), sizeof(uint64)})
  {
    const auto stress = image_processing::detail::BuildIsoContour2DBufferPlan(16385, 1025, inputBytes);
    CAPTURE(inputBytes);
    REQUIRE(stress.valid);
    REQUIRE(stress.core_cols == 16385);
    REQUIRE(stress.core_rows > 0);
    REQUIRE(stress.resident_bytes <= image_processing::detail::k_IsoContour2DResidentLimit);
  }

  const auto overwide = image_processing::detail::BuildIsoContour2DBufferPlan(100000000, 2, sizeof(uint8));
  REQUIRE(overwide.valid);
  REQUIRE(overwide.core_cols < 100000000);
  REQUIRE(overwide.core_rows == 1);
  REQUIRE(overwide.resident_bytes <= image_processing::detail::k_IsoContour2DResidentLimit);

  constexpr usize k_SmallLimit = 4995;
  const auto forcedTiled = image_processing::detail::BuildIsoContour2DBufferPlan(100, 8, sizeof(uint8), k_SmallLimit);
  REQUIRE(forcedTiled.valid);
  REQUIRE(forcedTiled.core_cols < 100);
  REQUIRE(forcedTiled.core_rows == 1);
  REQUIRE(forcedTiled.resident_bytes <= k_SmallLimit);

  const auto oneCell = image_processing::detail::BuildIsoContour2DBufferPlan(1, 1, sizeof(uint64));
  REQUIRE(oneCell.valid);
  REQUIRE(oneCell.resident_bytes <= image_processing::detail::k_IsoContour2DResidentLimit);
}

TEST_CASE("NXImageProcessing::IsoContourDistanceEngine: 2D planner rejects invalid and overflow dimensions", "[NXImageProcessing][IsoContourDistanceEngine]")
{
  const auto overflow = image_processing::detail::BuildIsoContour2DBufferPlan(std::numeric_limits<usize>::max(), std::numeric_limits<usize>::max(), sizeof(uint64));
  const auto zeroX = image_processing::detail::BuildIsoContour2DBufferPlan(0, 1, sizeof(uint8));
  const auto zeroY = image_processing::detail::BuildIsoContour2DBufferPlan(1, 0, sizeof(uint8));
  REQUIRE_FALSE(overflow.valid);
  REQUIRE(overflow.overflow);
  REQUIRE_FALSE(zeroX.valid);
  REQUIRE(zeroX.overflow);
  REQUIRE_FALSE(zeroY.valid);
  REQUIRE(zeroY.overflow);
}
