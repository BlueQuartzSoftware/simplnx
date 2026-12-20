#include "AlignSectionsList.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"

using namespace nx::core;

// -----------------------------------------------------------------------------
AlignSectionsList::AlignSectionsList(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, AlignSectionsListInputValues* inputValues)
: AlignSections(dataStructure, shouldCancel, mesgHandler)
, m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------
AlignSectionsList::~AlignSectionsList() noexcept = default;

// -----------------------------------------------------------------------------
Result<> AlignSectionsList::operator()()
{
  if(m_ShouldCancel)
  {
    return {};
  }
  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);

  return execute(imageGeom.getDimensions(), m_InputValues->image_geometry_path);
}

// -----------------------------------------------------------------------------
Result<> AlignSectionsList::findShifts(std::vector<int64>& xShifts, std::vector<int64>& yShifts)
{
  if(m_ShouldCancel)
  {
    return {};
  }
  auto alignSectionsType = m_InputValues->align_sections_type;

  if(alignSectionsType == static_cast<ChoicesParameter::ValueType>(to_underlying(AlignSectionsInputType::RelativeShifts)))
  {
    // Size validated in preflight
    const auto& relativeShiftsStore = m_DataStructure.getDataAs<Int64ArrayType>(m_InputValues->shifts_array_path)->getDataStoreRef();
    auto numTupResult = ResolveTupleCount(relativeShiftsStore.getNumberOfTuples(), "relative shifts");
    if(numTupResult.invalid())
    {
      return ConvertResult(std::move(numTupResult));
    }
    const usize numTup = numTupResult.value();
    for(usize i = 1; i < numTup; i++)
    {
      xShifts[i] = xShifts[i - 1] + relativeShiftsStore[i * 2];
      yShifts[i] = yShifts[i - 1] + relativeShiftsStore[(i * 2) + 1];
    }
  }
  else if(alignSectionsType == static_cast<ChoicesParameter::ValueType>(to_underlying(AlignSectionsInputType::CumulativeShifts)))
  {
    // Size validated in preflight
    const auto& cumulativeShiftsStore = m_DataStructure.getDataAs<Int64ArrayType>(m_InputValues->shifts_array_path)->getDataStoreRef();
    auto numTupResult = ResolveTupleCount(cumulativeShiftsStore.getNumberOfTuples(), "cumulative shifts");
    if(numTupResult.invalid())
    {
      return ConvertResult(std::move(numTupResult));
    }
    const usize numTup = numTupResult.value();
    for(usize i = 1; i < numTup; i++)
    {
      xShifts[i] = cumulativeShiftsStore[i * 2];
      yShifts[i] = cumulativeShiftsStore[(i * 2) + 1];
    }
  }

  return {};
}
