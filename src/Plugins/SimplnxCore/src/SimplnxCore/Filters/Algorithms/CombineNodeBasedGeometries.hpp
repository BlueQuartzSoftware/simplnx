#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"

namespace fs = std::filesystem;

namespace nx::core
{

struct SIMPLNXCORE_EXPORT CombineNodeBasedGeometriesInputValues
{
  std::vector<DataPath> input_geometry_paths;
  DataPath output_geometry_path;
};

/**
 * @class
 */
class SIMPLNXCORE_EXPORT CombineNodeBasedGeometries
{
public:
  CombineNodeBasedGeometries(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, CombineNodeBasedGeometriesInputValues* inputValues);
  ~CombineNodeBasedGeometries() noexcept = default;

  CombineNodeBasedGeometries(const CombineNodeBasedGeometries&) = delete;
  CombineNodeBasedGeometries(CombineNodeBasedGeometries&&) noexcept = delete;
  CombineNodeBasedGeometries& operator=(const CombineNodeBasedGeometries&) = delete;
  CombineNodeBasedGeometries& operator=(CombineNodeBasedGeometries&&) noexcept = delete;

  /**
   * @brief Sums the list counts of one element type. A pending input delays only that sum.
   * @return The combined tuple shape or an error if the known subtotal overflows.
   */
  static Result<TupleShapeType> CombinedShape(const std::vector<const IDataArray*>& lists);

  enum class ErrorCodes : int64
  {
    FewerThanTwoPathsChosen = -455,
    ObjectNotAGeometry = -456,
    ObjectNotANodeGeometry = -457,
    NodeGeometryHasNoVertices = -458,
    DifferingGeometryTypes = -459,
    InconsistentGeometryElements = -460,
    InconsistentGeometryElementArrayTypes = -461,
    InconsistentGeometryElementDataTypes = -462,
    InconsistentGeometryElementCompDims = -463,
    NodeGeometryHasNoElements = -464,
    ArrayHasNoDataType = -465
  };

  enum class WarningCodes : int32
  {
    MixedLengthUnits = -466
  };

  Result<> operator()();

  const std::atomic_bool& getCancel();

private:
  DataStructure& m_DataStructure;
  const CombineNodeBasedGeometriesInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};

} // namespace nx::core
