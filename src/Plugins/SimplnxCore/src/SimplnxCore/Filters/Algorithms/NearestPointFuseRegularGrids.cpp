#include "NearestPointFuseRegularGrids.hpp"

#include <algorithm>

#include "NearestPointFuseRegularGridsDirect.hpp"
#include "NearestPointFuseRegularGridsScanline.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"

using namespace nx::core;

NearestPointFuseRegularGrids::NearestPointFuseRegularGrids(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                           NearestPointFuseRegularGridsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& NearestPointFuseRegularGrids::getCancel()
{
  return m_ShouldCancel;
}

Result<> NearestPointFuseRegularGrids::operator()()
{
  auto& refImageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->reference_geometry_path);
  auto& sampleImageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->sampling_geometry_path);
  auto& sampleAM = m_DataStructure.getDataRefAs<AttributeMatrix>(m_InputValues->sampling_cell_attribute_matrix_path);
  Vec3<float32> sampleRes = sampleImageGeom.getSpacing();

  // Coordinate mapping divides by sampling spacing. Reject zero spacing before dispatch.
  bool resHasZero = std::ranges::find(sampleRes, 0.0f) != std::end(sampleRes);
  if(resHasZero)
  {
    return MakeErrorResult(-22400, fmt::format("A component of the resolution for the Image Geometry associated with DataContainer '{}' is 0. This would result in a division by 0 operation",
                                               m_InputValues->sampling_geometry_path.toString()));
  }

  std::vector<const IArray*> targets;
  auto sampleVoxelArrays = sampleAM.findAllChildrenOfType<IArray>();
  for(const auto& array : sampleVoxelArrays)
  {
    // The filter creates matching outputs only for numeric and Boolean DataArrays.
    if(array->getArrayType() != IArray::ArrayType::DataArray)
    {
      continue;
    }
    auto& refAMArray = m_DataStructure.getDataRefAs<IArray>(m_InputValues->reference_cell_attribute_matrix_path.createChildPath(array->getName()));
    targets.push_back(array.get());
    targets.push_back(&refAMArray);
  }
  return DispatchAlgorithm<NearestPointFuseRegularGridsDirect, NearestPointFuseRegularGridsScanline>(AlgorithmArrayTargets(std::move(targets)), m_DataStructure, m_MessageHandler, m_ShouldCancel,
                                                                                                     m_InputValues);
}
