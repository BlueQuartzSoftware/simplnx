#include "WriteVtkRectilinearGridFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/WriteVtkRectilinearGrid.hpp"

#include "simplnx/Common/AtomicFile.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <algorithm>
#include <filesystem>
#include <limits>
namespace fs = std::filesystem;

using namespace nx::core;

namespace
{
constexpr int32 k_AxisDimensionTooLarge = -12075;
constexpr int32 k_PointCountTooLarge = -12076;
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string WriteVtkRectilinearGridFilter::name() const
{
  return FilterTraits<WriteVtkRectilinearGridFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string WriteVtkRectilinearGridFilter::className() const
{
  return FilterTraits<WriteVtkRectilinearGridFilter>::className;
}

//------------------------------------------------------------------------------
Uuid WriteVtkRectilinearGridFilter::uuid() const
{
  return FilterTraits<WriteVtkRectilinearGridFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string WriteVtkRectilinearGridFilter::humanName() const
{
  return "Write Vtk Rectilinear Grid";
}

//------------------------------------------------------------------------------
std::vector<std::string> WriteVtkRectilinearGridFilter::defaultTags() const
{
  return {className(), "IO", "Output", "Write", "Export", "Vtk", "Rectilinear Grid"};
}

//------------------------------------------------------------------------------
Parameters WriteVtkRectilinearGridFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insert(std::make_unique<FileSystemPathParameter>(k_OutputFile_Key, "Output File", "The output vtk file in which the geometry data is written", fs::path("data.vtk"),
                                                          FileSystemPathParameter::ExtensionsType{".vtk"}, FileSystemPathParameter::PathType::OutputFile));
  params.insert(std::make_unique<BoolParameter>(k_WriteBinaryFile_Key, "Write Binary File", "Whether or not to write the vtk file in binary", false));
  params.insert(std::make_unique<GeometrySelectionParameter>(k_ImageGeometryPath_Key, "Image Geometry", "The path to the image geometry in which to write out to the vtk file", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_SelectedDataArrayPaths_Key, "Cell Data Arrays to Write", "The paths to the cell data arrays to write out with the geometry",
                                                               MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray},
                                                               GetAllDataTypes()));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType WriteVtkRectilinearGridFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType WriteVtkRectilinearGridFilter::clone() const
{
  return std::make_unique<WriteVtkRectilinearGridFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult WriteVtkRectilinearGridFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                      const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pImageGeometryPathValue = filterArgs.value<DataPath>(k_ImageGeometryPath_Key);
  auto pSelectedDataArrayPathsValue = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);

  if(pSelectedDataArrayPathsValue.empty())
  {
    return MakePreflightErrorResult(-2070, "No cell data arrays are selected. You must select at least one array.");
  }

  const auto dims = dataStructure.getDataRefAs<ImageGeom>(pImageGeometryPathValue).getDimensions();
  constexpr usize k_MaxAxisPoints = std::min<usize>(std::numeric_limits<int32>::max(), std::numeric_limits<usize>::max() / sizeof(float32));
  constexpr auto k_MaxTotalPoints = std::min<uint64>(std::numeric_limits<usize>::max(), std::numeric_limits<int64>::max());
  uint64 pointCount = 1;
  for(usize axis = 0; axis < 3; ++axis)
  {
    const usize cells = dims[axis];
    if(cells >= k_MaxAxisPoints)
    {
      return MakePreflightErrorResult(k_AxisDimensionTooLarge,
                                      fmt::format("Image Geometry '{}' dimensions ({}) have {} cells along {}. The maximum is {} cells per axis for legacy VTK export. Crop or split the geometry.",
                                                  pImageGeometryPathValue.toString(), string_utilities::FormatDimensions3D(dims), cells, "XYZ"[axis], k_MaxAxisPoints - 1));
    }
    const usize points = cells + 1;
    // VTK counts points with vtkIdType; the writer also needs the product to fit in usize.
    if(pointCount > k_MaxTotalPoints / points)
    {
      return MakePreflightErrorResult(k_PointCountTooLarge, fmt::format("Image Geometry '{}' dimensions ({}) exceed the legacy VTK point count limit of {}. Crop or split the geometry.",
                                                                        pImageGeometryPathValue.toString(), string_utilities::FormatDimensions3D(dims), k_MaxTotalPoints));
    }
    pointCount *= points;
  }

  const usize numCells = dataStructure.getDataRefAs<ImageGeom>(pImageGeometryPathValue).getNumberOfCells();
  for(const auto& arrayPath : pSelectedDataArrayPathsValue)
  {
    const auto& array = dataStructure.getDataRefAs<IDataArray>(arrayPath);
    const usize components = array.getNumberOfComponents();
    if(components < 1 || components > 4)
    {
      return MakePreflightErrorResult(
          -12073, fmt::format("Array '{}' has {} components. Legacy VTK SCALARS requires 1 to 4 components. Select an array with 1 to 4 components.", arrayPath.toString(), components));
    }
  }

  auto tupleValidityCheck = dataStructure.validateNumberOfTuples(pSelectedDataArrayPathsValue);
  if(tupleValidityCheck.invalid())
  {
    return MakePreflightErrorResult(-2071, fmt::format("The following DataArrays all must have equal number of tuples but this was not satisfied.\n{}", tupleValidityCheck.errors().front().message));
  }

  for(const auto& path : pSelectedDataArrayPathsValue)
  {
    const auto numTuples = dataStructure.getDataRefAs<IDataArray>(path).getNumberOfTuples();
    if(numTuples.has_value() && numCells != numTuples->value)
    {
      return MakePreflightErrorResult(
          -2072,
          fmt::format("The selected data arrays do not have the same number of tuples as the number of cells in the selected geometry ({}). Make sure your selected arrays are cell level data arrays",
                      pImageGeometryPathValue.toString()));
    }
  }

  return {};
}

//------------------------------------------------------------------------------
Result<> WriteVtkRectilinearGridFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                    const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto atomicFileResult = AtomicFile::Create(filterArgs.value<FileSystemPathParameter::ValueType>(k_OutputFile_Key));
  if(atomicFileResult.invalid())
  {
    return ConvertResult(std::move(atomicFileResult));
  }
  AtomicFile atomicFile = std::move(atomicFileResult.value());

  WriteVtkRectilinearGridInputValues inputValues;

  inputValues.output_file = atomicFile.tempFilePath();
  inputValues.write_binary_file = filterArgs.value<bool>(k_WriteBinaryFile_Key);
  inputValues.image_geometry_path = filterArgs.value<DataPath>(k_ImageGeometryPath_Key);
  inputValues.selected_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);

  auto result = WriteVtkRectilinearGrid(dataStructure, messageHandler, shouldCancel, &inputValues)();
  if(result.valid())
  {
    if(shouldCancel)
    {
      return MakeErrorResult(-1, "Filter cancelled");
    }
    Result<> commitResult = atomicFile.commit();
    if(commitResult.invalid())
    {
      return commitResult;
    }
  }

  return result;
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_OutputFileKey = "OutputFile";
constexpr StringLiteralType k_WriteBinaryFileKey = "WriteBinaryFile";
constexpr StringLiteralType k_SelectedDataArrayPathsKey = "SelectedDataArrayPaths";
} // namespace simpl
} // namespace

Result<Arguments> WriteVtkRectilinearGridFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = WriteVtkRectilinearGridFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::OutputFileFilterParameterConverter>(args, json, simpl::k_OutputFileKey, k_OutputFile_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_WriteBinaryFileKey, k_WriteBinaryFile_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerFromMultiSelectionFilterParameterConverter>(args, json, simpl::k_SelectedDataArrayPathsKey, k_ImageGeometryPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::MultiDataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedDataArrayPathsKey, k_SelectedDataArrayPaths_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
