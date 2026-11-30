#pragma once

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/ImageProcessing/GaussianTemporaryStore.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageTransferResult.hpp"
#include "simplnx/Utilities/ImageProcessing/PointwiseEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/TerminalImageConversionReport.hpp"
#include "simplnx/Utilities/ImageProcessing/WorkingMemory.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <algorithm>
#include <functional>
#include <mutex>

#include <fmt/core.h>

#include <nonstd/span.hpp>

#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace nx::core::image_processing
{
struct RecursiveGaussianPassOptions
{
  static constexpr usize k_FallbackStagingBytes = 64ULL * 1024ULL * 1024ULL;
  static constexpr uint32 k_AdaptiveStagingNumerator = 1;
  static constexpr uint32 k_AdaptiveStagingDenominator = 8;
  static constexpr usize k_Default2DResidentLimit = 64ULL * 1024ULL * 1024ULL;
  usize staging_byte_budget = k_FallbackStagingBytes;
  bool use_in_memory_fast_path = true;
  bool checked_smoothing = false; ///< Use the smoothing filter's Float32 overflow rule at axis boundaries.
};

struct RecursiveGaussianPlaneAxis
{
  uint32 axis = 0;
  double sigma = 1.0;
  double spacing = 1.0;
  int order = 0;
  bool normalize_across_scale = false;
  bool checked_smoothing = false; ///< Use the smoothing filter's Float32 overflow rule at axis boundaries.
};

namespace detail
{
/**
 * @brief Converts a completed recurrence value to the Float32 precision stored between axes.
 * @param value Result of the Float64 recurrence.
 * @param checkedSmoothing Uses the smoothing filter's IEEE overflow boundary.
 * @return The Float32 value supplied to the next axis or terminal conversion.
 */
inline float32 NarrowRecursiveGaussianValue(float64 value, bool checkedSmoothing)
{
  return checkedSmoothing ? NarrowFloatingImageValue<float32>(value) : static_cast<float32>(value);
}

/**
 * @brief Identifies the endpoint of a failed transfer while keeping its error codes and warnings.
 * @param result Transfer result.
 * @param operation Read, write or creation operation that returned the result.
 * @param endpoint Array or scratch role used by the caller.
 * @return The transfer diagnostics with endpoint information on errors.
 */
inline Result<> WithRecursiveGaussianContext(Result<> result, std::string_view operation, std::string_view endpoint)
{
  if(result.invalid())
  {
    for(auto& error : result.errors())
    {
      error.message += fmt::format(" Gaussian {} of {}.", operation, endpoint);
    }
  }
  return result;
}

// Four-line batches are the computational unit, not the reporting unit. Group them so a worker
// enters the shared progress seam once per this many batches.
constexpr usize k_ProgressBatchGroup = 64;

template <class T, class StoreT>
const DataStore<T>* GetRecursiveGaussianDataStore(const StoreT& /*unused*/)
{
  return nullptr;
}

template <class T>
const DataStore<T>* GetRecursiveGaussianDataStore(const AbstractDataStore<T>& store)
{
  return dynamic_cast<const DataStore<T>*>(&store);
}

template <class T, class StoreT>
DataStore<T>* GetRecursiveGaussianDataStore(StoreT& /*unused*/)
{
  return nullptr;
}

template <class T>
DataStore<T>* GetRecursiveGaussianDataStore(AbstractDataStore<T>& store)
{
  return dynamic_cast<DataStore<T>*>(&store);
}

struct RecursiveGaussianStoragePlan
{
  bool use_temporary_record_store = false;
  std::string working_data_format;
};

struct RecursiveGaussian2DBufferPlan
{
  usize block_rows = 0;
  usize core_cols = 0;
  usize block_count = 0;
  usize resident_bytes = 0;
  bool valid = false;
  bool overflow = false;
};

struct RecursiveGaussian2DCheckpoint
{
  double input1 = 0.0;
  double input2 = 0.0;
  double input3 = 0.0;
  double output1 = 0.0;
  double output2 = 0.0;
  double output3 = 0.0;
  double output4 = 0.0;
};

/** @brief Selects raw fixed-record scratch for any actual OOC endpoint and preserves input-format precedence for the resident fallback. */
inline RecursiveGaussianStoragePlan SelectRecursiveGaussianStoragePlan(IDataStore::StoreType inputStoreType, std::string inputDataFormat, IDataStore::StoreType outputStoreType,
                                                                       std::string outputDataFormat)
{
  if(inputStoreType == IDataStore::StoreType::OutOfCore)
  {
    return {.use_temporary_record_store = true, .working_data_format = std::move(inputDataFormat)};
  }
  if(outputStoreType == IDataStore::StoreType::OutOfCore)
  {
    return {.use_temporary_record_store = true, .working_data_format = std::move(outputDataFormat)};
  }
  return {.use_temporary_record_store = false, .working_data_format = std::move(inputDataFormat)};
}

/**
 * @brief Selects the data format for a full-volume recursive-Gaussian working store.
 *
 * OOC input takes precedence, then OOC output; resident endpoints preserve the input format.
 */
inline std::string SelectRecursiveGaussianWorkingDataFormat(IDataStore::StoreType inputStoreType, std::string inputDataFormat, IDataStore::StoreType outputStoreType, std::string outputDataFormat)
{
  return SelectRecursiveGaussianStoragePlan(inputStoreType, std::move(inputDataFormat), outputStoreType, std::move(outputDataFormat)).working_data_format;
}

template <class SrcT>
usize ComputeRecursiveGaussianZBatchRowCount(const SizeVec3Type& dims, usize stagingByteBudget)
{
  if(dims[0] == 0 || dims[1] == 0 || dims[2] == 0)
  {
    return 1;
  }
  const usize maxStagedValues = std::max<usize>(1, stagingByteBudget / (sizeof(SrcT) + sizeof(float32)));
  const usize maximumRows = std::max<usize>(1, std::min<usize>(dims[1], maxStagedValues / dims[0] / dims[2]));
  const usize batchCount = 1 + (dims[1] - 1) / maximumRows;
  return 1 + (dims[1] - 1) / batchCount;
}

// Deriche 4th-order recursive-Gaussian coefficients, held in double (ITK's ScalarRealType == double for every scalar
// input type). Faithful port of itkRecursiveGaussianImageFilter.hxx (v5.4.4).
struct RecursiveGaussianCoefficients
{
  double n0{}, n1{}, n2{}, n3{};
  double d1{}, d2{}, d3{}, d4{};
  double m1{}, m2{}, m3{}, m4{};
  double bn1{}, bn2{}, bn3{}, bn4{};
  double bm1{}, bm2{}, bm3{}, bm4{};
};

// Port of RecursiveGaussianImageFilter::ComputeNCoefficients.
inline void ComputeNCoefficients(double sigmad, double A1, double B1, double W1, double L1, double A2, double B2, double W2, double L2, double& N0, double& N1, double& N2, double& N3, double& SN,
                                 double& DN, double& EN)
{
  const double sin1 = std::sin(W1 / sigmad);
  const double sin2 = std::sin(W2 / sigmad);
  const double cos1 = std::cos(W1 / sigmad);
  const double cos2 = std::cos(W2 / sigmad);
  const double exp1 = std::exp(L1 / sigmad);
  const double exp2 = std::exp(L2 / sigmad);

  N0 = A1 + A2;
  N1 = exp2 * (B2 * sin2 - (A2 + 2 * A1) * cos2);
  N1 += exp1 * (B1 * sin1 - (A1 + 2 * A2) * cos1);
  N2 = (A1 + A2) * cos2 * cos1;
  N2 -= B1 * cos2 * sin1 + B2 * cos1 * sin2;
  N2 *= 2 * exp1 * exp2;
  N2 += A2 * exp1 * exp1 + A1 * exp2 * exp2;
  N3 = exp2 * exp1 * exp1 * (B2 * sin2 - A2 * cos2);
  N3 += exp1 * exp2 * exp2 * (B1 * sin1 - A1 * cos1);

  SN = N0 + N1 + N2 + N3;
  DN = N1 + 2 * N2 + 3 * N3;
  EN = N1 + 4 * N2 + 9 * N3;
}

// Port of RecursiveGaussianImageFilter::ComputeDCoefficients (writes d1..d4 into c).
inline void ComputeDCoefficients(double sigmad, double W1, double L1, double W2, double L2, RecursiveGaussianCoefficients& c, double& SD, double& DD, double& ED)
{
  const double cos1 = std::cos(W1 / sigmad);
  const double cos2 = std::cos(W2 / sigmad);
  const double exp1 = std::exp(L1 / sigmad);
  const double exp2 = std::exp(L2 / sigmad);

  c.d4 = exp1 * exp1 * exp2 * exp2;
  c.d3 = -2 * cos1 * exp1 * exp2 * exp2;
  c.d3 += -2 * cos2 * exp2 * exp1 * exp1;
  c.d2 = 4 * cos2 * cos1 * exp1 * exp2;
  c.d2 += exp1 * exp1 + exp2 * exp2;
  c.d1 = -2 * (exp2 * cos2 + exp1 * cos1);

  SD = 1.0 + c.d1 + c.d2 + c.d3 + c.d4;
  DD = c.d1 + 2 * c.d2 + 3 * c.d3 + 4 * c.d4;
  ED = c.d1 + 4 * c.d2 + 9 * c.d3 + 16 * c.d4;
}

// Port of RecursiveGaussianImageFilter::ComputeRemainingCoefficients (m* + boundary bn*/bm*).
inline void ComputeRemainingCoefficients(bool symmetric, RecursiveGaussianCoefficients& c)
{
  if(symmetric)
  {
    c.m1 = c.n1 - c.d1 * c.n0;
    c.m2 = c.n2 - c.d2 * c.n0;
    c.m3 = c.n3 - c.d3 * c.n0;
    c.m4 = -c.d4 * c.n0;
  }
  else
  {
    c.m1 = -(c.n1 - c.d1 * c.n0);
    c.m2 = -(c.n2 - c.d2 * c.n0);
    c.m3 = -(c.n3 - c.d3 * c.n0);
    c.m4 = c.d4 * c.n0;
  }

  const double sn = c.n0 + c.n1 + c.n2 + c.n3;
  const double sm = c.m1 + c.m2 + c.m3 + c.m4;
  const double sd = 1.0 + c.d1 + c.d2 + c.d3 + c.d4;

  c.bn1 = c.d1 * sn / sd;
  c.bn2 = c.d2 * sn / sd;
  c.bn3 = c.d3 * sn / sd;
  c.bn4 = c.d4 * sn / sd;

  c.bm1 = c.d1 * sm / sd;
  c.bm2 = c.d2 * sm / sd;
  c.bm3 = c.d3 * sm / sd;
  c.bm4 = c.d4 * sm / sd;
}

// Port of RecursiveGaussianImageFilter::SetUp. sigma and spacing are physical; order in {0,1,2}.
inline RecursiveGaussianCoefficients ComputeRecursiveGaussianCoefficients(double sigma, double spacing, int order, bool normalizeAcrossScale)
{
  RecursiveGaussianCoefficients c;

  double direction = 1.0;
  if(spacing < 0.0)
  {
    direction = -1.0;
    spacing = -spacing;
  }

  const double sigmad = sigma / spacing;
  double acrossScaleNormalization = 1.0;

  double a1[3];
  double b1[3];
  double a2[3];
  double b2[3];
  const double w1 = 0.6681;
  const double l1 = -1.3932;
  const double w2 = 2.0787;
  const double l2 = -1.3732;
  a1[0] = 1.3530;
  b1[0] = 1.8151;
  a2[0] = -0.3531;
  b2[0] = 0.0902;
  a1[1] = -0.6724;
  b1[1] = -3.4327;
  a2[1] = 0.6724;
  b2[1] = 0.6100;
  a1[2] = -1.3563;
  b1[2] = 5.2318;
  a2[2] = 0.3446;
  b2[2] = -2.2355;

  double sd = 0.0;
  double dd = 0.0;
  double ed = 0.0;
  ComputeDCoefficients(sigmad, w1, l1, w2, l2, c, sd, dd, ed);
  double sn = 0.0;
  double dn = 0.0;
  double en = 0.0;

  if(order == 0)
  {
    ComputeNCoefficients(sigmad, a1[0], b1[0], w1, l1, a2[0], b2[0], w2, l2, c.n0, c.n1, c.n2, c.n3, sn, dn, en);
    const double alpha0 = 2 * sn / sd - c.n0;
    c.n0 *= acrossScaleNormalization / alpha0;
    c.n1 *= acrossScaleNormalization / alpha0;
    c.n2 *= acrossScaleNormalization / alpha0;
    c.n3 *= acrossScaleNormalization / alpha0;
    ComputeRemainingCoefficients(true, c);
  }
  else if(order == 1)
  {
    if(normalizeAcrossScale)
    {
      acrossScaleNormalization = sigma;
    }
    ComputeNCoefficients(sigmad, a1[1], b1[1], w1, l1, a2[1], b2[1], w2, l2, c.n0, c.n1, c.n2, c.n3, sn, dn, en);
    double alpha1 = 2 * (sn * dd - dn * sd) / (sd * sd);
    alpha1 *= direction;
    c.n0 *= acrossScaleNormalization / alpha1;
    c.n1 *= acrossScaleNormalization / alpha1;
    c.n2 *= acrossScaleNormalization / alpha1;
    c.n3 *= acrossScaleNormalization / alpha1;
    ComputeRemainingCoefficients(false, c);
  }
  else // order == 2
  {
    if(normalizeAcrossScale)
    {
      acrossScaleNormalization = sigma * sigma;
    }
    double n00 = 0.0;
    double n10 = 0.0;
    double n20 = 0.0;
    double n30 = 0.0;
    double n02 = 0.0;
    double n12 = 0.0;
    double n22 = 0.0;
    double n32 = 0.0;
    double sn0 = 0.0;
    double dn0 = 0.0;
    double en0 = 0.0;
    double sn2 = 0.0;
    double dn2 = 0.0;
    double en2 = 0.0;
    ComputeNCoefficients(sigmad, a1[0], b1[0], w1, l1, a2[0], b2[0], w2, l2, n00, n10, n20, n30, sn0, dn0, en0);
    ComputeNCoefficients(sigmad, a1[2], b1[2], w1, l1, a2[2], b2[2], w2, l2, n02, n12, n22, n32, sn2, dn2, en2);

    const double beta = -(2 * sn2 - sd * n02) / (2 * sn0 - sd * n00);
    c.n0 = n02 + beta * n00;
    c.n1 = n12 + beta * n10;
    c.n2 = n22 + beta * n20;
    c.n3 = n32 + beta * n30;
    sn = sn2 + beta * sn0;
    dn = dn2 + beta * dn0;
    en = en2 + beta * en0;

    double alpha2 = en * sd * sd - ed * sn * sd - 2 * dn * dd * sd + 2 * dd * dd * sn;
    alpha2 /= sd * sd * sd;
    c.n0 *= acrossScaleNormalization / alpha2;
    c.n1 *= acrossScaleNormalization / alpha2;
    c.n2 *= acrossScaleNormalization / alpha2;
    c.n3 *= acrossScaleNormalization / alpha2;
    ComputeRemainingCoefficients(true, c);
  }

  return c;
}

// Port of RecursiveSeparableImageFilter::FilterDataArray. `data` and `outs` are length-`ln` double buffers
// (ln >= 4). `outs` holds the causal result, then the anti-causal recurrence is accumulated directly using a
// four-value rolling window. ITK materializes that second response in another full line buffer; the rolling form
// preserves the recurrence and arithmetic order while removing that allocation and the final summation pass.
inline void FilterDataArray(double* outs, const double* data, usize ln, const RecursiveGaussianCoefficients& c)
{
  double* scratch1Ptr = outs;

  // ---- Causal (forward) pass ----
  const double outV1 = data[0];
  scratch1Ptr[0] = outV1 * c.n0 + outV1 * c.n1 + outV1 * c.n2 + outV1 * c.n3;
  scratch1Ptr[1] = data[1] * c.n0 + outV1 * c.n1 + outV1 * c.n2 + outV1 * c.n3;
  scratch1Ptr[2] = data[2] * c.n0 + data[1] * c.n1 + outV1 * c.n2 + outV1 * c.n3;
  scratch1Ptr[3] = data[3] * c.n0 + data[2] * c.n1 + data[1] * c.n2 + outV1 * c.n3;

  scratch1Ptr[0] -= outV1 * c.bn1 + outV1 * c.bn2 + outV1 * c.bn3 + outV1 * c.bn4;
  scratch1Ptr[1] -= scratch1Ptr[0] * c.d1 + outV1 * c.bn2 + outV1 * c.bn3 + outV1 * c.bn4;
  scratch1Ptr[2] -= scratch1Ptr[1] * c.d1 + scratch1Ptr[0] * c.d2 + outV1 * c.bn3 + outV1 * c.bn4;
  scratch1Ptr[3] -= scratch1Ptr[2] * c.d1 + scratch1Ptr[1] * c.d2 + scratch1Ptr[0] * c.d3 + outV1 * c.bn4;

  for(usize i = 4; i < ln; ++i)
  {
    scratch1Ptr[i] = data[i] * c.n0 + data[i - 1] * c.n1 + data[i - 2] * c.n2 + data[i - 3] * c.n3;
    scratch1Ptr[i] -= scratch1Ptr[i - 1] * c.d1 + scratch1Ptr[i - 2] * c.d2 + scratch1Ptr[i - 3] * c.d3 + scratch1Ptr[i - 4] * c.d4;
  }

  // ---- Anti-causal (backward) pass ----
  const double outV2 = data[ln - 1];
  double next4 = outV2 * c.m1 + outV2 * c.m2 + outV2 * c.m3 + outV2 * c.m4;
  double next3 = data[ln - 1] * c.m1 + outV2 * c.m2 + outV2 * c.m3 + outV2 * c.m4;
  double next2 = data[ln - 2] * c.m1 + data[ln - 1] * c.m2 + outV2 * c.m3 + outV2 * c.m4;
  double next1 = data[ln - 3] * c.m1 + data[ln - 2] * c.m2 + data[ln - 1] * c.m3 + outV2 * c.m4;

  next4 -= outV2 * c.bm1 + outV2 * c.bm2 + outV2 * c.bm3 + outV2 * c.bm4;
  next3 -= next4 * c.d1 + outV2 * c.bm2 + outV2 * c.bm3 + outV2 * c.bm4;
  next2 -= next3 * c.d1 + next4 * c.d2 + outV2 * c.bm3 + outV2 * c.bm4;
  next1 -= next2 * c.d1 + next3 * c.d2 + next4 * c.d3 + outV2 * c.bm4;

  outs[ln - 1] += next4;
  outs[ln - 2] += next3;
  outs[ln - 3] += next2;
  outs[ln - 4] += next1;

  for(usize i = ln - 4; i > 0; --i)
  {
    double current = data[i] * c.m1 + data[i + 1] * c.m2 + data[i + 2] * c.m3 + data[i + 3] * c.m4;
    current -= next1 * c.d1 + next2 * c.d2 + next3 * c.d3 + next4 * c.d4;
    outs[i - 1] += current;
    next4 = next3;
    next3 = next2;
    next2 = next1;
    next1 = current;
  }
}

// Four independent lines in longitudinal-major layout: data[i * 4 + lane]. Keeping the lane loop innermost
// exposes the recurrence's line-level parallelism to the compiler while preserving each lane's scalar operation
// order exactly. Callers use the scalar routine for a final partial group.
inline void FilterFourDataArrays(double* outs, const double* data, usize ln, const RecursiveGaussianCoefficients& c)
{
  for(usize lane = 0; lane < 4; ++lane)
  {
    const double outV1 = data[lane];
    outs[lane] = outV1 * c.n0 + outV1 * c.n1 + outV1 * c.n2 + outV1 * c.n3;
    outs[4 + lane] = data[4 + lane] * c.n0 + outV1 * c.n1 + outV1 * c.n2 + outV1 * c.n3;
    outs[8 + lane] = data[8 + lane] * c.n0 + data[4 + lane] * c.n1 + outV1 * c.n2 + outV1 * c.n3;
    outs[12 + lane] = data[12 + lane] * c.n0 + data[8 + lane] * c.n1 + data[4 + lane] * c.n2 + outV1 * c.n3;

    outs[lane] -= outV1 * c.bn1 + outV1 * c.bn2 + outV1 * c.bn3 + outV1 * c.bn4;
    outs[4 + lane] -= outs[lane] * c.d1 + outV1 * c.bn2 + outV1 * c.bn3 + outV1 * c.bn4;
    outs[8 + lane] -= outs[4 + lane] * c.d1 + outs[lane] * c.d2 + outV1 * c.bn3 + outV1 * c.bn4;
    outs[12 + lane] -= outs[8 + lane] * c.d1 + outs[4 + lane] * c.d2 + outs[lane] * c.d3 + outV1 * c.bn4;
  }

  for(usize i = 4; i < ln; ++i)
  {
    const usize current = i * 4;
    for(usize lane = 0; lane < 4; ++lane)
    {
      outs[current + lane] = data[current + lane] * c.n0 + data[current - 4 + lane] * c.n1 + data[current - 8 + lane] * c.n2 + data[current - 12 + lane] * c.n3;
      outs[current + lane] -= outs[current - 4 + lane] * c.d1 + outs[current - 8 + lane] * c.d2 + outs[current - 12 + lane] * c.d3 + outs[current - 16 + lane] * c.d4;
    }
  }

  std::array<double, 4> next1{};
  std::array<double, 4> next2{};
  std::array<double, 4> next3{};
  std::array<double, 4> next4{};
  const usize last = (ln - 1) * 4;
  for(usize lane = 0; lane < 4; ++lane)
  {
    const double outV2 = data[last + lane];
    next4[lane] = outV2 * c.m1 + outV2 * c.m2 + outV2 * c.m3 + outV2 * c.m4;
    next3[lane] = data[last + lane] * c.m1 + outV2 * c.m2 + outV2 * c.m3 + outV2 * c.m4;
    next2[lane] = data[last - 4 + lane] * c.m1 + data[last + lane] * c.m2 + outV2 * c.m3 + outV2 * c.m4;
    next1[lane] = data[last - 8 + lane] * c.m1 + data[last - 4 + lane] * c.m2 + data[last + lane] * c.m3 + outV2 * c.m4;

    next4[lane] -= outV2 * c.bm1 + outV2 * c.bm2 + outV2 * c.bm3 + outV2 * c.bm4;
    next3[lane] -= next4[lane] * c.d1 + outV2 * c.bm2 + outV2 * c.bm3 + outV2 * c.bm4;
    next2[lane] -= next3[lane] * c.d1 + next4[lane] * c.d2 + outV2 * c.bm3 + outV2 * c.bm4;
    next1[lane] -= next2[lane] * c.d1 + next3[lane] * c.d2 + next4[lane] * c.d3 + outV2 * c.bm4;

    outs[last + lane] += next4[lane];
    outs[last - 4 + lane] += next3[lane];
    outs[last - 8 + lane] += next2[lane];
    outs[last - 12 + lane] += next1[lane];
  }

  for(usize i = ln - 4; i > 0; --i)
  {
    const usize input = i * 4;
    const usize output = (i - 1) * 4;
    for(usize lane = 0; lane < 4; ++lane)
    {
      double current = data[input + lane] * c.m1 + data[input + 4 + lane] * c.m2 + data[input + 8 + lane] * c.m3 + data[input + 12 + lane] * c.m4;
      current -= next1[lane] * c.d1 + next2[lane] * c.d2 + next3[lane] * c.d3 + next4[lane] * c.d4;
      outs[output + lane] += current;
      next4[lane] = next3[lane];
      next3[lane] = next2[lane];
      next2[lane] = next1[lane];
      next1[lane] = current;
    }
  }
}

inline bool RecursiveGaussianCheckedMultiply(usize left, usize right, usize& product) noexcept
{
  if(left != 0 && right > std::numeric_limits<usize>::max() / left)
  {
    return false;
  }
  product = left * right;
  return true;
}

inline bool RecursiveGaussianCheckedAdd(usize left, usize right, usize& sum) noexcept
{
  if(right > std::numeric_limits<usize>::max() - left)
  {
    return false;
  }
  sum = left + right;
  return true;
}

struct LaplacianRecursiveGaussianResidentMemoryAllocation
{
  CacheMemoryBudgetManager::WorkingMemoryReservation reservation;
  usize required_bytes = 0;

  [[nodiscard]] bool holdsCompleteState() const noexcept
  {
    return required_bytes > 0 && reservation.sizeBytes() == required_bytes;
  }
};

inline bool ShouldUseLaplacianRecursiveGaussianResidentState(const SizeVec3Type& dims)
{
  return dims[2] > 1;
}

template <class T>
Result<usize> CalculateLaplacianRecursiveGaussianResidentWorkingMemoryBytes(const SizeVec3Type& dims)
{
  if(dims[0] == 0 || dims[1] == 0 || dims[2] == 0)
  {
    return {usize{0}};
  }

  usize sliceValues = 0;
  usize volumeValues = 0;
  usize bytesPerValue = 0;
  usize requiredBytes = 0;
  if(!RecursiveGaussianCheckedMultiply(dims[0], dims[1], sliceValues) || !RecursiveGaussianCheckedMultiply(sliceValues, dims[2], volumeValues) ||
     !RecursiveGaussianCheckedAdd(sizeof(T), 2 * sizeof(float32), bytesPerValue) || !RecursiveGaussianCheckedMultiply(volumeValues, bytesPerValue, requiredBytes))
  {
    return MakeErrorResult<usize>(-8768, fmt::format("Laplacian recursive Gaussian dimensions ({}) and {}-byte input values overflow while sizing the resident input, accumulator, and work images.",
                                                     string_utilities::FormatDimensions3D(dims), sizeof(T)));
  }
  return {requiredBytes};
}

template <class T>
Result<LaplacianRecursiveGaussianResidentMemoryAllocation> ReserveLaplacianRecursiveGaussianResidentWorkingMemory(const SizeVec3Type& dims)
{
  auto requiredResult = CalculateLaplacianRecursiveGaussianResidentWorkingMemoryBytes<T>(dims);
  if(requiredResult.invalid())
  {
    return ConvertInvalidResult<LaplacianRecursiveGaussianResidentMemoryAllocation>(std::move(requiredResult));
  }
  auto reservation = ReserveWorkingMemory(requiredResult.value(), requiredResult.value());
  return {LaplacianRecursiveGaussianResidentMemoryAllocation{std::move(reservation), requiredResult.value()}};
}

inline RecursiveGaussian2DBufferPlan BuildRecursiveGaussian2DBufferPlan(usize dimX, usize dimY, usize residentLimit, usize blockBytesPerValue = 32)
{
  constexpr usize k_FixedBytes = 4096;
  constexpr usize k_StateBytesPerColumn = sizeof(RecursiveGaussian2DCheckpoint) + 4 * sizeof(double);
  constexpr usize k_BackwardHaloRows = 4;
  RecursiveGaussian2DBufferPlan plan;
  if(dimX == 0 || dimY < 4 || residentLimit <= k_FixedBytes || blockBytesPerValue == 0)
  {
    return plan;
  }
  const usize minimumRows = std::min<usize>(dimY, 8);
  usize stateBytes = 0;
  usize rowValues = 0;
  usize minimumBlockBytes = 0;
  usize fullWidthBytes = 0;
  usize workerScratchValues = 0;
  usize workerScratchBytes = 0;
  usize minimumRowsWithHalo = 0;
  const usize workerCount = std::max<usize>(1, std::thread::hardware_concurrency());
  if(!RecursiveGaussianCheckedAdd(minimumRows, k_BackwardHaloRows, minimumRowsWithHalo) || !RecursiveGaussianCheckedMultiply(dimX, k_StateBytesPerColumn, stateBytes) ||
     !RecursiveGaussianCheckedMultiply(dimX, minimumRowsWithHalo, rowValues) || !RecursiveGaussianCheckedMultiply(rowValues, blockBytesPerValue, minimumBlockBytes) ||
     !RecursiveGaussianCheckedMultiply(dimX, 10 * workerCount, workerScratchValues) || !RecursiveGaussianCheckedMultiply(workerScratchValues, sizeof(double), workerScratchBytes) ||
     !RecursiveGaussianCheckedAdd(k_FixedBytes, stateBytes, fullWidthBytes) || !RecursiveGaussianCheckedAdd(fullWidthBytes, workerScratchBytes, fullWidthBytes) ||
     !RecursiveGaussianCheckedAdd(fullWidthBytes, minimumBlockBytes, fullWidthBytes))
  {
    plan.overflow = true;
    return plan;
  }

  if(fullWidthBytes <= residentLimit)
  {
    usize bytesPerRow = 0;
    usize fixedAndState = 0;
    usize haloValues = 0;
    usize haloBytes = 0;
    if(!RecursiveGaussianCheckedMultiply(dimX, blockBytesPerValue, bytesPerRow) || !RecursiveGaussianCheckedMultiply(dimX, k_BackwardHaloRows, haloValues) ||
       !RecursiveGaussianCheckedMultiply(haloValues, blockBytesPerValue, haloBytes) || !RecursiveGaussianCheckedAdd(k_FixedBytes, stateBytes, fixedAndState) ||
       !RecursiveGaussianCheckedAdd(fixedAndState, workerScratchBytes, fixedAndState) || !RecursiveGaussianCheckedAdd(fixedAndState, haloBytes, fixedAndState))
    {
      plan.overflow = true;
      return plan;
    }
    plan.block_rows = std::min(dimY, (residentLimit - fixedAndState) / bytesPerRow);
    if(plan.block_rows < minimumRows)
    {
      return {};
    }
    plan.core_cols = dimX;
  }
  else
  {
    usize blockBytesPerColumn = 0;
    usize bytesPerColumn = 0;
    if(!RecursiveGaussianCheckedMultiply(minimumRowsWithHalo, blockBytesPerValue, blockBytesPerColumn) || !RecursiveGaussianCheckedAdd(k_StateBytesPerColumn, blockBytesPerColumn, bytesPerColumn))
    {
      plan.overflow = true;
      return plan;
    }
    plan.block_rows = minimumRows;
    plan.core_cols = std::min(dimX, (residentLimit - k_FixedBytes) / bytesPerColumn);
    if(plan.core_cols == 0)
    {
      return {};
    }
  }

  while(plan.block_rows > 4)
  {
    const usize remainder = dimY % plan.block_rows;
    if(remainder == 0 || remainder >= 4)
    {
      break;
    }
    --plan.block_rows;
  }
  plan.block_count = 1 + (dimY - 1) / plan.block_rows;
  if(dimY - (plan.block_count - 1) * plan.block_rows < 4)
  {
    return {};
  }
  usize residentColumnsBytes = 0;
  usize residentBlockValues = 0;
  usize residentBlockBytes = 0;
  usize residentRowsWithHalo = 0;
  if(!RecursiveGaussianCheckedAdd(plan.block_rows, k_BackwardHaloRows, residentRowsWithHalo) || !RecursiveGaussianCheckedMultiply(plan.core_cols, k_StateBytesPerColumn, residentColumnsBytes) ||
     !RecursiveGaussianCheckedMultiply(plan.core_cols, residentRowsWithHalo, residentBlockValues) || !RecursiveGaussianCheckedMultiply(residentBlockValues, blockBytesPerValue, residentBlockBytes) ||
     !RecursiveGaussianCheckedAdd(k_FixedBytes, residentColumnsBytes, plan.resident_bytes) ||
     (plan.core_cols == dimX && !RecursiveGaussianCheckedAdd(plan.resident_bytes, workerScratchBytes, plan.resident_bytes)) ||
     !RecursiveGaussianCheckedAdd(plan.resident_bytes, residentBlockBytes, plan.resident_bytes))
  {
    plan = {};
    plan.overflow = true;
    return plan;
  }
  plan.valid = plan.resident_bytes <= residentLimit;
  return plan;
}

inline RecursiveGaussian2DBufferPlan AlignRecursiveGaussian2DBufferPlanToChunks(RecursiveGaussian2DBufferPlan plan, usize dimX, usize dimY, const std::optional<ShapeType>& chunkShape)
{
  if(!plan.valid || plan.core_cols != dimX || !chunkShape.has_value() || chunkShape->size() < 3 || (*chunkShape)[0] != 1 || (*chunkShape)[1] == 0 || (*chunkShape)[1] > plan.block_rows ||
     (*chunkShape)[2] != dimX)
  {
    return plan;
  }
  const usize chunkRows = (*chunkShape)[1];
  usize alignedRows = (plan.block_rows / chunkRows) * chunkRows;
  while(alignedRows >= chunkRows && alignedRows >= 4)
  {
    const usize remainder = dimY % alignedRows;
    if(remainder == 0 || remainder >= 4)
    {
      plan.block_rows = alignedRows;
      plan.block_count = 1 + (dimY - 1) / plan.block_rows;
      return plan;
    }
    alignedRows -= chunkRows;
  }
  return plan;
}

inline usize RecursiveGaussian2DBlockBegin(usize blockIndex, const RecursiveGaussian2DBufferPlan& plan)
{
  return blockIndex * plan.block_rows;
}

inline usize RecursiveGaussian2DBlockRows(usize blockIndex, const RecursiveGaussian2DBufferPlan& plan, usize dimY)
{
  return std::min(plan.block_rows, dimY - RecursiveGaussian2DBlockBegin(blockIndex, plan));
}

inline usize RecursiveGaussian2DXBlockValues(usize dimX, usize coreCols)
{
  usize blockValues = std::min(dimX, std::max<usize>(4, coreCols));
  while(blockValues > 4)
  {
    const usize remainder = dimX % blockValues;
    if(remainder == 0 || remainder >= 4)
    {
      break;
    }
    --blockValues;
  }
  return blockValues;
}

inline usize RecursiveGaussian2DXBlockCount(usize dimX, usize coreCols)
{
  const usize blockValues = RecursiveGaussian2DXBlockValues(dimX, coreCols);
  return 1 + (dimX - 1) / blockValues;
}

template <class T, class StoreT>
Result<> ReadRecursiveGaussian2DBlock(const StoreT& store, usize dimX, usize yBegin, usize rowCount, usize xBegin, usize columnCount, nonstd::span<T> values,
                                      const std::atomic_bool& shouldCancel = false)
{
  Result<> accumulated;
  if(shouldCancel)
  {
    return accumulated;
  }
  if(columnCount == dimX)
  {
    return store.copyIntoBuffer(yBegin * dimX, values.subspan(0, rowCount * columnCount));
  }
  for(usize row = 0; row < rowCount; ++row)
  {
    AccumulateTransferResult(accumulated, store.copyIntoBuffer(((yBegin + row) * dimX) + xBegin, values.subspan(row * columnCount, columnCount)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
  }
  return accumulated;
}

template <class SrcT>
void ComputeRecursiveGaussianCausalBlock(nonstd::span<const SrcT> source, usize rowCount, usize columnCount, usize column, bool firstBlock, const RecursiveGaussianCoefficients& coefficients,
                                         RecursiveGaussian2DCheckpoint& state, nonstd::span<double> causal)
{
  usize row = 0;
  if(firstBlock)
  {
    const double input0 = static_cast<double>(source[column]);
    const double input1 = static_cast<double>(source[columnCount + column]);
    const double input2 = static_cast<double>(source[2 * columnCount + column]);
    const double input3 = static_cast<double>(source[3 * columnCount + column]);
    causal[column] = input0 * coefficients.n0 + input0 * coefficients.n1 + input0 * coefficients.n2 + input0 * coefficients.n3;
    causal[columnCount + column] = input1 * coefficients.n0 + input0 * coefficients.n1 + input0 * coefficients.n2 + input0 * coefficients.n3;
    causal[2 * columnCount + column] = input2 * coefficients.n0 + input1 * coefficients.n1 + input0 * coefficients.n2 + input0 * coefficients.n3;
    causal[3 * columnCount + column] = input3 * coefficients.n0 + input2 * coefficients.n1 + input1 * coefficients.n2 + input0 * coefficients.n3;

    causal[column] -= input0 * coefficients.bn1 + input0 * coefficients.bn2 + input0 * coefficients.bn3 + input0 * coefficients.bn4;
    causal[columnCount + column] -= causal[column] * coefficients.d1 + input0 * coefficients.bn2 + input0 * coefficients.bn3 + input0 * coefficients.bn4;
    causal[2 * columnCount + column] -= causal[columnCount + column] * coefficients.d1 + causal[column] * coefficients.d2 + input0 * coefficients.bn3 + input0 * coefficients.bn4;
    causal[3 * columnCount + column] -=
        causal[2 * columnCount + column] * coefficients.d1 + causal[columnCount + column] * coefficients.d2 + causal[column] * coefficients.d3 + input0 * coefficients.bn4;
    state.input1 = input3;
    state.input2 = input2;
    state.input3 = input1;
    state.output1 = causal[3 * columnCount + column];
    state.output2 = causal[2 * columnCount + column];
    state.output3 = causal[columnCount + column];
    state.output4 = causal[column];
    row = 4;
  }

  for(; row < rowCount; ++row)
  {
    const double input = static_cast<double>(source[row * columnCount + column]);
    double output = input * coefficients.n0 + state.input1 * coefficients.n1 + state.input2 * coefficients.n2 + state.input3 * coefficients.n3;
    output -= state.output1 * coefficients.d1 + state.output2 * coefficients.d2 + state.output3 * coefficients.d3 + state.output4 * coefficients.d4;
    causal[row * columnCount + column] = output;
    state.input3 = state.input2;
    state.input2 = state.input1;
    state.input1 = input;
    state.output4 = state.output3;
    state.output3 = state.output2;
    state.output2 = state.output1;
    state.output1 = output;
  }
}

template <class SrcT>
void ComputeFourRecursiveGaussianCausalBlocks(nonstd::span<const SrcT> source, usize rowCount, usize columnCount, usize firstColumn, bool firstBlock, const RecursiveGaussianCoefficients& coefficients,
                                              nonstd::span<RecursiveGaussian2DCheckpoint> states, nonstd::span<double> causal)
{
  usize row = 0;
  if(firstBlock)
  {
    for(usize lane = 0; lane < 4; ++lane)
    {
      const usize column = firstColumn + lane;
      const double input0 = static_cast<double>(source[column]);
      const double input1 = static_cast<double>(source[columnCount + column]);
      const double input2 = static_cast<double>(source[2 * columnCount + column]);
      const double input3 = static_cast<double>(source[3 * columnCount + column]);
      causal[column] = input0 * coefficients.n0 + input0 * coefficients.n1 + input0 * coefficients.n2 + input0 * coefficients.n3;
      causal[columnCount + column] = input1 * coefficients.n0 + input0 * coefficients.n1 + input0 * coefficients.n2 + input0 * coefficients.n3;
      causal[2 * columnCount + column] = input2 * coefficients.n0 + input1 * coefficients.n1 + input0 * coefficients.n2 + input0 * coefficients.n3;
      causal[3 * columnCount + column] = input3 * coefficients.n0 + input2 * coefficients.n1 + input1 * coefficients.n2 + input0 * coefficients.n3;

      causal[column] -= input0 * coefficients.bn1 + input0 * coefficients.bn2 + input0 * coefficients.bn3 + input0 * coefficients.bn4;
      causal[columnCount + column] -= causal[column] * coefficients.d1 + input0 * coefficients.bn2 + input0 * coefficients.bn3 + input0 * coefficients.bn4;
      causal[2 * columnCount + column] -= causal[columnCount + column] * coefficients.d1 + causal[column] * coefficients.d2 + input0 * coefficients.bn3 + input0 * coefficients.bn4;
      causal[3 * columnCount + column] -=
          causal[2 * columnCount + column] * coefficients.d1 + causal[columnCount + column] * coefficients.d2 + causal[column] * coefficients.d3 + input0 * coefficients.bn4;
      auto& state = states[column];
      state.input1 = input3;
      state.input2 = input2;
      state.input3 = input1;
      state.output1 = causal[3 * columnCount + column];
      state.output2 = causal[2 * columnCount + column];
      state.output3 = causal[columnCount + column];
      state.output4 = causal[column];
    }
    row = 4;
  }

  for(; row < rowCount; ++row)
  {
    for(usize lane = 0; lane < 4; ++lane)
    {
      const usize column = firstColumn + lane;
      auto& state = states[column];
      const double input = static_cast<double>(source[row * columnCount + column]);
      double output = input * coefficients.n0 + state.input1 * coefficients.n1 + state.input2 * coefficients.n2 + state.input3 * coefficients.n3;
      output -= state.output1 * coefficients.d1 + state.output2 * coefficients.d2 + state.output3 * coefficients.d3 + state.output4 * coefficients.d4;
      causal[row * columnCount + column] = output;
      state.input3 = state.input2;
      state.input2 = state.input1;
      state.input1 = input;
      state.output4 = state.output3;
      state.output3 = state.output2;
      state.output2 = state.output1;
      state.output1 = output;
    }
  }
}

template <class SrcT>
void ComputeRecursiveGaussianAntiCausalBlock(nonstd::span<const SrcT> source, nonstd::span<const double> causal, usize rowCount, usize columnCount, usize column, bool lastBlock,
                                             const RecursiveGaussianCoefficients& coefficients, std::array<double, 4>& antiState, nonstd::span<float32> filtered, bool checkedSmoothing = false)
{
  if(lastBlock)
  {
    const double outputValue = static_cast<double>(source[(rowCount - 1) * columnCount + column]);
    double next4 = outputValue * coefficients.m1 + outputValue * coefficients.m2 + outputValue * coefficients.m3 + outputValue * coefficients.m4;
    double next3 = static_cast<double>(source[(rowCount - 1) * columnCount + column]) * coefficients.m1 + outputValue * coefficients.m2 + outputValue * coefficients.m3 + outputValue * coefficients.m4;
    double next2 = static_cast<double>(source[(rowCount - 2) * columnCount + column]) * coefficients.m1 + static_cast<double>(source[(rowCount - 1) * columnCount + column]) * coefficients.m2 +
                   outputValue * coefficients.m3 + outputValue * coefficients.m4;
    double next1 = static_cast<double>(source[(rowCount - 3) * columnCount + column]) * coefficients.m1 + static_cast<double>(source[(rowCount - 2) * columnCount + column]) * coefficients.m2 +
                   static_cast<double>(source[(rowCount - 1) * columnCount + column]) * coefficients.m3 + outputValue * coefficients.m4;
    next4 -= outputValue * coefficients.bm1 + outputValue * coefficients.bm2 + outputValue * coefficients.bm3 + outputValue * coefficients.bm4;
    next3 -= next4 * coefficients.d1 + outputValue * coefficients.bm2 + outputValue * coefficients.bm3 + outputValue * coefficients.bm4;
    next2 -= next3 * coefficients.d1 + next4 * coefficients.d2 + outputValue * coefficients.bm3 + outputValue * coefficients.bm4;
    next1 -= next2 * coefficients.d1 + next3 * coefficients.d2 + next4 * coefficients.d3 + outputValue * coefficients.bm4;
    filtered[((rowCount - 1) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((rowCount - 1) * columnCount) + column] + next4, checkedSmoothing);
    filtered[((rowCount - 2) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((rowCount - 2) * columnCount) + column] + next3, checkedSmoothing);
    filtered[((rowCount - 3) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((rowCount - 3) * columnCount) + column] + next2, checkedSmoothing);
    filtered[((rowCount - 4) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((rowCount - 4) * columnCount) + column] + next1, checkedSmoothing);
    antiState = {next1, next2, next3, next4};
    for(usize inputRow = rowCount - 4; inputRow > 0; --inputRow)
    {
      double current = static_cast<double>(source[inputRow * columnCount + column]) * coefficients.m1 + static_cast<double>(source[(inputRow + 1) * columnCount + column]) * coefficients.m2 +
                       static_cast<double>(source[(inputRow + 2) * columnCount + column]) * coefficients.m3 + static_cast<double>(source[(inputRow + 3) * columnCount + column]) * coefficients.m4;
      current -= antiState[0] * coefficients.d1 + antiState[1] * coefficients.d2 + antiState[2] * coefficients.d3 + antiState[3] * coefficients.d4;
      filtered[((inputRow - 1) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((inputRow - 1) * columnCount) + column] + current, checkedSmoothing);
      antiState = {current, antiState[0], antiState[1], antiState[2]};
    }
    return;
  }

  for(usize outputReverse = rowCount; outputReverse > 0; --outputReverse)
  {
    const usize outputRow = outputReverse - 1;
    const usize inputRow = outputRow + 1;
    double current = static_cast<double>(source[inputRow * columnCount + column]) * coefficients.m1 + static_cast<double>(source[(inputRow + 1) * columnCount + column]) * coefficients.m2 +
                     static_cast<double>(source[(inputRow + 2) * columnCount + column]) * coefficients.m3 + static_cast<double>(source[(inputRow + 3) * columnCount + column]) * coefficients.m4;
    current -= antiState[0] * coefficients.d1 + antiState[1] * coefficients.d2 + antiState[2] * coefficients.d3 + antiState[3] * coefficients.d4;
    filtered[(outputRow * columnCount) + column] = NarrowRecursiveGaussianValue(causal[(outputRow * columnCount) + column] + current, checkedSmoothing);
    antiState = {current, antiState[0], antiState[1], antiState[2]};
  }
}

template <class SrcT>
void ComputeFourRecursiveGaussianAntiCausalBlocks(nonstd::span<const SrcT> source, nonstd::span<const double> causal, usize rowCount, usize columnCount, usize firstColumn, bool lastBlock,
                                                  const RecursiveGaussianCoefficients& coefficients, nonstd::span<std::array<double, 4>> antiStates, nonstd::span<float32> filtered,
                                                  bool checkedSmoothing = false)
{
  if(lastBlock)
  {
    for(usize lane = 0; lane < 4; ++lane)
    {
      const usize column = firstColumn + lane;
      const double outputValue = static_cast<double>(source[(rowCount - 1) * columnCount + column]);
      double next4 = outputValue * coefficients.m1 + outputValue * coefficients.m2 + outputValue * coefficients.m3 + outputValue * coefficients.m4;
      double next3 =
          static_cast<double>(source[(rowCount - 1) * columnCount + column]) * coefficients.m1 + outputValue * coefficients.m2 + outputValue * coefficients.m3 + outputValue * coefficients.m4;
      double next2 = static_cast<double>(source[(rowCount - 2) * columnCount + column]) * coefficients.m1 + static_cast<double>(source[(rowCount - 1) * columnCount + column]) * coefficients.m2 +
                     outputValue * coefficients.m3 + outputValue * coefficients.m4;
      double next1 = static_cast<double>(source[(rowCount - 3) * columnCount + column]) * coefficients.m1 + static_cast<double>(source[(rowCount - 2) * columnCount + column]) * coefficients.m2 +
                     static_cast<double>(source[(rowCount - 1) * columnCount + column]) * coefficients.m3 + outputValue * coefficients.m4;
      next4 -= outputValue * coefficients.bm1 + outputValue * coefficients.bm2 + outputValue * coefficients.bm3 + outputValue * coefficients.bm4;
      next3 -= next4 * coefficients.d1 + outputValue * coefficients.bm2 + outputValue * coefficients.bm3 + outputValue * coefficients.bm4;
      next2 -= next3 * coefficients.d1 + next4 * coefficients.d2 + outputValue * coefficients.bm3 + outputValue * coefficients.bm4;
      next1 -= next2 * coefficients.d1 + next3 * coefficients.d2 + next4 * coefficients.d3 + outputValue * coefficients.bm4;
      filtered[((rowCount - 1) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((rowCount - 1) * columnCount) + column] + next4, checkedSmoothing);
      filtered[((rowCount - 2) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((rowCount - 2) * columnCount) + column] + next3, checkedSmoothing);
      filtered[((rowCount - 3) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((rowCount - 3) * columnCount) + column] + next2, checkedSmoothing);
      filtered[((rowCount - 4) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((rowCount - 4) * columnCount) + column] + next1, checkedSmoothing);
      antiStates[column] = {next1, next2, next3, next4};
    }
    for(usize inputRow = rowCount - 4; inputRow > 0; --inputRow)
    {
      for(usize lane = 0; lane < 4; ++lane)
      {
        const usize column = firstColumn + lane;
        auto& antiState = antiStates[column];
        double current = static_cast<double>(source[inputRow * columnCount + column]) * coefficients.m1 + static_cast<double>(source[(inputRow + 1) * columnCount + column]) * coefficients.m2 +
                         static_cast<double>(source[(inputRow + 2) * columnCount + column]) * coefficients.m3 + static_cast<double>(source[(inputRow + 3) * columnCount + column]) * coefficients.m4;
        current -= antiState[0] * coefficients.d1 + antiState[1] * coefficients.d2 + antiState[2] * coefficients.d3 + antiState[3] * coefficients.d4;
        filtered[((inputRow - 1) * columnCount) + column] = NarrowRecursiveGaussianValue(causal[((inputRow - 1) * columnCount) + column] + current, checkedSmoothing);
        antiState = {current, antiState[0], antiState[1], antiState[2]};
      }
    }
    return;
  }
  for(usize outputReverse = rowCount; outputReverse > 0; --outputReverse)
  {
    const usize outputRow = outputReverse - 1;
    const usize inputRow = outputRow + 1;
    for(usize lane = 0; lane < 4; ++lane)
    {
      const usize column = firstColumn + lane;
      auto& antiState = antiStates[column];
      double current = static_cast<double>(source[inputRow * columnCount + column]) * coefficients.m1 + static_cast<double>(source[(inputRow + 1) * columnCount + column]) * coefficients.m2 +
                       static_cast<double>(source[(inputRow + 2) * columnCount + column]) * coefficients.m3 + static_cast<double>(source[(inputRow + 3) * columnCount + column]) * coefficients.m4;
      current -= antiState[0] * coefficients.d1 + antiState[1] * coefficients.d2 + antiState[2] * coefficients.d3 + antiState[3] * coefficients.d4;
      filtered[(outputRow * columnCount) + column] = NarrowRecursiveGaussianValue(causal[(outputRow * columnCount) + column] + current, checkedSmoothing);
      antiState = {current, antiState[0], antiState[1], antiState[2]};
    }
  }
}

template <class SrcT>
void FilterRecursiveGaussianXYPlane(nonstd::span<const SrcT> srcPlane, nonstd::span<float32> dstPlane, const SizeVec3Type& dims, const RecursiveGaussianPlaneAxis& pass,
                                    const RecursiveGaussianCoefficients& coefficients, const std::atomic_bool& shouldCancel)
{
  const usize dimX = dims[0];
  const usize dimY = dims[1];
  const usize lineLength = pass.axis == 0 ? dimX : dimY;
  const usize lineCount = pass.axis == 0 ? dimY : dimX;

  auto filterLines = [&](const Range& lineRange) {
    static thread_local std::vector<double> data;
    static thread_local std::vector<double> outs;
    data.resize(lineLength);
    outs.resize(lineLength);
    for(usize line = lineRange.min(); line < lineRange.max(); ++line)
    {
      if(shouldCancel)
      {
        return;
      }

      if(pass.axis == 0)
      {
        const usize rowOffset = line * dimX;
        for(usize i = 0; i < lineLength; ++i)
        {
          data[i] = static_cast<double>(srcPlane[rowOffset + i]);
        }
        detail::FilterDataArray(outs.data(), data.data(), lineLength, coefficients);
        for(usize i = 0; i < lineLength; ++i)
        {
          dstPlane[rowOffset + i] = NarrowRecursiveGaussianValue(outs[i], pass.checked_smoothing);
        }
      }
      else
      {
        for(usize i = 0; i < lineLength; ++i)
        {
          data[i] = static_cast<double>(srcPlane[i * dimX + line]);
        }
        detail::FilterDataArray(outs.data(), data.data(), lineLength, coefficients);
        for(usize i = 0; i < lineLength; ++i)
        {
          dstPlane[(i * dimX) + line] = NarrowRecursiveGaussianValue(outs[i], pass.checked_smoothing);
        }
      }
    }
  };

  ParallelDataAlgorithm parallelAlgorithm;
  parallelAlgorithm.setRange(0, lineCount);
  parallelAlgorithm.execute(filterLines);
}

template <class SrcT>
void FilterFourRecursiveGaussianXRows(nonstd::span<const SrcT> source, nonstd::span<float32> destination, usize dimX, usize dimY, const RecursiveGaussianCoefficients& coefficients,
                                      const std::atomic_bool& shouldCancel, const std::function<void(usize)>& reportProgress = {}, bool checkedSmoothing = false)
{
  const usize batchCount = (dimY + 3) / 4;
  auto filterBatches = [&](const Range& batchRange) {
    usize pendingBatches = 0;
    static thread_local std::vector<double> batchData;
    static thread_local std::vector<double> batchOutput;
    static thread_local std::vector<double> tailData;
    static thread_local std::vector<double> tailOutput;
    batchData.resize(dimX * 4);
    batchOutput.resize(dimX * 4);
    tailData.resize(dimX);
    tailOutput.resize(dimX);
    for(usize batchIndex = batchRange.min(); batchIndex < batchRange.max(); ++batchIndex)
    {
      if(shouldCancel)
      {
        return;
      }
      const usize firstRow = batchIndex * 4;
      const usize lanes = std::min<usize>(4, dimY - firstRow);
      if(lanes == 4)
      {
        for(usize x = 0; x < dimX; ++x)
        {
          for(usize lane = 0; lane < 4; ++lane)
          {
            batchData[x * 4 + lane] = static_cast<double>(source[(firstRow + lane) * dimX + x]);
          }
        }
        FilterFourDataArrays(batchOutput.data(), batchData.data(), dimX, coefficients);
        for(usize x = 0; x < dimX; ++x)
        {
          for(usize lane = 0; lane < 4; ++lane)
          {
            destination[((firstRow + lane) * dimX) + x] = NarrowRecursiveGaussianValue(batchOutput[(x * 4) + lane], checkedSmoothing);
          }
        }
      }
      else
      {
        for(usize lane = 0; lane < lanes; ++lane)
        {
          const usize rowOffset = (firstRow + lane) * dimX;
          for(usize x = 0; x < dimX; ++x)
          {
            tailData[x] = static_cast<double>(source[rowOffset + x]);
          }
          FilterDataArray(tailOutput.data(), tailData.data(), dimX, coefficients);
          for(usize x = 0; x < dimX; ++x)
          {
            destination[rowOffset + x] = NarrowRecursiveGaussianValue(tailOutput[x], checkedSmoothing);
          }
        }
      }
      pendingBatches++;
      if(reportProgress && pendingBatches >= k_ProgressBatchGroup)
      {
        reportProgress(pendingBatches);
        pendingBatches = 0;
      }
    }
    if(reportProgress && pendingBatches > 0)
    {
      reportProgress(pendingBatches);
    }
  };
  ParallelDataAlgorithm parallelAlgorithm;
  parallelAlgorithm.setRange(0, batchCount);
  parallelAlgorithm.execute(filterBatches);
}
} // namespace detail

/**
 * @brief Runs one recursive-Gaussian Y-axis pass over a true-2-D row-major store using bounded row blocks.
 *
 * Forward recurrence writes only seven-double block-boundary checkpoints. The backward sweep rereads each source block,
 * reconstructs its causal values from the checkpoint, adds the anti-causal recurrence, and emits disjoint row-major
 * blocks to @p sink. Partial-X plans issue one bulk row-segment transfer per row and reuse the same checkpoint range for
 * each column tile.
 * @tparam SrcT Input pixel type.
 * @tparam SrcStoreT Input store with bulk read access.
 * @tparam CheckpointStoreT Store for the block-boundary recurrence state.
 * @tparam SinkT Callable that consumes the completed row or tile.
 * @param sourceStore Source pixels in row-major order.
 * @param dims Image dimensions in X, Y, Z order.
 * @param pass Y-axis recurrence parameters.
 * @param plan Bounds for the row blocks and column tiles.
 * @param checkpointStore Scratch for the forward recurrence.
 * @param shouldCancel Requests termination between transfers or blocks.
 * @param messageHandler Receives progress messages.
 * @param sink Receives the completed values and their row and column offsets.
 * @param sourceName Caller-supplied name of the source in read errors.
 * @return Transfer and sink diagnostics from the inspected blocks.
 */
template <class SrcT, class SrcStoreT, class CheckpointStoreT, class SinkT>
Result<> RecursiveGaussian2DYAxisToSink(const SrcStoreT& sourceStore, const SizeVec3Type& dims, const RecursiveGaussianPlaneAxis& pass, const detail::RecursiveGaussian2DBufferPlan& plan,
                                        CheckpointStoreT& checkpointStore, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, SinkT&& sink,
                                        std::string_view sourceName = "source")
{
  Result<> accumulated;
  if(pass.axis != 1 || dims[2] != 1 || dims[0] == 0 || dims[1] < 4 || !plan.valid || plan.core_cols == 0 || plan.block_rows < 4 || plan.block_count == 0)
  {
    return MakeErrorResult(-23613,
                           fmt::format("Recursive Gaussian bounded 2D Y pass received an invalid axis, dimension, or buffer plan for dimensions ({}).", string_utilities::FormatDimensions3D(dims)));
  }
  usize totalValues = 0;
  usize checkpointValues = 0;
  if(!detail::RecursiveGaussianCheckedMultiply(dims[0], dims[1], totalValues) || !detail::RecursiveGaussianCheckedMultiply(plan.block_count, plan.core_cols, checkpointValues))
  {
    return MakeErrorResult(-23614, fmt::format("Recursive Gaussian bounded 2D Y pass dimensions ({}) overflow addressable storage.", string_utilities::FormatDimensions3D(dims)));
  }
  if(sourceStore.getSize() != totalValues || checkpointStore.getSize() < checkpointValues)
  {
    return MakeErrorResult(-23615, fmt::format("Recursive Gaussian bounded 2D Y pass expected {} source values and at least {} checkpoint records, but received {} and {}.", totalValues,
                                               checkpointValues, sourceStore.getSize(), checkpointStore.getSize()));
  }

  const detail::RecursiveGaussianCoefficients coefficients = detail::ComputeRecursiveGaussianCoefficients(pass.sigma, pass.spacing, pass.order, pass.normalize_across_scale);
  std::vector<SrcT> source;
  std::vector<double> causal;
  std::vector<float32> filtered;
  std::vector<detail::RecursiveGaussian2DCheckpoint> causalStates;
  std::vector<std::array<double, 4>> antiCausalStates;

  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset((plan.block_count * 2) * (1 + (dims[0] - 1) / plan.core_cols), "Recursive Gaussian: bounded 2D Y pass");

  for(usize xBegin = 0; xBegin < dims[0]; xBegin += plan.core_cols)
  {
    const usize columnCount = std::min(plan.core_cols, dims[0] - xBegin);
    causalStates.assign(columnCount, {});

    // Forward recurrence: retain only the state immediately before every non-first block.
    for(usize blockIndex = 0; blockIndex < plan.block_count; ++blockIndex)
    {
      if(shouldCancel)
      {
        return accumulated;
      }
      if(blockIndex > 0)
      {
        AccumulateTransferResult(accumulated,
                                 detail::WithRecursiveGaussianContext(
                                     checkpointStore.copyFromBuffer(blockIndex * plan.core_cols, nonstd::span<const detail::RecursiveGaussian2DCheckpoint>(causalStates.data(), columnCount)), "write",
                                     "checkpoint scratch"));
        if(accumulated.invalid() || shouldCancel)
        {
          return accumulated;
        }
      }
      const usize yBegin = detail::RecursiveGaussian2DBlockBegin(blockIndex, plan);
      const usize rowCount = detail::RecursiveGaussian2DBlockRows(blockIndex, plan, dims[1]);
      source.resize(rowCount * columnCount);
      causal.resize(rowCount * columnCount);
      AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(detail::ReadRecursiveGaussian2DBlock<SrcT>(sourceStore, dims[0], yBegin, rowCount, xBegin, columnCount,
                                                                                                                            nonstd::span<SrcT>(source.data(), source.size()), shouldCancel),
                                                                                 "read", sourceName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      const usize columnBatchCount = (columnCount + 3) / 4;
      auto computeForward = [&](const Range& batchRange) {
        for(usize batchIndex = batchRange.min(); batchIndex < batchRange.max(); ++batchIndex)
        {
          const usize firstColumn = batchIndex * 4;
          const usize lanes = std::min<usize>(4, columnCount - firstColumn);
          if(lanes == 4)
          {
            detail::ComputeFourRecursiveGaussianCausalBlocks<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), rowCount, columnCount, firstColumn, blockIndex == 0, coefficients,
                                                                   nonstd::span<detail::RecursiveGaussian2DCheckpoint>(causalStates.data(), causalStates.size()),
                                                                   nonstd::span<double>(causal.data(), causal.size()));
          }
          else
          {
            for(usize lane = 0; lane < lanes; ++lane)
            {
              const usize column = firstColumn + lane;
              detail::ComputeRecursiveGaussianCausalBlock<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), rowCount, columnCount, column, blockIndex == 0, coefficients,
                                                                causalStates[column], nonstd::span<double>(causal.data(), causal.size()));
            }
          }
        }
      };
      ParallelDataAlgorithm parallelAlgorithm;
      parallelAlgorithm.setRange(0, columnBatchCount);
      parallelAlgorithm.execute(computeForward);
      progressThrottle.incrementPercent(1, 1);
    }

    antiCausalStates.assign(columnCount, {});
    for(usize reverseIndex = plan.block_count; reverseIndex > 0; --reverseIndex)
    {
      if(shouldCancel)
      {
        return accumulated;
      }
      const usize blockIndex = reverseIndex - 1;
      const usize yBegin = detail::RecursiveGaussian2DBlockBegin(blockIndex, plan);
      const usize rowCount = detail::RecursiveGaussian2DBlockRows(blockIndex, plan, dims[1]);
      const usize yEnd = yBegin + rowCount;
      const usize haloRows = std::min<usize>(4, dims[1] - yEnd);
      source.resize((rowCount + haloRows) * columnCount);
      causal.resize(rowCount * columnCount);
      filtered.resize(rowCount * columnCount);
      AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(detail::ReadRecursiveGaussian2DBlock<SrcT>(sourceStore, dims[0], yBegin, rowCount, xBegin, columnCount,
                                                                                                                            nonstd::span<SrcT>(source.data(), rowCount * columnCount), shouldCancel),
                                                                                 "read", sourceName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      if(haloRows > 0)
      {
        AccumulateTransferResult(accumulated,
                                 detail::WithRecursiveGaussianContext(
                                     detail::ReadRecursiveGaussian2DBlock<SrcT>(sourceStore, dims[0], yEnd, haloRows, xBegin, columnCount,
                                                                                nonstd::span<SrcT>(source.data(), source.size()).subspan(rowCount * columnCount, haloRows * columnCount), shouldCancel),
                                     "read", sourceName));
        if(accumulated.invalid() || shouldCancel)
        {
          return accumulated;
        }
      }
      if(blockIndex == 0)
      {
        std::ranges::fill(causalStates, detail::RecursiveGaussian2DCheckpoint{});
      }
      else
      {
        AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(
                                                  checkpointStore.copyIntoBuffer(blockIndex * plan.core_cols, nonstd::span<detail::RecursiveGaussian2DCheckpoint>(causalStates.data(), columnCount)),
                                                  "read", "checkpoint scratch"));
      }
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      const usize columnBatchCount = (columnCount + 3) / 4;
      auto computeBackward = [&](const Range& batchRange) {
        for(usize batchIndex = batchRange.min(); batchIndex < batchRange.max(); ++batchIndex)
        {
          const usize firstColumn = batchIndex * 4;
          const usize lanes = std::min<usize>(4, columnCount - firstColumn);
          if(lanes == 4)
          {
            detail::ComputeFourRecursiveGaussianCausalBlocks<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), rowCount, columnCount, firstColumn, blockIndex == 0, coefficients,
                                                                   nonstd::span<detail::RecursiveGaussian2DCheckpoint>(causalStates.data(), causalStates.size()),
                                                                   nonstd::span<double>(causal.data(), causal.size()));
            detail::ComputeFourRecursiveGaussianAntiCausalBlocks<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), nonstd::span<const double>(causal.data(), causal.size()), rowCount,
                                                                       columnCount, firstColumn, blockIndex + 1 == plan.block_count, coefficients,
                                                                       nonstd::span<std::array<double, 4>>(antiCausalStates.data(), antiCausalStates.size()),
                                                                       nonstd::span<float32>(filtered.data(), filtered.size()), pass.checked_smoothing);
          }
          else
          {
            for(usize lane = 0; lane < lanes; ++lane)
            {
              const usize column = firstColumn + lane;
              detail::ComputeRecursiveGaussianCausalBlock<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), rowCount, columnCount, column, blockIndex == 0, coefficients,
                                                                causalStates[column], nonstd::span<double>(causal.data(), causal.size()));
              detail::ComputeRecursiveGaussianAntiCausalBlock<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), nonstd::span<const double>(causal.data(), causal.size()), rowCount,
                                                                    columnCount, column, blockIndex + 1 == plan.block_count, coefficients, antiCausalStates[column],
                                                                    nonstd::span<float32>(filtered.data(), filtered.size()), pass.checked_smoothing);
            }
          }
        }
      };
      ParallelDataAlgorithm parallelAlgorithm;
      parallelAlgorithm.setRange(0, columnBatchCount);
      parallelAlgorithm.execute(computeBackward);
      if(shouldCancel)
      {
        return accumulated;
      }
      AccumulateTransferResult(accumulated, sink(yBegin, xBegin, rowCount, columnCount, nonstd::span<float32>(filtered.data(), filtered.size())));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      progressThrottle.incrementPercent(1, 1);
    }
  }
  return accumulated;
}

template <class T, class StoreT>
Result<> WriteRecursiveGaussian2DBlock(StoreT& store, usize dimX, usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<const T> values,
                                       const std::atomic_bool& shouldCancel = false)
{
  Result<> accumulated;
  if(shouldCancel)
  {
    return accumulated;
  }
  if(columnCount == dimX)
  {
    return store.copyFromBuffer(yBegin * dimX, values.subspan(0, rowCount * columnCount));
  }
  for(usize row = 0; row < rowCount; ++row)
  {
    AccumulateTransferResult(accumulated, store.copyFromBuffer(((yBegin + row) * dimX) + xBegin, values.subspan(row * columnCount, columnCount)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
  }
  return accumulated;
}

template <class SrcT, class SrcStoreT, class CheckpointStoreT, class SinkT>
Result<> RecursiveGaussian2DTiledXAxisToSink(const SrcStoreT& sourceStore, CheckpointStoreT& checkpointStore, const SizeVec3Type& dims, const RecursiveGaussianPlaneAxis& pass,
                                             const detail::RecursiveGaussian2DBufferPlan& plan, const std::atomic_bool& shouldCancel, SinkT&& sink, std::string_view sourceName = "source")
{
  Result<> accumulated;
  const usize blockValues = detail::RecursiveGaussian2DXBlockValues(dims[0], plan.core_cols);
  const usize blockCount = detail::RecursiveGaussian2DXBlockCount(dims[0], plan.core_cols);
  if(dims[0] - (blockCount - 1) * blockValues < 4 || checkpointStore.getSize() < blockCount)
  {
    return MakeErrorResult(
        -23623, fmt::format("Recursive Gaussian bounded 2D X tiles cannot represent a four-value recurrence block for width {} with {} checkpoint records.", dims[0], checkpointStore.getSize()));
  }

  const detail::RecursiveGaussianCoefficients coefficients = detail::ComputeRecursiveGaussianCoefficients(pass.sigma, pass.spacing, pass.order, pass.normalize_across_scale);
  std::vector<SrcT> source;
  std::vector<double> causal;
  std::vector<float32> filtered;
  for(usize y = 0; y < dims[1]; ++y)
  {
    detail::RecursiveGaussian2DCheckpoint causalState;
    for(usize blockIndex = 0; blockIndex < blockCount; ++blockIndex)
    {
      if(shouldCancel)
      {
        return accumulated;
      }
      if(blockIndex > 0)
      {
        AccumulateTransferResult(accumulated,
                                 detail::WithRecursiveGaussianContext(checkpointStore.copyFromBuffer(blockIndex, nonstd::span<const detail::RecursiveGaussian2DCheckpoint>(&causalState, 1)), "write",
                                                                      "checkpoint scratch"));
        if(accumulated.invalid() || shouldCancel)
        {
          return accumulated;
        }
      }
      const usize xBegin = blockIndex * blockValues;
      const usize valueCount = std::min(blockValues, dims[0] - xBegin);
      source.resize(valueCount);
      causal.resize(valueCount);
      AccumulateTransferResult(accumulated,
                               detail::WithRecursiveGaussianContext(sourceStore.copyIntoBuffer((y * dims[0]) + xBegin, nonstd::span<SrcT>(source.data(), source.size())), "read", sourceName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      detail::ComputeRecursiveGaussianCausalBlock<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), valueCount, 1, 0, blockIndex == 0, coefficients, causalState,
                                                        nonstd::span<double>(causal.data(), causal.size()));
    }

    std::array<double, 4> antiState{};
    for(usize reverseIndex = blockCount; reverseIndex > 0; --reverseIndex)
    {
      if(shouldCancel)
      {
        return accumulated;
      }
      const usize blockIndex = reverseIndex - 1;
      const usize xBegin = blockIndex * blockValues;
      const usize valueCount = std::min(blockValues, dims[0] - xBegin);
      const usize haloValues = std::min<usize>(4, dims[0] - (xBegin + valueCount));
      source.resize(valueCount + haloValues);
      causal.resize(valueCount);
      filtered.resize(valueCount);
      AccumulateTransferResult(accumulated,
                               detail::WithRecursiveGaussianContext(sourceStore.copyIntoBuffer((y * dims[0]) + xBegin, nonstd::span<SrcT>(source.data(), source.size())), "read", sourceName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      if(blockIndex == 0)
      {
        causalState = {};
      }
      else
      {
        AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(checkpointStore.copyIntoBuffer(blockIndex, nonstd::span<detail::RecursiveGaussian2DCheckpoint>(&causalState, 1)),
                                                                                   "read", "checkpoint scratch"));
      }
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      detail::ComputeRecursiveGaussianCausalBlock<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), valueCount, 1, 0, blockIndex == 0, coefficients, causalState,
                                                        nonstd::span<double>(causal.data(), causal.size()));
      detail::ComputeRecursiveGaussianAntiCausalBlock<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), nonstd::span<const double>(causal.data(), causal.size()), valueCount, 1, 0,
                                                            blockIndex + 1 == blockCount, coefficients, antiState, nonstd::span<float32>(filtered.data(), filtered.size()), pass.checked_smoothing);
      AccumulateTransferResult(accumulated, sink(y, xBegin, 1, valueCount, nonstd::span<float32>(filtered.data(), filtered.size())));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
    }
  }
  return accumulated;
}

template <class SrcT, class SrcStoreT, class CheckpointStoreT, class SinkT>
Result<> RecursiveGaussian2DXAxisToSink(const SrcStoreT& sourceStore, const SizeVec3Type& dims, const RecursiveGaussianPlaneAxis& pass, const detail::RecursiveGaussian2DBufferPlan& plan,
                                        CheckpointStoreT& checkpointStore, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, SinkT&& sink,
                                        std::string_view sourceName = "source")
{
  Result<> accumulated;
  if(pass.axis != 0 || dims[2] != 1 || dims[0] < 4 || dims[1] == 0 || !plan.valid || plan.block_rows == 0)
  {
    return MakeErrorResult(-23616,
                           fmt::format("Recursive Gaussian bounded 2D X pass received an invalid axis, dimension, or buffer plan for dimensions ({}).", string_utilities::FormatDimensions3D(dims)));
  }
  usize totalValues = 0;
  if(!detail::RecursiveGaussianCheckedMultiply(dims[0], dims[1], totalValues) || sourceStore.getSize() != totalValues)
  {
    return MakeErrorResult(-23617, fmt::format("Recursive Gaussian bounded 2D X pass expected {} values for dimensions ({}), but received {}.", totalValues, string_utilities::FormatDimensions3D(dims),
                                               sourceStore.getSize()));
  }
  if(plan.core_cols != dims[0])
  {
    return RecursiveGaussian2DTiledXAxisToSink<SrcT>(sourceStore, checkpointStore, dims, pass, plan, shouldCancel, std::forward<SinkT>(sink), sourceName);
  }

  usize rowsPerBlock = plan.block_rows;
  const std::optional<ShapeType> sourceChunkShape = sourceStore.getChunkShape();
  if(sourceChunkShape.has_value() && sourceChunkShape->size() >= 3 && (*sourceChunkShape)[0] == 1 && (*sourceChunkShape)[1] > 0 && (*sourceChunkShape)[1] <= rowsPerBlock &&
     (*sourceChunkShape)[2] == dims[0])
  {
    rowsPerBlock = (rowsPerBlock / (*sourceChunkShape)[1]) * (*sourceChunkShape)[1];
  }
  std::vector<SrcT> source;
  std::vector<float32> filtered;
  const detail::RecursiveGaussianCoefficients coefficients = detail::ComputeRecursiveGaussianCoefficients(pass.sigma, pass.spacing, pass.order, pass.normalize_across_scale);

  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(1 + (dims[1] - 1) / rowsPerBlock, "Recursive Gaussian: bounded 2D X pass");

  for(usize yBegin = 0; yBegin < dims[1]; yBegin += rowsPerBlock)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const usize rowCount = std::min(rowsPerBlock, dims[1] - yBegin);
    source.resize(rowCount * dims[0]);
    filtered.resize(rowCount * dims[0]);
    AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(sourceStore.copyIntoBuffer(yBegin * dims[0], nonstd::span<SrcT>(source.data(), source.size())), "read", sourceName));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    const SizeVec3Type blockDims{dims[0], rowCount, 1};
    detail::FilterFourRecursiveGaussianXRows<SrcT>(nonstd::span<const SrcT>(source.data(), source.size()), nonstd::span<float32>(filtered.data(), filtered.size()), blockDims[0], blockDims[1],
                                                   coefficients, shouldCancel, {}, pass.checked_smoothing);
    if(shouldCancel)
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, sink(yBegin, 0, rowCount, dims[0], nonstd::span<float32>(filtered.data(), filtered.size())));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    progressThrottle.incrementPercent(1, 1);
  }
  return accumulated;
}

template <class SrcT, class SrcStoreT, class WorkStoreT, class CheckpointStoreT, class SinkT>
Result<> RecursiveGaussian2DXYCascadeToSink(const SrcStoreT& sourceStore, WorkStoreT& workStore, CheckpointStoreT& checkpointStore, const SizeVec3Type& dims,
                                            const RecursiveGaussianPlaneAxis& firstPass, const RecursiveGaussianPlaneAxis& secondPass, const detail::RecursiveGaussian2DBufferPlan& plan,
                                            const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, SinkT&& sink, std::string_view sourceName = "source")
{
  if(firstPass.axis != 0 || secondPass.axis != 1)
  {
    return MakeErrorResult(-23618, fmt::format("Recursive Gaussian bounded 2D XY cascade requires axes 0 then 1, but received {} then {}.", firstPass.axis, secondPass.axis));
  }
  auto workSink = [&](usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<float32> values) {
    return detail::WithRecursiveGaussianContext(
        WriteRecursiveGaussian2DBlock<float32>(workStore, dims[0], yBegin, xBegin, rowCount, columnCount, nonstd::span<const float32>(values.data(), values.size()), shouldCancel), "write",
        "work scratch");
  };
  Result<> accumulated = RecursiveGaussian2DXAxisToSink<SrcT>(sourceStore, dims, firstPass, plan, checkpointStore, shouldCancel, messageHandler, workSink, sourceName);
  if(accumulated.invalid() || shouldCancel)
  {
    return accumulated;
  }
  AccumulateTransferResult(accumulated,
                           RecursiveGaussian2DYAxisToSink<float32>(workStore, dims, secondPass, plan, checkpointStore, shouldCancel, messageHandler, std::forward<SinkT>(sink), "work scratch"));
  return accumulated;
}

template <class SrcT, class SrcStoreT, class WorkStoreT, class CheckpointStoreT, class SinkT>
Result<> RecursiveGaussian2DYXCascadeToSink(const SrcStoreT& sourceStore, WorkStoreT& workStore, CheckpointStoreT& checkpointStore, const SizeVec3Type& dims,
                                            const RecursiveGaussianPlaneAxis& firstPass, const RecursiveGaussianPlaneAxis& secondPass, const detail::RecursiveGaussian2DBufferPlan& plan,
                                            const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, SinkT&& sink, std::string_view sourceName = "source")
{
  Result<> accumulated;
  if(firstPass.axis != 1 || secondPass.axis != 0)
  {
    return MakeErrorResult(-23619, fmt::format("Recursive Gaussian bounded 2D YX cascade requires axes 1 then 0, but received axes {} then {}.", firstPass.axis, secondPass.axis));
  }
  if(plan.core_cols != dims[0])
  {
    auto workSink = [&](usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<float32> values) {
      return detail::WithRecursiveGaussianContext(
          WriteRecursiveGaussian2DBlock<float32>(workStore, dims[0], yBegin, xBegin, rowCount, columnCount, nonstd::span<const float32>(values.data(), values.size()), shouldCancel), "write",
          "work scratch");
    };
    AccumulateTransferResult(accumulated, RecursiveGaussian2DYAxisToSink<SrcT>(sourceStore, dims, firstPass, plan, checkpointStore, shouldCancel, messageHandler, workSink, sourceName));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    std::vector<float32> terminalScratch;
    auto terminalSink = [&](usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<float32> filtered) -> Result<> {
      terminalScratch.resize(filtered.size());
      return sink(yBegin, xBegin, rowCount, columnCount, filtered, nonstd::span<float32>(terminalScratch.data(), terminalScratch.size()));
    };
    AccumulateTransferResult(accumulated, RecursiveGaussian2DXAxisToSink<float32>(workStore, dims, secondPass, plan, checkpointStore, shouldCancel, messageHandler, terminalSink, "work scratch"));
    return accumulated;
  }
  const detail::RecursiveGaussianCoefficients secondCoefficients =
      detail::ComputeRecursiveGaussianCoefficients(secondPass.sigma, secondPass.spacing, secondPass.order, secondPass.normalize_across_scale);
  std::vector<float32> secondOutput;
  auto firstSink = [&](usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<float32> firstOutput) -> Result<> {
    secondOutput.resize(firstOutput.size());
    const SizeVec3Type blockDims{dims[0], rowCount, 1};
    detail::FilterFourRecursiveGaussianXRows<float32>(nonstd::span<const float32>(firstOutput.data(), firstOutput.size()), nonstd::span<float32>(secondOutput.data(), secondOutput.size()),
                                                      blockDims[0], blockDims[1], secondCoefficients, shouldCancel, {}, secondPass.checked_smoothing);
    if(shouldCancel)
    {
      return {};
    }
    return sink(yBegin, xBegin, rowCount, columnCount, nonstd::span<float32>(secondOutput.data(), secondOutput.size()), firstOutput);
  };
  return RecursiveGaussian2DYAxisToSink<SrcT>(sourceStore, dims, firstPass, plan, checkpointStore, shouldCancel, messageHandler, firstSink, sourceName);
}

/**
 * @brief Streams each XY plane through two recursive-Gaussian passes and forwards the final float32 plane to a sink.
 *
 * Both pass axes must be distinct members of {0, 1}. Store access is
 * serial, while independent lines within each
 * staged plane are filtered in parallel. The float32 first-pass plane is deliberately materialized before the second
 * recurrence to preserve ITK's
 * inter-pass rounding. The sink runs only after both worker groups have completed and a
 * cancellation check has succeeded, so cancellation never exposes a partially computed plane.
 * @tparam SrcT Input pixel type.
 * @tparam SrcStoreT Input store with bulk read access.
 * @tparam SinkT Callable that consumes a completed XY plane.
 * @param src Source pixels in row-major order.
 * @param dims Image dimensions in X, Y, Z order.
 * @param firstPass Parameters for the first in-plane axis.
 * @param secondPass Parameters for the other in-plane axis.
 * @param shouldCancel Requests termination between transfers or passes.
 * @param messageHandler Receives progress messages.
 * @param sink Receives the flat offset and completed values of each plane.
 * @param sourceName Caller-supplied name of the source in read errors.
 * @return Transfer and sink diagnostics from the inspected planes.
 */
template <class SrcT, class SrcStoreT, class SinkT>
Result<> RecursiveGaussianXYPlaneCascadeToSink(const SrcStoreT& src, const SizeVec3Type& dims, const RecursiveGaussianPlaneAxis& firstPass, const RecursiveGaussianPlaneAxis& secondPass,
                                               const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, SinkT&& sink, std::string_view sourceName = "source")
{
  Result<> accumulated;
  if(firstPass.axis > 1 || secondPass.axis > 1 || firstPass.axis == secondPass.axis)
  {
    return MakeErrorResult(-23600, fmt::format("Recursive Gaussian XY plane cascade requires two distinct X/Y axes, but received axes {} and {}.", firstPass.axis, secondPass.axis));
  }

  const usize firstLineLength = firstPass.axis == 0 ? dims[0] : dims[1];
  const usize secondLineLength = secondPass.axis == 0 ? dims[0] : dims[1];
  if(firstLineLength < 4 || secondLineLength < 4)
  {
    return MakeErrorResult(-23603,
                           fmt::format("Recursive Gaussian XY plane cascade requires at least 4 pixels along each filtered axis. Dimensions are ({}); axis {} has {} pixels and axis {} has {} pixels.",
                                       string_utilities::FormatDimensions3D(dims), firstPass.axis, firstLineLength, secondPass.axis, secondLineLength));
  }

  usize planeValues = 0;
  usize totalValues = 0;
  if(!detail::RecursiveGaussianCheckedMultiply(dims[0], dims[1], planeValues) || !detail::RecursiveGaussianCheckedMultiply(planeValues, dims[2], totalValues))
  {
    return MakeErrorResult(-23601, fmt::format("Recursive Gaussian XY plane cascade dimensions ({}) overflow the addressable value count.", string_utilities::FormatDimensions3D(dims)));
  }
  if(planeValues == 0 || dims[2] == 0 || src.getSize() != totalValues)
  {
    return MakeErrorResult(-23602,
                           fmt::format("Recursive Gaussian XY plane cascade expected {} scalar values for dimensions ({}), but the source store contains {}. Ensure the source is a single-component "
                                       "array whose tuple shape matches the Image Geometry.",
                                       totalValues, string_utilities::FormatDimensions3D(dims), src.getSize()));
  }

  std::vector<SrcT> srcPlane(planeValues);
  std::vector<float32> firstPlane(planeValues);
  std::vector<float32> secondPlane(planeValues);
  const detail::RecursiveGaussianCoefficients firstCoefficients = detail::ComputeRecursiveGaussianCoefficients(firstPass.sigma, firstPass.spacing, firstPass.order, firstPass.normalize_across_scale);
  const detail::RecursiveGaussianCoefficients secondCoefficients =
      detail::ComputeRecursiveGaussianCoefficients(secondPass.sigma, secondPass.spacing, secondPass.order, secondPass.normalize_across_scale);

  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(dims[2], "Recursive Gaussian: filtering XY planes");

  for(usize z = 0; z < dims[2]; ++z)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const usize planeOffset = z * planeValues;
    AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(src.copyIntoBuffer(planeOffset, nonstd::span<SrcT>(srcPlane.data(), planeValues)), "read", sourceName));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }

    detail::FilterRecursiveGaussianXYPlane<SrcT>(nonstd::span<const SrcT>(srcPlane.data(), planeValues), nonstd::span<float32>(firstPlane.data(), planeValues), dims, firstPass, firstCoefficients,
                                                 shouldCancel);
    if(shouldCancel)
    {
      return accumulated;
    }
    detail::FilterRecursiveGaussianXYPlane<float32>(nonstd::span<const float32>(firstPlane.data(), planeValues), nonstd::span<float32>(secondPlane.data(), planeValues), dims, secondPass,
                                                    secondCoefficients, shouldCancel);
    if(shouldCancel)
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, sink(planeOffset, nonstd::span<float32>(secondPlane.data(), planeValues)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    progressThrottle.incrementPercent(1, 1);
  }
  return accumulated;
}

// One separable recursive-Gaussian pass along `axis` (0=x,1=y,2=z). Reads `src` (any scalar SrcT), promotes each line
// to double, runs the Deriche IIR in double, casts to float32 into `dst` (matching ITK's float32 InternalRealType
// intermediate). `src` may alias `dst` (both float32) for in-place later passes — each line/plane/slab is fully read
// before it is written. The filtered axis must have >= 4 pixels (caller-validated).
template <class SrcT, class SrcStoreT, class DstStoreT>
Result<> RecursiveGaussianAxisPass(const SrcStoreT& src, DstStoreT& dst, const SizeVec3Type& dims, uint32 axis, double sigma, double spacing, int order, bool normalizeAcrossScale,
                                   const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, const RecursiveGaussianPassOptions& options = {},
                                   std::string_view sourceName = "source", std::string_view destinationName = "destination")
{
  Result<> accumulated;
  const int64 nX = static_cast<int64>(dims[0]);
  const int64 ny = static_cast<int64>(dims[1]);
  const int64 nz = static_cast<int64>(dims[2]);
  const usize slice = static_cast<usize>(nX) * static_cast<usize>(ny);

  const detail::RecursiveGaussianCoefficients coeffs = detail::ComputeRecursiveGaussianCoefficients(sigma, spacing, order, normalizeAcrossScale);

  const int64 ln = (axis == 0) ? nX : ((axis == 1) ? ny : nz);
  assert(ln >= 4); // the >= 4 contract is enforced by preflight ValidateSeparableImageDims; assert guards the engine boundary

  ThrottledMessageHandler progressThrottle(messageHandler);
  const std::string progressLabel = fmt::format("Recursive Gaussian: Filtering Axis {}", axis);
  messageHandler.sendInfoMessage(progressLabel);
  progressThrottle.reset(axis == 2 ? static_cast<usize>(ny) : static_cast<usize>(nz), progressLabel);

  std::mutex progressMutex;
  const auto sendThreadSafeProgress = [&](usize completed) {
    const std::lock_guard<std::mutex> guard(progressMutex);
    progressThrottle.incrementPercent(completed);
  };
  const auto* inMemorySrcPtr = detail::GetRecursiveGaussianDataStore<SrcT>(src);
  auto* inMemoryDstPtr = detail::GetRecursiveGaussianDataStore<float32>(dst);
  if(options.use_in_memory_fast_path && inMemorySrcPtr != nullptr && inMemoryDstPtr != nullptr && axis == 0)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const nonstd::span<const SrcT> srcValues = inMemorySrcPtr->createSpan();
    nonstd::span<float32> dstValues = inMemoryDstPtr->createSpan();
    progressThrottle.reset((static_cast<usize>(ny * nz) + 3) / 4, progressLabel);
    detail::FilterFourRecursiveGaussianXRows(srcValues, dstValues, static_cast<usize>(nX), static_cast<usize>(ny * nz), coeffs, shouldCancel, sendThreadSafeProgress, options.checked_smoothing);
    return accumulated;
  }
  if(options.use_in_memory_fast_path && inMemorySrcPtr != nullptr && inMemoryDstPtr != nullptr && axis != 0)
  {
    if(shouldCancel)
    {
      return accumulated;
    }

    const nonstd::span<const SrcT> srcValues = inMemorySrcPtr->createSpan();
    nonstd::span<float32> dstValues = inMemoryDstPtr->createSpan();
    const usize lineLength = static_cast<usize>(ln);
    const usize linesPerPlane = axis == 1 ? static_cast<usize>(nX) : slice;
    const usize batchesPerPlane = (linesPerPlane + 3) / 4;
    const usize planeCount = axis == 1 ? static_cast<usize>(nz) : 1;
    const usize stride = axis == 1 ? static_cast<usize>(nX) : slice;

    progressThrottle.reset(batchesPerPlane * planeCount, progressLabel);
    auto filterLineBatches = [&](const Range& batchRange) {
      static thread_local std::vector<double> batchData;
      static thread_local std::vector<double> batchOuts;
      static thread_local std::vector<double> tailData;
      static thread_local std::vector<double> tailOuts;
      batchData.resize(lineLength * 4);
      batchOuts.resize(lineLength * 4);
      tailData.resize(lineLength);
      tailOuts.resize(lineLength);

      for(usize batchIndex = batchRange.min(); batchIndex < batchRange.max(); ++batchIndex)
      {
        if(shouldCancel)
        {
          return;
        }
        const usize plane = batchIndex / batchesPerPlane;
        const usize firstLine = (batchIndex % batchesPerPlane) * 4;
        const usize lanes = std::min<usize>(4, linesPerPlane - firstLine);
        const usize base = plane * slice + firstLine;

        if(lanes == 4)
        {
          for(usize i = 0; i < lineLength; ++i)
          {
            const usize source = base + i * stride;
            for(usize lane = 0; lane < 4; ++lane)
            {
              batchData[i * 4 + lane] = static_cast<double>(srcValues[source + lane]);
            }
          }
          detail::FilterFourDataArrays(batchOuts.data(), batchData.data(), lineLength, coeffs);
          for(usize i = 0; i < lineLength; ++i)
          {
            const usize destination = base + i * stride;
            for(usize lane = 0; lane < 4; ++lane)
            {
              dstValues[destination + lane] = detail::NarrowRecursiveGaussianValue(batchOuts[(i * 4) + lane], options.checked_smoothing);
            }
          }
        }
        else
        {
          for(usize lane = 0; lane < lanes; ++lane)
          {
            for(usize i = 0; i < lineLength; ++i)
            {
              tailData[i] = static_cast<double>(srcValues[base + lane + i * stride]);
            }
            detail::FilterDataArray(tailOuts.data(), tailData.data(), lineLength, coeffs);
            for(usize i = 0; i < lineLength; ++i)
            {
              dstValues[base + lane + (i * stride)] = detail::NarrowRecursiveGaussianValue(tailOuts[i], options.checked_smoothing);
            }
          }
        }
        sendThreadSafeProgress(1);
      }
    };

    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, batchesPerPlane * planeCount);
    parallelAlgorithm.execute(filterLineBatches);
    return accumulated;
  }

  // NOTE: the per-line IIR scratch (`data`/`outs`/`scratch`) is NOT allocated here. Each axis pass stages one
  // plane/slab into a LOCAL buffer (serial, one resident at a time -> bounded memory) and then filters its
  // independent 1-D lines with a ParallelDataAlgorithm; every worker allocates its OWN thread-local scratch so
  // there is no shared mutable state. The parallel region touches only the staged local buffers -- never the
  // store -- so it is byte-exact and safe for BOTH in-core and OOC with no store-thread-safety concern (each
  // output line depends only on its own input line + read-only coeffs, so reordering lines changes nothing).

  const usize outerTotal = axis == 2 ? static_cast<usize>(ny) : static_cast<usize>(nz);
  const usize reportStride = std::min<usize>(16, std::max<usize>(1, outerTotal / 100));
  usize lastReported = 0;
  const auto reportProgress = [&](usize completed) {
    if(completed == outerTotal || completed - lastReported >= reportStride)
    {
      lastReported = completed;
      progressThrottle.updatePercent(completed);
    }
  };

  if(axis == 0)
  {
    // X pass: stage a whole z-plane, filter each contiguous nX-row in parallel, write the plane back. Reading the
    // full plane before writing it keeps in-place aliasing (src may alias dst) safe -- and makes this pass memory
    // O(slice), the same bound the Y pass already uses. X-pass lines never cross a plane, so each plane is fully
    // independent of the others.
    std::vector<SrcT> srcPlane(slice);
    std::vector<float32> dstPlane(slice);
    for(int64 z = 0; z < nz; ++z)
    {
      if(shouldCancel)
      {
        return accumulated;
      }
      const usize planeOff = static_cast<usize>(z) * slice;
      AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(src.copyIntoBuffer(planeOff, nonstd::span<SrcT>(srcPlane.data(), slice)), "read", sourceName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      // Parallel over rows [0, nY): each worker filters a disjoint set of contiguous nX-rows with its OWN
      // thread-local scratch, gathering from srcPlane and scattering into dstPlane at disjoint indices. Pure
      // local-buffer compute -- no store access -> no synchronization needed.
      auto filterRows = [&](const Range& rowRange) {
        static thread_local std::vector<double> data;
        static thread_local std::vector<double> outs;
        data.resize(static_cast<usize>(nX));
        outs.resize(static_cast<usize>(nX));
        for(usize y = rowRange.min(); y < rowRange.max(); ++y)
        {
          const usize rowOff = y * static_cast<usize>(nX);
          for(int64 i = 0; i < nX; ++i)
          {
            data[static_cast<usize>(i)] = static_cast<double>(srcPlane[rowOff + static_cast<usize>(i)]);
          }
          detail::FilterDataArray(outs.data(), data.data(), static_cast<usize>(nX), coeffs);
          for(int64 i = 0; i < nX; ++i)
          {
            dstPlane[rowOff + static_cast<usize>(i)] = detail::NarrowRecursiveGaussianValue(outs[static_cast<usize>(i)], options.checked_smoothing);
          }
        }
      };
      ParallelDataAlgorithm parallelAlgorithm;
      parallelAlgorithm.setRange(0, static_cast<usize>(ny));
      parallelAlgorithm.execute(filterRows);
      if(shouldCancel)
      {
        return accumulated;
      }
      AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(dst.copyFromBuffer(planeOff, nonstd::span<const float32>(dstPlane.data(), slice)), "write", destinationName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      reportProgress(static_cast<usize>(z + 1));
    }
    return accumulated;
  }

  if(axis == 1)
  {
    // Y pass: read a whole z-plane, gather each column (stride nX, count nY), write the plane back.
    std::vector<SrcT> srcPlane(slice);
    std::vector<float32> dstPlane(slice);
    for(int64 z = 0; z < nz; ++z)
    {
      if(shouldCancel)
      {
        return accumulated;
      }
      const usize planeOff = static_cast<usize>(z) * slice;
      AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(src.copyIntoBuffer(planeOff, nonstd::span<SrcT>(srcPlane.data(), slice)), "read", sourceName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      // Parallel over columns [0, nX): each worker filters a disjoint set of columns (stride nX, count nY) with
      // its OWN thread-local scratch, gathering from srcPlane and scattering into dstPlane at disjoint indices.
      // Pure local-buffer compute -- no store access -> no synchronization needed.
      auto filterColumns = [&](const Range& colRange) {
        static thread_local std::vector<double> data;
        static thread_local std::vector<double> outs;
        data.resize(static_cast<usize>(ny));
        outs.resize(static_cast<usize>(ny));
        for(usize x = colRange.min(); x < colRange.max(); ++x)
        {
          for(int64 j = 0; j < ny; ++j)
          {
            data[static_cast<usize>(j)] = static_cast<double>(srcPlane[static_cast<usize>(j) * static_cast<usize>(nX) + x]);
          }
          detail::FilterDataArray(outs.data(), data.data(), static_cast<usize>(ny), coeffs);
          for(int64 j = 0; j < ny; ++j)
          {
            dstPlane[(static_cast<usize>(j) * static_cast<usize>(nX)) + x] = detail::NarrowRecursiveGaussianValue(outs[static_cast<usize>(j)], options.checked_smoothing);
          }
        }
      };
      ParallelDataAlgorithm parallelAlgorithm;
      parallelAlgorithm.setRange(0, static_cast<usize>(nX));
      parallelAlgorithm.execute(filterColumns);
      if(shouldCancel)
      {
        return accumulated;
      }
      AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(dst.copyFromBuffer(planeOff, nonstd::span<const float32>(dstPlane.data(), slice)), "write", destinationName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      reportProgress(static_cast<usize>(z + 1));
    }
    return accumulated;
  }

  // Z pass (3D only): stage consecutive Y rows across every Z plane. A batch converts many small per-row HDF5
  // operations into one contiguous read and write per Z plane while retaining a fixed memory budget. The one-row
  // minimum is an indivisible XZ staging unit and may exceed the requested budget for exceptionally wide/deep data.
  usize stagingByteBudget = options.staging_byte_budget;
  CacheMemoryBudgetManager::WorkingMemoryReservation stagingReservation;
  if(stagingByteBudget == RecursiveGaussianPassOptions::k_FallbackStagingBytes)
  {
    auto saturatingMultiply = [](uint64 left, uint64 right) { return left != 0 && right > std::numeric_limits<uint64>::max() / left ? std::numeric_limits<uint64>::max() : left * right; };
    uint64 usefulBytes = saturatingMultiply(static_cast<uint64>(dims[0]), static_cast<uint64>(dims[1]));
    usefulBytes = saturatingMultiply(usefulBytes, static_cast<uint64>(dims[2]));
    usefulBytes = saturatingMultiply(usefulBytes, static_cast<uint64>(sizeof(SrcT) + sizeof(float32)));
    stagingReservation = ReserveWorkingMemoryFraction(usefulBytes, RecursiveGaussianPassOptions::k_AdaptiveStagingNumerator, RecursiveGaussianPassOptions::k_AdaptiveStagingDenominator,
                                                      RecursiveGaussianPassOptions::k_FallbackStagingBytes);
    if(stagingReservation.sizeBytes() > 0)
    {
      stagingByteBudget = static_cast<usize>(std::min<uint64>(stagingReservation.sizeBytes(), std::numeric_limits<usize>::max()));
    }
  }
  const usize maxYRows = detail::ComputeRecursiveGaussianZBatchRowCount<SrcT>(dims, stagingByteBudget);
  if(stagingReservation.sizeBytes() > 0 && dims[0] <= std::numeric_limits<usize>::max() / dims[2])
  {
    const usize valuesPerRow = dims[0] * dims[2];
    constexpr usize k_BytesPerStagedValue = sizeof(SrcT) + sizeof(float32);
    if(valuesPerRow <= std::numeric_limits<usize>::max() / k_BytesPerStagedValue && maxYRows <= std::numeric_limits<usize>::max() / (valuesPerRow * k_BytesPerStagedValue))
    {
      stagingReservation.shrinkTo(static_cast<uint64>(maxYRows * valuesPerRow * k_BytesPerStagedValue));
    }
  }
  std::vector<SrcT> srcSlab;
  std::vector<float32> dstSlab;
  for(usize yBegin = 0; yBegin < dims[1]; yBegin += maxYRows)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const usize yCount = std::min(maxYRows, dims[1] - yBegin);
    const usize valuesPerPlaneBlock = yCount * dims[0];
    const usize batchValues = valuesPerPlaneBlock * dims[2];
    srcSlab.resize(batchValues);
    dstSlab.resize(batchValues);
    for(usize z = 0; z < dims[2]; ++z)
    {
      if(shouldCancel)
      {
        return accumulated;
      }
      const usize blockOffset = (z * dims[1] + yBegin) * dims[0];
      AccumulateTransferResult(
          accumulated, detail::WithRecursiveGaussianContext(src.copyIntoBuffer(blockOffset, nonstd::span<SrcT>(srcSlab.data(), srcSlab.size()).subspan(z * valuesPerPlaneBlock, valuesPerPlaneBlock)),
                                                            "read", sourceName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
    }
    // Adjacent X/Y lines are independent and occupy adjacent lanes in every staged Z plane. Workers touch only
    // disjoint local-buffer lines; all store access remains outside the parallel region.
    const usize lineCount = valuesPerPlaneBlock;
    const usize lineBatchCount = (lineCount + 3) / 4;
    auto filterZLineBatches = [&](const Range& batchRange) {
      static thread_local std::vector<double> batchData;
      static thread_local std::vector<double> batchOuts;
      static thread_local std::vector<double> tailData;
      static thread_local std::vector<double> tailOuts;
      batchData.resize(dims[2] * 4);
      batchOuts.resize(dims[2] * 4);
      tailData.resize(dims[2]);
      tailOuts.resize(dims[2]);
      for(usize batchIndex = batchRange.min(); batchIndex < batchRange.max(); ++batchIndex)
      {
        if(shouldCancel)
        {
          return;
        }
        const usize firstLine = batchIndex * 4;
        const usize lanes = std::min<usize>(4, lineCount - firstLine);
        if(lanes == 4)
        {
          for(usize z = 0; z < dims[2]; ++z)
          {
            const usize source = z * valuesPerPlaneBlock + firstLine;
            for(usize lane = 0; lane < 4; ++lane)
            {
              batchData[z * 4 + lane] = static_cast<double>(srcSlab[source + lane]);
            }
          }
          detail::FilterFourDataArrays(batchOuts.data(), batchData.data(), dims[2], coeffs);
          for(usize z = 0; z < dims[2]; ++z)
          {
            const usize destination = z * valuesPerPlaneBlock + firstLine;
            for(usize lane = 0; lane < 4; ++lane)
            {
              dstSlab[destination + lane] = detail::NarrowRecursiveGaussianValue(batchOuts[(z * 4) + lane], options.checked_smoothing);
            }
          }
        }
        else
        {
          for(usize lane = 0; lane < lanes; ++lane)
          {
            for(usize z = 0; z < dims[2]; ++z)
            {
              tailData[z] = static_cast<double>(srcSlab[z * valuesPerPlaneBlock + firstLine + lane]);
            }
            detail::FilterDataArray(tailOuts.data(), tailData.data(), dims[2], coeffs);
            for(usize z = 0; z < dims[2]; ++z)
            {
              dstSlab[(z * valuesPerPlaneBlock) + firstLine + lane] = detail::NarrowRecursiveGaussianValue(tailOuts[z], options.checked_smoothing);
            }
          }
        }
      }
    };
    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, lineBatchCount);
    parallelAlgorithm.execute(filterZLineBatches);
    if(shouldCancel)
    {
      return accumulated;
    }
    for(usize z = 0; z < dims[2]; ++z)
    {
      if(shouldCancel)
      {
        return accumulated;
      }
      const usize blockOffset = (z * dims[1] + yBegin) * dims[0];
      AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(
                                                dst.copyFromBuffer(blockOffset, nonstd::span<const float32>(dstSlab.data(), dstSlab.size()).subspan(z * valuesPerPlaneBlock, valuesPerPlaneBlock)),
                                                "write", destinationName));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
    }
    reportProgress(yBegin + yCount);
  }
  return accumulated;
}

// ---- Element-wise helpers over float32 stores. Streamed paths use the shared shape-aware pointwise planner so every
// non-final OOC transfer contains complete trailing-dimensional slabs while combined scratch targets at most 64 MiB. ----

namespace detail
{
inline Result<PointwiseBatchPlan> MakeRecursiveGaussianPostprocessingPlan(usize totalValues, usize bytesPerValue, usize requestedScratchBytes, std::initializer_list<PointwiseEndpointLayout> endpoints)
{
  const usize targetScratchBytes = std::min(requestedScratchBytes, k_PointwiseTargetScratchBytes);
  const usize targetValues = std::max<usize>(1, targetScratchBytes / bytesPerValue);
  return MakePointwiseBatchPlan(totalValues, targetValues, endpoints);
}

template <class TransformT>
bool TransformRecursiveGaussianBatch(usize count, const std::atomic_bool& shouldCancel, TransformT&& transform)
{
  constexpr usize k_CancelCheckValues = 65536;
  usize blockStart = 0;
  while(blockStart < count)
  {
    if(shouldCancel)
    {
      return false;
    }
    const usize blockEnd = blockStart + std::min(k_CancelCheckValues, count - blockStart);
    for(usize i = blockStart; i < blockEnd; ++i)
    {
      transform(i);
    }
    blockStart = blockEnd;
  }
  return true;
}

// @p DstStoreT is generalized (rather than fixed to AbstractDataStore<float32>) so this same batched transform serves
// both a real output store and a raw GaussianTemporaryStore<float32> accumulator -- either endpoint exposes the same
// getSize()/copyIntoBuffer()/copyFromBuffer() bulk-I/O surface.
template <class DstStoreT, class TransformT>
Result<> TransformTemporaryGaussianIntoStore(DstStoreT& destination, const GaussianTemporaryStore<float32>& source, bool readDestination, const std::atomic_bool& shouldCancel, TransformT&& transform)
{
  const usize total = destination.getSize();
  if(source.getSize() != total)
  {
    return MakeErrorResult(-23612, fmt::format("Gaussian fixed-record transform source contains {} values, but its destination contains {} values.", source.getSize(), total));
  }
  const usize bytesPerValue = sizeof(float32) * (readDestination ? 2 : 1);
  Result<> accumulated;
  const usize batchValues = std::max<usize>(1, k_PointwiseTargetScratchBytes / bytesPerValue);
  std::vector<float32> sourceBuffer(std::min(batchValues, total));
  std::vector<float32> destinationBuffer(readDestination ? std::min(batchValues, total) : 0);
  for(usize start = 0; start < total;)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const usize count = std::min(batchValues, total - start);
    AccumulateTransferResult(accumulated, source.copyIntoBuffer(start, nonstd::span<float32>(sourceBuffer.data(), count)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    float32* outputPtr = sourceBuffer.data();
    if(readDestination)
    {
      AccumulateTransferResult(accumulated, destination.copyIntoBuffer(start, nonstd::span<float32>(destinationBuffer.data(), count)));
      if(accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      outputPtr = destinationBuffer.data();
    }
    if(!TransformRecursiveGaussianBatch(count, shouldCancel, [&](usize index) { outputPtr[index] = transform(outputPtr[index], sourceBuffer[index]); }))
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, destination.copyFromBuffer(start, nonstd::span<const float32>(outputPtr, count)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    start += count;
  }
  return accumulated;
}
} // namespace detail

// dst[i] = (float32)sqr((double)src[i] / spacing) — GradientMagnitude FIRST-axis OVERWRITE (does NOT read dst). Writing
// the first axis's contribution directly is bit-identical to FillFloat32Store(dst, 0) then AccumulateSquaredOverSpacing:
// the Accumulate adds (double)0.0f, and adding 0.0 in double is exact, so the float32 result is unchanged. This lets the
// first accumulation axis skip a full-volume fill AND the first full-volume dst read.
inline Result<> SetSquaredOverSpacing(AbstractDataStore<float32>& dst, const AbstractDataStore<float32>& src, double spacing, const std::atomic_bool& shouldCancel,
                                      const detail::PointwiseExecutionOptions& options = {})
{
  const usize total = dst.getSize();
  if(src.getSize() != total)
  {
    return MakeErrorResult(-23604, fmt::format("Recursive Gaussian squared-derivative source contains {} values, but its destination contains {} values.", src.getSize(), total));
  }
  const auto* inMemorySrcPtr = dynamic_cast<const DataStore<float32>*>(&src);
  auto* inMemoryDstPtr = dynamic_cast<DataStore<float32>*>(&dst);
  if(!options.force_buffered && inMemorySrcPtr != nullptr && inMemoryDstPtr != nullptr)
  {
    const nonstd::span<const float32> srcValues = inMemorySrcPtr->createSpan();
    nonstd::span<float32> dstValues = inMemoryDstPtr->createSpan();
    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, total);
    parallelAlgorithm.execute([&](const Range& range) {
      detail::TransformRecursiveGaussianBatch(range.max() - range.min(), shouldCancel, [&](usize localIndex) {
        const usize i = range.min() + localIndex;
        const double value = static_cast<double>(srcValues[i]) / spacing;
        dstValues[i] = static_cast<float32>(value * value);
      });
    });
    return {};
  }
  Result<detail::PointwiseBatchPlan> planResult = detail::MakeRecursiveGaussianPostprocessingPlan(
      total, sizeof(float32), options.target_scratch_bytes,
      {{.store_type = src.getStoreType(), .tuple_shape = src.getTupleShape(), .num_components = src.getNumberOfComponents(), .name = "squared-derivative input"},
       {.store_type = dst.getStoreType(),
        .tuple_shape = dst.getTupleShape(),
        .num_components = dst.getNumberOfComponents(),
        .name = "squared-derivative output",
        .access = detail::PointwiseEndpointLayout::Access::Write}});
  if(planResult.invalid())
  {
    return ConvertResult(std::move(planResult));
  }
  const usize batchValues = planResult.value().batch_values;
  Result<> accumulated = ConvertResult(std::move(planResult));
  std::vector<float32> buf(std::min(batchValues, total));
  for(usize start = 0; start < total;)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const usize n = std::min(batchValues, total - start);
    AccumulateTransferResult(accumulated, src.copyIntoBuffer(start, nonstd::span<float32>(buf.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    if(!detail::TransformRecursiveGaussianBatch(n, shouldCancel, [&](usize i) {
         const double bd = static_cast<double>(buf[i]) / spacing;
         buf[i] = static_cast<float32>(bd * bd);
       }))
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, dst.copyFromBuffer(start, nonstd::span<const float32>(buf.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    start += n;
  }
  return accumulated;
}

// acc[i] = (float32)((double)acc[i] + sqr((double)deriv[i] / spacing)) — GradientMagnitude accumulation.
inline Result<> AccumulateSquaredOverSpacing(AbstractDataStore<float32>& acc, const AbstractDataStore<float32>& deriv, double spacing, const std::atomic_bool& shouldCancel,
                                             const detail::PointwiseExecutionOptions& options = {})
{
  const usize total = acc.getSize();
  if(deriv.getSize() != total)
  {
    return MakeErrorResult(-23605, fmt::format("Recursive Gaussian derivative source contains {} values, but its accumulator contains {} values.", deriv.getSize(), total));
  }
  auto* inMemoryAccPtr = dynamic_cast<DataStore<float32>*>(&acc);
  const auto* inMemoryDerivPtr = dynamic_cast<const DataStore<float32>*>(&deriv);
  if(!options.force_buffered && inMemoryAccPtr != nullptr && inMemoryDerivPtr != nullptr)
  {
    nonstd::span<float32> accValues = inMemoryAccPtr->createSpan();
    const nonstd::span<const float32> derivValues = inMemoryDerivPtr->createSpan();
    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, total);
    parallelAlgorithm.execute([&](const Range& range) {
      detail::TransformRecursiveGaussianBatch(range.max() - range.min(), shouldCancel, [&](usize localIndex) {
        const usize i = range.min() + localIndex;
        const double value = static_cast<double>(derivValues[i]) / spacing;
        accValues[i] = static_cast<float32>(static_cast<double>(accValues[i]) + value * value);
      });
    });
    return {};
  }
  Result<detail::PointwiseBatchPlan> planResult = detail::MakeRecursiveGaussianPostprocessingPlan(
      total, sizeof(float32) * 2, options.target_scratch_bytes,
      {{.store_type = acc.getStoreType(),
        .tuple_shape = acc.getTupleShape(),
        .num_components = acc.getNumberOfComponents(),
        .name = "gradient accumulator",
        .access = detail::PointwiseEndpointLayout::Access::Write},
       {.store_type = deriv.getStoreType(), .tuple_shape = deriv.getTupleShape(), .num_components = deriv.getNumberOfComponents(), .name = "gradient derivative"}});
  if(planResult.invalid())
  {
    return ConvertResult(std::move(planResult));
  }
  const usize batchValues = planResult.value().batch_values;
  Result<> accumulated = ConvertResult(std::move(planResult));
  std::vector<float32> a(std::min(batchValues, total));
  std::vector<float32> b(std::min(batchValues, total));
  for(usize start = 0; start < total;)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const usize n = std::min(batchValues, total - start);
    AccumulateTransferResult(accumulated, acc.copyIntoBuffer(start, nonstd::span<float32>(a.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, deriv.copyIntoBuffer(start, nonstd::span<float32>(b.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    if(!detail::TransformRecursiveGaussianBatch(n, shouldCancel, [&](usize i) {
         const double bd = static_cast<double>(b[i]) / spacing;
         a[i] = static_cast<float32>(static_cast<double>(a[i]) + bd * bd);
       }))
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, acc.copyFromBuffer(start, nonstd::span<const float32>(a.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    start += n;
  }
  return accumulated;
}

// dst[i] = (float32)((double)src[i] * invSpacingSq) — Laplacian FIRST-axis OVERWRITE (does NOT read dst). Writing the
// first axis's contribution directly is bit-identical to FillFloat32Store(dst, 0) then AccumulateScaledDerivative: the
// Accumulate adds (double)0.0f, and adding 0.0 in double is exact, so the float32 result is unchanged. This lets the
// first accumulation axis skip a full-volume fill AND the first full-volume dst read.
inline Result<> SetScaledDerivative(AbstractDataStore<float32>& dst, const AbstractDataStore<float32>& src, double invSpacingSq, const std::atomic_bool& shouldCancel,
                                    const detail::PointwiseExecutionOptions& options = {})
{
  const usize total = dst.getSize();
  if(src.getSize() != total)
  {
    return MakeErrorResult(-23606, fmt::format("Recursive Gaussian scaled-derivative source contains {} values, but its destination contains {} values.", src.getSize(), total));
  }
  const auto* inMemorySrcPtr = dynamic_cast<const DataStore<float32>*>(&src);
  auto* inMemoryDstPtr = dynamic_cast<DataStore<float32>*>(&dst);
  if(!options.force_buffered && inMemorySrcPtr != nullptr && inMemoryDstPtr != nullptr)
  {
    const nonstd::span<const float32> srcValues = inMemorySrcPtr->createSpan();
    nonstd::span<float32> dstValues = inMemoryDstPtr->createSpan();
    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, total);
    if(invSpacingSq == 1.0)
    {
      parallelAlgorithm.execute([&](const Range& range) {
        if(!shouldCancel)
        {
          std::copy(srcValues.begin() + range.min(), srcValues.begin() + range.max(), dstValues.begin() + range.min());
        }
      });
    }
    else
    {
      parallelAlgorithm.execute([&](const Range& range) {
        detail::TransformRecursiveGaussianBatch(range.max() - range.min(), shouldCancel, [&](usize localIndex) {
          const usize i = range.min() + localIndex;
          dstValues[i] = static_cast<float32>(static_cast<double>(srcValues[i]) * invSpacingSq);
        });
      });
    }
    return {};
  }
  Result<detail::PointwiseBatchPlan> planResult = detail::MakeRecursiveGaussianPostprocessingPlan(
      total, sizeof(float32), options.target_scratch_bytes,
      {{.store_type = src.getStoreType(), .tuple_shape = src.getTupleShape(), .num_components = src.getNumberOfComponents(), .name = "scaled-derivative input"},
       {.store_type = dst.getStoreType(),
        .tuple_shape = dst.getTupleShape(),
        .num_components = dst.getNumberOfComponents(),
        .name = "scaled-derivative output",
        .access = detail::PointwiseEndpointLayout::Access::Write}});
  if(planResult.invalid())
  {
    return ConvertResult(std::move(planResult));
  }
  const usize batchValues = planResult.value().batch_values;
  Result<> accumulated = ConvertResult(std::move(planResult));
  std::vector<float32> buf(std::min(batchValues, total));
  for(usize start = 0; start < total;)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const usize n = std::min(batchValues, total - start);
    AccumulateTransferResult(accumulated, src.copyIntoBuffer(start, nonstd::span<float32>(buf.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    if(invSpacingSq != 1.0 && !detail::TransformRecursiveGaussianBatch(n, shouldCancel, [&](usize i) { buf[i] = static_cast<float32>(static_cast<double>(buf[i]) * invSpacingSq); }))
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, dst.copyFromBuffer(start, nonstd::span<const float32>(buf.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    start += n;
  }
  return accumulated;
}

// acc[i] = (float32)((double)acc[i] + (double)deriv[i] * invSpacingSq) — Laplacian accumulation.
inline Result<> AccumulateScaledDerivative(AbstractDataStore<float32>& acc, const AbstractDataStore<float32>& deriv, double invSpacingSq, const std::atomic_bool& shouldCancel,
                                           const detail::PointwiseExecutionOptions& options = {})
{
  const usize total = acc.getSize();
  if(deriv.getSize() != total)
  {
    return MakeErrorResult(-23607, fmt::format("Recursive Gaussian scaled-derivative source contains {} values, but its accumulator contains {} values.", deriv.getSize(), total));
  }
  auto* inMemoryAccPtr = dynamic_cast<DataStore<float32>*>(&acc);
  const auto* inMemoryDerivPtr = dynamic_cast<const DataStore<float32>*>(&deriv);
  if(!options.force_buffered && inMemoryAccPtr != nullptr && inMemoryDerivPtr != nullptr)
  {
    nonstd::span<float32> accValues = inMemoryAccPtr->createSpan();
    const nonstd::span<const float32> derivValues = inMemoryDerivPtr->createSpan();
    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, total);
    if(invSpacingSq == 1.0)
    {
      parallelAlgorithm.execute([&](const Range& range) {
        detail::TransformRecursiveGaussianBatch(range.max() - range.min(), shouldCancel, [&](usize localIndex) {
          const usize i = range.min() + localIndex;
          accValues[i] = static_cast<float32>(static_cast<double>(accValues[i]) + static_cast<double>(derivValues[i]));
        });
      });
    }
    else
    {
      parallelAlgorithm.execute([&](const Range& range) {
        detail::TransformRecursiveGaussianBatch(range.max() - range.min(), shouldCancel, [&](usize localIndex) {
          const usize i = range.min() + localIndex;
          accValues[i] = static_cast<float32>(static_cast<double>(accValues[i]) + static_cast<double>(derivValues[i]) * invSpacingSq);
        });
      });
    }
    return {};
  }
  Result<detail::PointwiseBatchPlan> planResult = detail::MakeRecursiveGaussianPostprocessingPlan(
      total, sizeof(float32) * 2, options.target_scratch_bytes,
      {{.store_type = acc.getStoreType(),
        .tuple_shape = acc.getTupleShape(),
        .num_components = acc.getNumberOfComponents(),
        .name = "Laplacian accumulator",
        .access = detail::PointwiseEndpointLayout::Access::Write},
       {.store_type = deriv.getStoreType(), .tuple_shape = deriv.getTupleShape(), .num_components = deriv.getNumberOfComponents(), .name = "Laplacian derivative"}});
  if(planResult.invalid())
  {
    return ConvertResult(std::move(planResult));
  }
  const usize batchValues = planResult.value().batch_values;
  Result<> accumulated = ConvertResult(std::move(planResult));
  std::vector<float32> a(std::min(batchValues, total));
  std::vector<float32> b(std::min(batchValues, total));
  for(usize start = 0; start < total;)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const usize n = std::min(batchValues, total - start);
    AccumulateTransferResult(accumulated, acc.copyIntoBuffer(start, nonstd::span<float32>(a.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, deriv.copyIntoBuffer(start, nonstd::span<float32>(b.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    const bool transformed =
        invSpacingSq == 1.0 ?
            detail::TransformRecursiveGaussianBatch(n, shouldCancel, [&](usize i) { a[i] = static_cast<float32>(static_cast<double>(a[i]) + static_cast<double>(b[i])); }) :
            detail::TransformRecursiveGaussianBatch(n, shouldCancel, [&](usize i) { a[i] = static_cast<float32>(static_cast<double>(a[i]) + static_cast<double>(b[i]) * invSpacingSq); });
    if(!transformed)
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, acc.copyFromBuffer(start, nonstd::span<const float32>(a.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    start += n;
  }
  return accumulated;
}

// @p DstStoreT is generalized so the destination may be either the real output store (AbstractDataStore<float32>, the
// working-data-format 3-D route) or a raw GaussianTemporaryStore<float32> accumulator (the fixed-record-scratch 3-D
// route) -- both expose the bulk-I/O surface TransformTemporaryGaussianIntoStore needs.
template <class DstStoreT>
Result<> SetSquaredOverSpacing(DstStoreT& destination, const detail::GaussianTemporaryStore<float32>& source, double spacing, const std::atomic_bool& shouldCancel)
{
  return detail::TransformTemporaryGaussianIntoStore(destination, source, false, shouldCancel, [spacing](float32, float32 sourceValue) {
    const double derivative = static_cast<double>(sourceValue) / spacing;
    return static_cast<float32>(derivative * derivative);
  });
}

template <class DstStoreT>
Result<> AccumulateSquaredOverSpacing(DstStoreT& destination, const detail::GaussianTemporaryStore<float32>& source, double spacing, const std::atomic_bool& shouldCancel)
{
  return detail::TransformTemporaryGaussianIntoStore(destination, source, true, shouldCancel, [spacing](float32 destinationValue, float32 sourceValue) {
    const double derivative = static_cast<double>(sourceValue) / spacing;
    return static_cast<float32>(static_cast<double>(destinationValue) + derivative * derivative);
  });
}

template <class DstStoreT>
Result<> SetScaledDerivative(DstStoreT& destination, const detail::GaussianTemporaryStore<float32>& source, double invSpacingSq, const std::atomic_bool& shouldCancel)
{
  return detail::TransformTemporaryGaussianIntoStore(destination, source, false, shouldCancel,
                                                     [invSpacingSq](float32, float32 sourceValue) { return static_cast<float32>(static_cast<double>(sourceValue) * invSpacingSq); });
}

template <class DstStoreT>
Result<> AccumulateScaledDerivative(DstStoreT& destination, const detail::GaussianTemporaryStore<float32>& source, double invSpacingSq, const std::atomic_bool& shouldCancel)
{
  return detail::TransformTemporaryGaussianIntoStore(destination, source, true, shouldCancel, [invSpacingSq](float32 destinationValue, float32 sourceValue) {
    return static_cast<float32>(static_cast<double>(destinationValue) + static_cast<double>(sourceValue) * invSpacingSq);
  });
}

// Streams a finished raw GaussianTemporaryStore<float32> accumulator into @p destination with bounded batched
// transfers -- a plain copy, since the raw accumulator already holds the fully-accumulated (and, for
// GradientMagnitudeRecursiveGaussian, square-rooted) float32 values. This is the single point where the 3-D
// fixed-record-scratch route materializes results into the real (possibly deflate-backed) output store.
template <class DstStoreT>
Result<> MaterializeGaussianTemporaryStore(DstStoreT& destination, const detail::GaussianTemporaryStore<float32>& source, const std::atomic_bool& shouldCancel)
{
  return detail::TransformTemporaryGaussianIntoStore(destination, source, false, shouldCancel, [](float32, float32 sourceValue) { return sourceValue; });
}

// store[i] = (float32)std::sqrt((double)store[i]) — GradientMagnitude final step (ITK SqrtImageFilter casts to double).
inline Result<> SqrtStoreInPlace(AbstractDataStore<float32>& store, const std::atomic_bool& shouldCancel, const detail::PointwiseExecutionOptions& options = {})
{
  const usize total = store.getSize();
  if(auto* inMemoryStorePtr = dynamic_cast<DataStore<float32>*>(&store); !options.force_buffered && inMemoryStorePtr != nullptr)
  {
    nonstd::span<float32> values = inMemoryStorePtr->createSpan();
    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, total);
    parallelAlgorithm.execute([&](const Range& range) {
      detail::TransformRecursiveGaussianBatch(range.max() - range.min(), shouldCancel, [&](usize localIndex) {
        const usize i = range.min() + localIndex;
        values[i] = static_cast<float32>(std::sqrt(static_cast<double>(values[i])));
      });
    });
    return {};
  }
  Result<detail::PointwiseBatchPlan> planResult = detail::MakeRecursiveGaussianPostprocessingPlan(total, sizeof(float32), options.target_scratch_bytes,
                                                                                                  {{.store_type = store.getStoreType(),
                                                                                                    .tuple_shape = store.getTupleShape(),
                                                                                                    .num_components = store.getNumberOfComponents(),
                                                                                                    .name = "gradient square-root output",
                                                                                                    .access = detail::PointwiseEndpointLayout::Access::Write}});
  if(planResult.invalid())
  {
    return ConvertResult(std::move(planResult));
  }
  const usize batchValues = planResult.value().batch_values;
  Result<> accumulated = ConvertResult(std::move(planResult));
  std::vector<float32> buf(std::min(batchValues, total));
  for(usize start = 0; start < total;)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const usize n = std::min(batchValues, total - start);
    AccumulateTransferResult(accumulated, store.copyIntoBuffer(start, nonstd::span<float32>(buf.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    if(!detail::TransformRecursiveGaussianBatch(n, shouldCancel, [&](usize i) { buf[i] = static_cast<float32>(std::sqrt(static_cast<double>(buf[i]))); }))
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, store.copyFromBuffer(start, nonstd::span<const float32>(buf.data(), n)));
    if(accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    start += n;
  }
  return accumulated;
}

/**
 * @brief Writes the final float32 working values in the destination type.
 * @tparam T Destination pixel type.
 * @param src Completed Gaussian pass values.
 * @param dst Destination with the same value count as the source.
 * @param shouldCancel Request to stop conversion between batches.
 * @param reportConversion Adds conversion diagnostics to the result on each executed path.
 * @param options Controls the direct or buffered route and the scratch memory budget.
 * @param sourceName Source endpoint for a failed read.
 * @param destinationName Destination endpoint for a failed write.
 * @return Transfer diagnostics and the counts of clipped or rejected conversions. Incomplete counts are marked partial.
 */
template <class T>
Result<> CastFloat32StoreTo(const AbstractDataStore<float32>& src, AbstractDataStore<T>& dst, const std::atomic_bool& shouldCancel, detail::TerminalConversionReporterType& reportConversion,
                            const detail::PointwiseExecutionOptions& options = {}, std::string_view sourceName = "working values", std::string_view destinationName = "destination")
{
  detail::TerminalConversionState conversionState(src.getSize());
  Result<> accumulated;
  const usize total = src.getSize();
  if(dst.getSize() != total)
  {
    return MakeErrorResult(-23608, fmt::format("Recursive Gaussian cast source contains {} values, but its destination contains {} values.", total, dst.getSize()));
  }
  const auto* inMemorySrcPtr = dynamic_cast<const DataStore<float32>*>(&src);
  auto* inMemoryDstPtr = dynamic_cast<DataStore<T>*>(&dst);
  if(!options.force_buffered && inMemorySrcPtr != nullptr && inMemoryDstPtr != nullptr)
  {
    const nonstd::span<const float32> srcValues = inMemorySrcPtr->createSpan();
    nonstd::span<T> dstValues = inMemoryDstPtr->createSpan();
    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, total);
    parallelAlgorithm.execute([&](const Range& range) {
      detail::ConvertResidentTerminalImageBuffer<T>(srcValues.subspan(range.min(), range.max() - range.min()), dstValues.subspan(range.min(), range.max() - range.min()), range.min(), conversionState,
                                                    shouldCancel);
    });
    return reportConversion(conversionState, std::move(accumulated));
  }
  Result<detail::PointwiseBatchPlan> planResult = detail::MakeRecursiveGaussianPostprocessingPlan(
      total, sizeof(float32) + sizeof(T), options.target_scratch_bytes,
      {{src.getStoreType(), src.getTupleShape(), src.getNumberOfComponents(), "smoothing cast input"},
       {dst.getStoreType(), dst.getTupleShape(), dst.getNumberOfComponents(), "smoothing cast output", detail::PointwiseEndpointLayout::Access::Write}});
  if(planResult.invalid())
  {
    return ConvertResult(std::move(planResult));
  }
  const usize batchValues = planResult.value().batch_values;
  AccumulateTransferResult(accumulated, ConvertResult(std::move(planResult)));
  std::vector<float32> s(std::min(batchValues, total));
  std::vector<T> d(std::min(batchValues, total));
  for(usize start = 0; start < total;)
  {
    if(shouldCancel)
    {
      return reportConversion(conversionState, std::move(accumulated));
    }
    const usize n = std::min(batchValues, total - start);
    AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(src.copyIntoBuffer(start, nonstd::span<float32>(s.data(), n)), "read", sourceName));
    if(accumulated.invalid())
    {
      return reportConversion(conversionState, std::move(accumulated));
    }
    if(detail::ConvertTerminalImageBuffer<T>(nonstd::span<const float32>(s.data(), n), nonstd::span<T>(d.data(), n), start, conversionState, shouldCancel))
    {
      AccumulateTransferResult(accumulated, detail::WithRecursiveGaussianContext(dst.copyFromBuffer(start, nonstd::span<const T>(d.data(), n)), "write", destinationName));
      if(accumulated.invalid())
      {
        return reportConversion(conversionState, std::move(accumulated));
      }
    }
    start += n;
  }
  return reportConversion(conversionState, std::move(accumulated));
}

namespace detail
{
/**
 * @brief Reports checked conversions for direct callers of the Gaussian store cast.
 * @tparam T Destination type.
 * @param state Counts of final values inspected by all workers.
 * @param result Completed transfer diagnostics.
 * @return The transfer result with a rejected conversion error or clipping warning when applicable.
 */
template <class T>
Result<> ReportGaussianStoreConversion(const TerminalConversionState& state, Result<> result)
{
  if(state.nonFiniteCount() == 0 && state.clippedCount() == 0)
  {
    return result;
  }
  const auto name = fmt::format("Image conversion (output type '{}')", DataTypeToString(GetDataType<T>()).view());
  return ReportTerminalImageConversion(state, std::move(result), name, k_SmoothingGaussianNonFiniteIntegerOutput, k_SmoothingGaussianClippedIntegerOutput,
                                       "Use floating-point output to retain nonfinite values.", "Check the clipped output before further processing.");
}
} // namespace detail

/**
 * @brief Converts final Float32 working values with the default Gaussian store diagnostics.
 * @tparam T Destination pixel type.
 * @param src Completed Gaussian values.
 * @param dst Destination with the same value count.
 * @param shouldCancel Requests termination between batches.
 * @param options Selects the resident or buffered implementation and scratch budget.
 * @return Transfer and checked conversion diagnostics.
 */
template <class T>
Result<> CastFloat32StoreTo(const AbstractDataStore<float32>& src, AbstractDataStore<T>& dst, const std::atomic_bool& shouldCancel, const detail::PointwiseExecutionOptions& options = {})
{
  return CastFloat32StoreTo<T>(src, dst, shouldCancel, detail::ReportGaussianStoreConversion<T>, options);
}
} // namespace nx::core::image_processing
