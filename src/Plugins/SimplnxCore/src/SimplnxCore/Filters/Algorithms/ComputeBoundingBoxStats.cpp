#include "ComputeBoundingBoxStats.hpp"

#include "ComputeBoundingBoxStatsCommon.hpp"
#include "ComputeBoundingBoxStatsDirect.hpp"
#include "ComputeBoundingBoxStatsScanline.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"

using namespace nx::core;

// -----------------------------------------------------------------------------
void bounding_box_stats::Int64Sum::addSplitValue(int64 value)
{
  // Both the multiple of 2^53 and its signed remainder convert exactly to Float64.
  const int64 remainder = value % k_Scale;
  m_Fallback.add(value - remainder);
  if(remainder != 0)
  {
    m_Fallback.add(remainder);
  }
}

// -----------------------------------------------------------------------------
ComputeBoundingBoxStats::ComputeBoundingBoxStats(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                 ComputeBoundingBoxStatsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> ComputeBoundingBoxStats::operator()()
{
  auto& inputArray = m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->input_path);
  auto& unifiedBounds = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->unified_path);
  if(inputArray.getDataType() == DataType::boolean)
  {
    return MakeErrorResult(-98500, "Boolean arrays cannot be used as inputs to this filter.");
  }

  return DispatchAlgorithm<ComputeBoundingBoxStatsDirect, ComputeBoundingBoxStatsScanline>({&inputArray, &unifiedBounds}, m_DataStructure, m_MessageHandler, m_ShouldCancel, m_InputValues);
}
