#include "ResampleRectGridToImageGeom.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/ParallelTaskAlgorithm.hpp"

using namespace nx::core;

// -----------------------------------------------------------------------------
ResampleRectGridToImageGeom::ResampleRectGridToImageGeom(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                         ResampleRectGridToImageGeomInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& ResampleRectGridToImageGeom::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ResampleRectGridToImageGeom::operator()()
{
  const auto& rectGridGeom = m_DataStructure.getDataRefAs<RectGridGeom>(m_InputValues->rectilinear_grid_path);
  auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
  imageGeom.setUnits(rectGridGeom.getUnits());

  auto originResults = rectGridGeom.getOrigin();
  if(originResults.invalid())
  {
    return MakeErrorResult(-7367, fmt::format("Could not retrieve origin value from input rectilinear grid geometry at path {}", m_InputValues->rectilinear_grid_path.toString()));
  }
  const Float32ArrayType* xGridValuesPtr = rectGridGeom.getXBounds();
  const Float32ArrayType* yGridValuesPtr = rectGridGeom.getYBounds();
  const Float32ArrayType* zGridValuesPtr = rectGridGeom.getZBounds();
  FloatVec3Type origin = rectGridGeom.getOrigin().value();
  const SizeVec3Type rectGridDims = rectGridGeom.getDimensions();
  const SizeVec3Type imageGeomDims = imageGeom.getDimensions();
  const std::vector<float32> max = {xGridValuesPtr->back(), yGridValuesPtr->back(), zGridValuesPtr->back()};
  const std::vector<float32> imageGeomSpacing = {(max[0] - origin[0]) / static_cast<float32>(imageGeomDims[0]), (max[1] - origin[1]) / static_cast<float32>(imageGeomDims[1]),
                                                 (max[2] - origin[2]) / static_cast<float32>(imageGeomDims[2])};

  if(auto result = imageGeom.setSpacing(imageGeomSpacing); result.invalid())
  {
    return result;
  }
  if(auto result = imageGeom.setOrigin(origin); result.invalid())
  {
    return result;
  }

  if(m_ShouldCancel)
  {
    return {};
  }

  // Declared before the task runner so the runner's destructor joins every worker while this holder is still alive.
  copy_from_array::ParallelTaskResult taskResult;
  ParallelTaskAlgorithm taskRunner;
  auto& destCellDataAM = imageGeom.getCellDataRef();

  // copy over/resample the cell data
  for(const auto& srcArrayPath : m_InputValues->selected_data_array_paths)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    const auto& srcArray = m_DataStructure.getDataRefAs<IArray>(srcArrayPath);
    const std::string srcName = srcArray.getName();
    auto& destDataArray = dynamic_cast<IArray&>(destCellDataAM.at(srcName));
    m_MessageHandler.sendInfoMessage(fmt::format("Resample Rect Grid To Image Geom || Copying Data Array {}", srcName));

    copy_from_array::RunParallelMapRectToImage(destDataArray, taskRunner, taskResult, srcArray, origin, imageGeomDims, imageGeomSpacing, rectGridDims, xGridValuesPtr, yGridValuesPtr, zGridValuesPtr);
  }

  taskRunner.wait(); // This will spill over if the number of DataArrays to process does not divide evenly by the number of threads.
  return taskResult.takeResult();
}
