#include <NxPybind/NxPybind.hpp>

#include <pybind11/pybind11.h>

#include <pybind11/functional.h>
#include <pybind11/numpy.h>
#include <pybind11/operators.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include "SimplnxCore/Filters/CreateGeometryFilter.hpp"
#include "SimplnxCore/SimplnxCoreFilterBinding.hpp"
#include "SimplnxCore/SimplnxCorePlugin.hpp"

#include <algorithm>
#include <simplnx/DataStructure/AttributeMatrix.hpp>
#include <simplnx/DataStructure/DataArray.hpp>
#include <simplnx/DataStructure/DataGroup.hpp>
#include <simplnx/DataStructure/DataStore.hpp>
#include <simplnx/DataStructure/DataStructure.hpp>
#include <simplnx/DataStructure/Geometry/EdgeGeom.hpp>
#include <simplnx/DataStructure/Geometry/HexahedralGeom.hpp>
#include <simplnx/DataStructure/Geometry/IGeometry.hpp>
#include <simplnx/DataStructure/Geometry/ImageGeom.hpp>
#include <simplnx/DataStructure/Geometry/QuadGeom.hpp>
#include <simplnx/DataStructure/Geometry/RectGridGeom.hpp>
#include <simplnx/DataStructure/Geometry/TetrahedralGeom.hpp>
#include <simplnx/DataStructure/Geometry/TriangleGeom.hpp>
#include <simplnx/DataStructure/Geometry/VertexGeom.hpp>
#include <simplnx/DataStructure/NeighborList.hpp>
#include <simplnx/DataStructure/StringArray.hpp>
#include <simplnx/Filter/Actions/CopyArrayInstanceAction.hpp>
#include <simplnx/Filter/Actions/CopyDataObjectAction.hpp>
#include <simplnx/Filter/Actions/CreateArrayAction.hpp>
#include <simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp>
#include <simplnx/Filter/Actions/CreateDataGroupAction.hpp>
#include <simplnx/Filter/Actions/CreateGeometry1DAction.hpp>
#include <simplnx/Filter/Actions/CreateGeometry2DAction.hpp>
#include <simplnx/Filter/Actions/CreateGeometry3DAction.hpp>
#include <simplnx/Filter/Actions/CreateImageGeometryAction.hpp>
#include <simplnx/Filter/Actions/CreateNeighborListAction.hpp>
#include <simplnx/Filter/Actions/CreateRectGridGeometryAction.hpp>
#include <simplnx/Filter/Actions/CreateStringArrayAction.hpp>
#include <simplnx/Filter/Actions/CreateVertexGeometryAction.hpp>
#include <simplnx/Filter/Actions/DeleteDataAction.hpp>
#include <simplnx/Filter/Actions/EmptyAction.hpp>
#include <simplnx/Filter/Actions/ImportH5ObjectPathsAction.hpp>
#include <simplnx/Filter/Actions/ImportObjectAction.hpp>
#include <simplnx/Filter/Actions/MoveDataAction.hpp>
#include <simplnx/Filter/Actions/RenameDataAction.hpp>
#include <simplnx/Filter/Actions/UpdateImageGeomAction.hpp>
#include <simplnx/Filter/IFilter.hpp>
#include <simplnx/Filter/IParameter.hpp>
#include <simplnx/Filter/Parameters.hpp>
#include <simplnx/Parameters/ArrayCreationParameter.hpp>
#include <simplnx/Parameters/ArraySelectionParameter.hpp>
#include <simplnx/Parameters/ArrayThresholdsParameter.hpp>
#include <simplnx/Parameters/AttributeMatrixSelectionParameter.hpp>
#include <simplnx/Parameters/BoolParameter.hpp>
#include <simplnx/Parameters/CalculatorParameter.hpp>
#include <simplnx/Parameters/ChoicesParameter.hpp>
#include <simplnx/Parameters/CreateColorMapParameter.hpp>
#include <simplnx/Parameters/CropGeometryParameter.hpp>
#include <simplnx/Parameters/DataGroupCreationParameter.hpp>
#include <simplnx/Parameters/DataGroupSelectionParameter.hpp>
#include <simplnx/Parameters/DataObjectNameParameter.hpp>
#include <simplnx/Parameters/DataPathSelectionParameter.hpp>
#include <simplnx/Parameters/DataStoreFormatParameter.hpp>
#include <simplnx/Parameters/DataTypeParameter.hpp>
#include <simplnx/Parameters/Dream3dImportParameter.hpp>
#include <simplnx/Parameters/DynamicTableParameter.hpp>
#include <simplnx/Parameters/EnsembleInfoParameter.hpp>
#include <simplnx/Parameters/FileSystemPathParameter.hpp>
#include <simplnx/Parameters/GeneratedFileListParameter.hpp>
#include <simplnx/Parameters/GeometrySelectionParameter.hpp>
#include <simplnx/Parameters/MultiArraySelectionParameter.hpp>
#include <simplnx/Parameters/MultiPathSelectionParameter.hpp>
#include <simplnx/Parameters/NeighborListSelectionParameter.hpp>
#include <simplnx/Parameters/NumberParameter.hpp>
#include <simplnx/Parameters/NumericTypeParameter.hpp>
#include <simplnx/Parameters/ReadCSVFileParameter.hpp>
#include <simplnx/Parameters/ReadHDF5DatasetParameter.hpp>
#include <simplnx/Parameters/StringParameter.hpp>
#include <simplnx/Parameters/VectorParameter.hpp>
#include <simplnx/Parameters/util/ReadCSVData.hpp>
#include <simplnx/Pipeline/AbstractPipelineNode.hpp>
#include <simplnx/Pipeline/Pipeline.hpp>
#include <simplnx/Pipeline/PipelineFilter.hpp>
#include <simplnx/Utilities/DataGroupUtilities.hpp>
#include <simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp>

#include <fmt/ranges.h>

#include <string_view>

#include <filesystem>
#include <optional>
#include <utility>

using namespace nx::core;
using namespace nx::core::nx_pybind;

namespace py = pybind11;
namespace fs = std::filesystem;

using namespace pybind11::literals;

template <>
/**
 * @struct fmt::formatter<nx::core::Error>
 * @brief Formats an Error for Python representations and diagnostics.
 */
struct fmt::formatter<nx::core::Error>
{
  /**
   * @brief Accepts the default fmt format specification.
   * @param ctx Format-string parse context.
   * @return Iterator at the start of the unconsumed specification.
   */
  static constexpr format_parse_context::iterator parse(format_parse_context& ctx)
  {
    return ctx.begin();
  }

  /**
   * @brief Writes an Error code and message.
   * @param value Error to format.
   * @param ctx Destination format context.
   * @return Iterator after the formatted text.
   */
  static format_context::iterator format(const nx::core::Error& value, format_context& ctx)
  {
    return fmt::format_to(ctx.out(), "Error(code={}, message='{}')", value.code, value.message);
  }
};

namespace
{
/**
 * @brief Raises a Python-visible exception for an invalid Result so a script never continues after a silently failed
 * storage operation. Every error is reported as "code: message"; an invalid Result that carries no error is reported as an
 * unknown failure instead of being indexed.
 * @param result Result returned by the wrapped simplnx call.
 */
void ThrowIfInvalid(const nx::core::Result<>& result)
{
  if(result.valid())
  {
    return;
  }
  if(result.errors().empty())
  {
    throw std::runtime_error("operation failed without an error message");
  }
  std::string message;
  for(const nx::core::Error& error : result.errors())
  {
    if(!message.empty())
    {
      message += "; ";
    }
    message += fmt::format("{}: {}", error.code, error.message);
  }
  throw std::runtime_error(message);
}

/**
 * @brief Returns the attribute matrix a geometry resize binding must resize together with its shared element list, or raises
 * when the geometry has none, because dereferencing the null pointer would crash the interpreter.
 * @param attributeMatrix Attribute matrix pointer read from the geometry; may be null.
 * @param geometry Geometry named in the exception.
 * @param role Element role named in the exception ("vertex", "edge", "face", "polyhedra").
 */
nx::core::AttributeMatrix& RequireAttributeMatrix(nx::core::AttributeMatrix* attributeMatrix, const nx::core::DataObject& geometry, std::string_view role)
{
  if(attributeMatrix == nullptr)
  {
    throw std::runtime_error(fmt::format("Geometry '{}' has no {} attribute matrix to resize", geometry.getName(), role));
  }
  return *attributeMatrix;
}

std::unique_ptr<MultiArraySelectionParameter> MakePythonMultiArraySelectionParameter(const std::string& name, const std::string& humanName, const std::string& helpText,
                                                                                     const MultiArraySelectionParameter::ValueType& defaultValue,
                                                                                     const MultiArraySelectionParameter::AllowedArrayTypesType& allowedArrayTypes, DataTypeSetType allowedDataTypes,
                                                                                     MultiArraySelectionParameter::AllowedComponentShapesType requiredComps)
{
  using AllowedDataTypesType = MultiArraySelectionParameter::AllowedDataTypesType;
  using ArrayKindType = IArray::ArrayType;
  if(allowedDataTypes.empty())
  {
    if(allowedArrayTypes == MultiArraySelectionParameter::AllowedArrayTypesType{ArrayKindType::StringArray})
    {
      return std::make_unique<MultiArraySelectionParameter>(name, humanName, helpText, defaultValue, allowedArrayTypes, AllowedDataTypesType::StringOnly(), std::move(requiredComps));
    }
    if(allowedArrayTypes.contains(ArrayKindType::DataArray) || allowedArrayTypes.contains(ArrayKindType::NeighborListArray) || allowedArrayTypes.contains(ArrayKindType::Any))
    {
      if(PyErr_WarnEx(
             PyExc_DeprecationWarning,
             "Passing an empty allowed_data_types set to MultiArraySelectionParameter to accept all element types is deprecated. Specify the accepted element types or use get_all_data_types().",
             1) < 0)
      {
        throw py::error_already_set();
      }
      allowedDataTypes = GetAllDataTypes();
    }
  }
  return std::make_unique<MultiArraySelectionParameter>(name, humanName, helpText, defaultValue, allowedArrayTypes, std::move(allowedDataTypes), std::move(requiredComps));
}
} // namespace

template <>
/**
 * @struct fmt::formatter<nx::core::Warning>
 * @brief Formats a Warning for Python representations and diagnostics.
 */
struct fmt::formatter<nx::core::Warning>
{
  /**
   * @brief Accepts the default fmt format specification.
   * @param ctx Format-string parse context.
   * @return Iterator at the start of the unconsumed specification.
   */
  static constexpr format_parse_context::iterator parse(format_parse_context& ctx)
  {
    return ctx.begin();
  }

  /**
   * @brief Writes a Warning code and message.
   * @param value Warning to format.
   * @param ctx Destination format context.
   * @return Iterator after the formatted text.
   */
  static format_context::iterator format(const nx::core::Warning& value, format_context& ctx)
  {
    return fmt::format_to(ctx.out(), "Warning(code={}, message='{}')", value.code, value.message);
  }
};

namespace
{
/**
 * @brief Calls Python equality on two objects.
 * @param lhs Object that supplies `__eq__`.
 * @param rhs Object passed to `lhs.__eq__`.
 * @return The Python result converted to bool.
 */
bool PyIsEqual(py::handle lhs, py::handle rhs)
{
  return (lhs.attr("__eq__")(rhs)).cast<bool>();
}

/**
 * @brief Clones and inserts a linkable parameter into a Parameters collection.
 * @tparam ParameterT Specifies the concrete parameter type.
 * @param self Destination Parameters collection.
 * @param param Parameter to clone.
 */
template <class ParameterT>
void PyInsertLinkableParameter(Parameters& self, const ParameterT& param)
{
  auto clonedParam = std::unique_ptr<ParameterT>(dynamic_cast<ParameterT*>(param.clone().release()));
  self.insertLinkableParameter(std::move(clonedParam));
}

/**
 * @brief Binds one numeric parameter type to Python.
 * @tparam ParameterT Specifies the numeric parameter type.
 * @param scope Python scope that receives the class.
 * @param name Python class name.
 * @return The new pybind11 class object.
 */
template <class ParameterT>
auto BindNumberParameter(py::handle scope, const char* name)
{
  auto numberParameter = py::class_<ParameterT, IParameter>(scope, name);
  numberParameter.def(py::init<const std::string&, const std::string&, const std::string&, typename ParameterT::ValueType>(), "name"_a, "human_name"_a, "help_text"_a, "default_value"_a);
  return numberParameter;
}

/**
 * @brief Binds one vector parameter type to Python.
 * @tparam ParameterT Specifies the vector parameter type.
 * @param scope Python scope that receives the class.
 * @param name Python class name.
 * @return The new pybind11 class object.
 */
template <class ParameterT>
auto BindVectorParameter(py::handle scope, const char* name)
{
  auto vectorParameter = py::class_<ParameterT, IParameter>(scope, name);
  vectorParameter.def(py::init<const std::string&, const std::string&, const std::string&, const typename ParameterT::ValueType&>(), "name"_a, "human_name"_a, "help_text"_a, "default_value"_a);
  vectorParameter.def(py::init<const std::string&, const std::string&, const std::string&, const typename ParameterT::ValueType&, const typename ParameterT::NamesType&>(), "name"_a, "human_name"_a,
                      "help_text"_a, "default_value"_a, "names"_a);
  return vectorParameter;
}

/**
 * @brief Binds a two-component vector value type to Python.
 * @tparam T Specifies the vector element type.
 * @param m Python module that receives the class.
 * @param name Python class name.
 */
template <class T>
void BindVec2(py::module_& m, const char* name)
{
  using VecType = nx::core::Vec2<T>;
  py::class_<VecType>(m, name)
      .def(py::init<>())
      .def(py::init<T, T>())
      .def(py::init([](const py::sequence& s) {
        if(py::len(s) != 2)
        {
          throw py::type_error("Expected length-2 sequence");
        }
        return VecType{s[0].cast<T>(), s[1].cast<T>()};
      }))
      .def_property(
          "min", [](const VecType& v) { return v[0]; }, [](VecType& v, T x) { v[0] = x; })
      .def_property(
          "max", [](const VecType& v) { return v[1]; }, [](VecType& v, T x) { v[1] = x; })
      .def("__getitem__",
           [](const VecType& v, size_t i) {
             if(i >= 2)
             {
               throw py::index_error();
             }
             return v[i];
           })
      .def("__setitem__",
           [](VecType& v, size_t i, T x) {
             if(i >= 2)
             {
               throw py::index_error();
             }
             v[i] = x;
           })
      .def(
          "__iter__", [](const VecType& v) { return py::make_iterator(v.data(), v.data() + 2); }, py::keep_alive<0, 1>())
      .def("__repr__", [](const VecType& v) { return fmt::format("Vec2({}, {})", v[0], v[1]); });

  py::implicitly_convertible<py::sequence, VecType>();
}

/** @brief Python producers pass None for an execution-dependent shape and a sequence for concrete dimensions. */
TupleShapeType ActionTupleShape(const std::optional<ShapeType>& dimensions)
{
  return dimensions.has_value() ? TupleShapeType::FromStorage(*dimensions) : TupleShapeType::ExecutionDependent();
}

/** @brief Preserve Python lists for concrete shapes and expose unresolved metadata as None. */
py::object PythonTupleShape(const TupleShapeType& shape)
{
  if(!shape.dimensions().has_value())
  {
    return py::none();
  }
  return py::cast(shape.requireDimensions());
}

/**
 * @brief Binds an in-memory DataStore type and its NumPy view to Python.
 * @tparam T Specifies the store element type.
 * @param scope Python scope that receives the class.
 * @param name Python class name.
 * @return The new pybind11 class object.
 *
 * The NumPy array keeps the bound DataStore alive while the view exists.
 */
template <class T>
auto BindDataStore(py::handle scope, const char* name)
{
  py::class_<DataStore<T>, AbstractDataStore<T>, std::shared_ptr<DataStore<T>>> dataStore(scope, name);
  dataStore.def(py::init<const ShapeType&, const ShapeType&, std::optional<T>>(), "tuple_shape"_a, "component_shape"_a, "init_value"_a = std::optional<T>{});
  dataStore.def_property_readonly_static("dtype", []([[maybe_unused]] const py::object& self) { return py::dtype::of<T>(); });
  dataStore.def(
      "npview",
      [](DataStore<T>& dataStore_) {
        ShapeType shape = dataStore_.getTupleShape().copyDimensions();
        ShapeType componentShape = dataStore_.getComponentShape();
        shape.insert(shape.end(), componentShape.cbegin(), componentShape.cend());
        return py::array_t<T, py::array::c_style>(shape, dataStore_.data(), py::cast(dataStore_));
      },
      py::return_value_policy::reference_internal);
  dataStore.def("__getitem__", &DataStore<T>::at);
  dataStore.def("__len__", &DataStore<T>::getSize);
  dataStore.def(
      "resize_tuples",
      [](DataStore<T>& dataStore_, const ShapeType& tupleShape) {
        Result<> result = dataStore_.resizeTuples(tupleShape);
        ThrowIfInvalid(result);
      },
      "Resize the tuples with the given shape");
  return dataStore;
}

/**
 * @brief Binds a DataArray type and its in-memory NumPy view to Python.
 * @tparam T Specifies the array element type.
 * @param scope Python scope that receives the class.
 * @param name Python class name.
 * @return The new pybind11 class object.
 * @throws std::bad_cast If the DataArray does not use an in-memory DataStore.
 */
template <class T>
auto BindDataArray(py::handle scope, const char* name)
{
  py::class_<DataArray<T>, IDataArray, std::shared_ptr<DataArray<T>>> dataArray(scope, name);
  dataArray.def_property_readonly_static("dtype", []([[maybe_unused]] const py::object& self) { return py::dtype::of<T>(); });
  dataArray.def(
      "npview",
      [](DataArray<T>& dataArray_) {
        using DataArrayType = DataArray<T>;
        using DataStoreType = DataStore<T>;
        const typename DataArrayType::StoreType& abstractDataStore = dataArray_.getDataStoreRef();
        if(abstractDataStore.getStoreType() == IDataStore::StoreType::Empty)
        {
          throw py::value_error("The array has no materialized values. Execute the producing filter before requesting a NumPy view.");
        }
        const DataStoreType& dataStore = dynamic_cast<const DataStoreType&>(abstractDataStore);
        ShapeType shape = dataStore.getTupleShape().copyDimensions();
        ShapeType componentShape = dataStore.getComponentShape();
        shape.insert(shape.end(), componentShape.cbegin(), componentShape.cend());
        return py::array_t<T, py::array::c_style>(shape, dataStore.data(), py::cast(dataStore));
      },
      py::return_value_policy::reference_internal);
  return dataArray;
}
} // namespace

/**
 * @def SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE
 * @brief Binds an abstract data-store class with shared ownership.
 * @param scope Python scope that receives the class.
 * @param className Concrete abstract-store class.
 * @param pyName Python class name.
 */
#define SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(scope, className, pyName) SIMPLNX_PY_BIND_CLASS_VARIADIC(scope, className, pyName, IDataStore, std::shared_ptr<className>)

namespace
{
/**
 * @brief Binds a NeighborList type to Python.
 * @tparam T Specifies the list element type.
 * @param scope Python scope that receives the class.
 * @param name Python class name.
 * @return The new pybind11 class object.
 */
template <class T>
auto BindNeighborList(py::handle scope, const char* name)
{
  using NeighborListType = NeighborList<T>;

  auto neighborList = py::class_<NeighborListType, INeighborList, std::shared_ptr<NeighborListType>>(scope, name);
  neighborList.def_property_readonly_static("dtype", []([[maybe_unused]] const py::object& self) { return py::dtype::of<T>(); });
  neighborList.def("get_list", &NeighborListType::getList, "grain_id"_a);
  neighborList.def("set_list", py::overload_cast<int32, const typename NeighborListType::VectorType&>(&NeighborListType::setList), "grain_id"_a, "neighbor_list"_a);
  neighborList.def(
      "get_value",
      [](const NeighborListType& self, int32 grainId, int32 index) {
        bool ok = false;
        // NOLINTNEXTLINE(bugprone-signed-char-misuse): int8 is numeric data here, so sign extension is intended.
        int32 value = self.getValue(grainId, index, ok);
        if(!ok)
        {
          throw std::out_of_range(fmt::format("NeighborList.get_value called with grain_id = {} and index = {} which was out of range", grainId, index));
        }
        return value;
      },
      "grain_id"_a, "index"_a);
  neighborList.def("add_entry", &NeighborListType::addEntry, "grain_id"_a, "value"_a);
  neighborList.def("get_list_size", &NeighborListType::getListSize, "grain_id"_a);
  neighborList.def("get_number_of_lists", &NeighborListType::getNumberOfLists);
  return neighborList;
}

/**
 * @brief Binds constructors for one two-dimensional geometry creation action.
 * @tparam GeomT Specifies the concrete action type.
 * @param scope Python scope that receives the class.
 * @param name Python class name.
 * @return The new pybind11 class object.
 */
template <class GeomT>
auto BindCreateGeometry2DAction(py::handle scope, const char* name)
{
  auto createGeometry2DAction = py::class_<GeomT, IDataCreationAction>(scope, name);
  createGeometry2DAction.def(py::init<const DataPath&, size_t, size_t, const std::string&, const std::string&, const std::string&, const std::string&>(), "geometry_path"_a, "num_faces"_a,
                             "num_vertices"_a, "vertex_attribute_matrix_name"_a, "face_attribute_matrix_name"_a, "shared_vertices_name"_a, "shared_faces_name"_a);
  createGeometry2DAction.def(py::init<const DataPath&, const DataPath&, const DataPath&, const std::string&, const std::string&, const ArrayHandlingType&>(), "geometry_path"_a,
                             "input_vertices_array_path"_a, "input_faces_array_path"_a, "vertex_attribute_matrix_name"_a, "face_attribute_matrix_name"_a, "array_type"_a);
  return createGeometry2DAction;
}

/**
 * @brief Binds constructors for one three-dimensional geometry creation action.
 * @tparam GeomT Specifies the concrete action type.
 * @param scope Python scope that receives the class.
 * @param name Python class name.
 * @return The new pybind11 class object.
 */
template <class GeomT>
auto BindCreateGeometry3DAction(py::handle scope, const char* name)
{
  auto createGeometry3DAction = py::class_<GeomT, IDataCreationAction>(scope, name);
  createGeometry3DAction.def(py::init<const DataPath&, size_t, size_t, const std::string&, const std::string&, const std::string&, const std::string&>(), "geometry_path"_a, "num_cells"_a,
                             "num_vertices"_a, "vertex_data_name"_a, "cell_data_name"_a, "shared_vertices_name"_a, "shared_cells_name"_a);
  createGeometry3DAction.def(py::init<const DataPath&, const DataPath&, const DataPath&, const std::string&, const std::string&, const ArrayHandlingType&>(), "geometry_path"_a,
                             "input_vertices_array_path"_a, "input_cell_array_path"_a, "vertex_attribute_matrix_name"_a, "cell_attribute_matrix_name"_a, "array_type"_a);
  return createGeometry3DAction;
}

/**
 * @brief Copies the current errors and warnings from one pipeline filter node.
 * @param filter Pipeline filter node to inspect.
 * @return The filter errors followed by its warnings.
 */
std::pair<std::vector<Error>, std::vector<Warning>> GetPipelineFilterResult(const PipelineFilter& filter)
{
  std::vector<Error> filterErrors = filter.getErrors();
  std::vector<Warning> filterWarnings = filter.getWarnings();
  return {std::move(filterErrors), std::move(filterWarnings)};
}

/**
 * @brief Collects errors and warnings from a pipeline and its nested pipelines.
 * @param pipeline Pipeline to inspect.
 * @return The collected errors followed by the collected warnings.
 *
 * Collection stops after the first node whose fault state contains errors. This
 * order matches pipeline execution and omits nodes that did not run.
 */
std::pair<std::vector<Error>, std::vector<Warning>> GetPipelineResult(const Pipeline& pipeline)
{
  std::vector<Error> errors;
  std::vector<Warning> warnings;
  for(const auto& node : pipeline)
  {
    std::vector<Error> nodeErrors;
    std::vector<Warning> nodeWarnings;
    AbstractPipelineNode::NodeType nodeType = node->getType();
    switch(nodeType)
    {
    case AbstractPipelineNode::NodeType::Pipeline: {
      const auto& subPipeline = dynamic_cast<const Pipeline&>(*node);
      std::tie(nodeErrors, nodeWarnings) = GetPipelineResult(subPipeline);
      break;
    }
    case AbstractPipelineNode::NodeType::Filter: {
      const auto& filter = dynamic_cast<const PipelineFilter&>(*node);
      std::tie(nodeErrors, nodeWarnings) = GetPipelineFilterResult(filter);
      break;
    }
    }
    errors.insert(errors.end(), nodeErrors.begin(), nodeErrors.end());
    warnings.insert(warnings.end(), nodeWarnings.begin(), nodeWarnings.end());
    FaultState faultState = node->getFaultState();
    if(faultState == FaultState::Errors)
    {
      break;
    }
  }

  return {std::move(errors), std::move(warnings)};
}

/**
 * @brief Executes a pipeline and converts node faults to a Result.
 * @param pipeline Pipeline to execute.
 * @param dataStructure DataStructure that the pipeline updates.
 * @return Execution errors and warnings collected from the pipeline nodes.
 */
Result<> ExecutePipeline(Pipeline& pipeline, DataStructure& dataStructure)
{
  bool success = pipeline.execute(dataStructure, false);
  auto&& [errors, warnings] = GetPipelineResult(pipeline);
  Result<> result;
  if(!success)
  {
    result.expected = nonstd::make_unexpected(std::move(errors));
  }
  result.m_warnings = std::move(warnings);
  return result;
}

/**
 * @brief Parses a DataPath for the Python constructor binding.
 * @param path DataPath text.
 * @return The parsed DataPath.
 * @throws std::bad_optional_access If the path cannot be parsed.
 */
nx::core::DataPath CreateDataPath(std::string_view path)
{
  if(auto result = DataPath::FromString(path); result.has_value())
  {
    return std::move(*result);
  }
  throw std::bad_optional_access{};
}
} // namespace

/**
 * @class ManualImportFinder
 * @brief Maps module names to Python files or package directories for manual imports.
 *
 * Each path stem must be unique, and each stored path can identify only one
 * module. The finder returns importlib specifications without importing modules.
 */
class ManualImportFinder
{
public:
  /**
   * @brief Adds a module path if its path and derived module name are unique.
   * @param path Python file or package directory path.
   * @return True if the finder inserted the path.
   */
  bool insert(const fs::path& path)
  {
    if(containsPath(path))
    {
      return false;
    }
    std::string modName = GetModuleNameFromPath(path);
    if(containsModule(modName))
    {
      return false;
    }
    m_ModuleToPathMap.insert({modName, path});
    m_PathToModuleMap.insert({path, modName});
    return true;
  }

  /**
   * @brief Removes the entry for a path.
   * @param path Stored path to remove.
   */
  void removePath(const fs::path& path)
  {
    if(!containsPath(path))
    {
      return;
    }
    std::string modName = GetModuleNameFromPath(path);
    m_ModuleToPathMap.erase(modName);
    m_PathToModuleMap.erase(path);
  }

  /**
   * @brief Removes the entry for a module name.
   * @param modName Stored module name to remove.
   */
  void removeModule(const std::string& modName)
  {
    if(!containsModule(modName))
    {
      return;
    }
    fs::path modPath = m_ModuleToPathMap.at(modName);
    m_ModuleToPathMap.erase(modName);
    m_PathToModuleMap.erase(modPath);
  }

  /**
   * @brief Removes all module-to-path mappings.
   */
  void clear()
  {
    m_ModuleToPathMap.clear();
    m_PathToModuleMap.clear();
  }

  /**
   * @brief Tests whether a path has a registered module.
   * @param path Path to find.
   * @return True if the path is registered.
   */
  bool containsPath(const fs::path& path) const
  {
    return m_PathToModuleMap.contains(path);
  }

  /**
   * @brief Tests whether a module name has a registered path.
   * @param modName Module name to find.
   * @return True if the module is registered.
   */
  bool containsModule(const std::string& modName) const
  {
    return m_ModuleToPathMap.contains(modName);
  }

  /**
   * @brief Creates an importlib specification for a registered module.
   * @param fullname Registered module name.
   * @param path Unused Python finder path argument.
   * @param target Unused Python reload target argument.
   * @return An importlib specification, or Python None when fullname is not registered.
   */
  py::object findSpec(const std::string& fullname, const py::object& /*path*/, const py::object& /*target*/) const
  {
    if(!containsModule(fullname))
    {
      return py::none();
    }

    fs::path modPath = m_ModuleToPathMap.at(fullname);

    bool isPackage = modPath.extension() != ".py";

    auto importLibUtil = py::module_::import("importlib.util");
    fs::path initPyPath = isPackage ? modPath / "__init__.py" : modPath;
    py::object submoduleSearchLocations = isPackage ? py::list() : py::object(py::none());
    auto spec = importLibUtil.attr("spec_from_file_location")(fullname, initPyPath, py::arg("submodule_search_locations") = submoduleSearchLocations);
    return spec;
  }

private:
  static std::string GetModuleNameFromPath(const fs::path& path)
  {
    return path.stem().string();
  }

  std::map<std::string, fs::path> m_ModuleToPathMap;
  std::map<fs::path, std::string> m_PathToModuleMap;
};

PYBIND11_MODULE(simplnx, mod)
{
  auto* internalsPtr = new Internals();

  const auto* corePluginPtr = internalsPtr->addPlugin<SimplnxCorePlugin>();

  py::set_shared_data(Internals::k_Key, internalsPtr);

  // This is required until the pybind11_json library is added which adds the appropriate type casters
  //  auto json = py::class_<nlohmann::json>(mod, "Json");
  //  json.def(py::init<>([](std::string_view text) { return nlohmann::json::parse(text); }), "text"_a);
  //  json.def("__str__", [](nlohmann::json& self) { return self.dump(); });

  py::class_<Error> error(mod, "Error");
  error.def(py::init<>());
  error.def(py::init<int32, std::string>());
  error.def_readwrite("code", &Error::code);
  error.def_readwrite("message", &Error::message);
  error.def("__repr__", [](const Error& self) { return fmt::format("<simplnx.Error(code={}, message='{}')>", self.code, self.message); });
  error.def("__str__", [](const Error& self) { return fmt::format("<simplnx.Error(code={}, message='{}')>", self.code, self.message); });

  py::class_<Warning> warning(mod, "Warning");
  warning.def(py::init<>());
  warning.def(py::init<int32, std::string>());
  warning.def_readwrite("code", &Warning::code);
  warning.def_readwrite("message", &Warning::message);
  warning.def("__repr__", [](const Warning& self) { return fmt::format("<simplnx.Warning(code={}, message='{}')>", self.code, self.message); });
  warning.def("__str__", [](const Warning& self) { return fmt::format("<simplnx.Warning(code={}, message='{}')>", self.code, self.message); });

  py::class_<Result<>> result(mod, "Result");
  result.def(py::init<>([](std::optional<std::vector<Error>> errors, std::optional<std::vector<Warning>> warnings) {
               Result<> pyResult;
               if(errors.has_value())
               {
                 pyResult.expected = nonstd::make_unexpected(std::move(*errors));
               }
               if(warnings.has_value())
               {
                 pyResult.warnings() = std::move(*warnings);
               }
               return pyResult;
             }),
             "errors"_a = py::none(), "warnings"_a = py::none());
  result.def_property_readonly("errors", [](Result<>& self) {
    if(self.valid())
    {
      return std::vector<Error>{};
    }
    return self.errors();
  });
  result.def_property_readonly("warnings", [](Result<>& self) { return self.warnings(); });
  result.def("__repr__", [](const Result<>& self) {
    std::vector<Error> errors;
    if(self.invalid())
    {
      errors = self.errors();
    }
    return fmt::format("<simplnx.Result(errors={}, warnings={})>", errors, self.warnings());
  });
  result.def("valid", &Result<>::valid);
  result.def("invalid", &Result<>::invalid);

  BindVec2<int32>(mod, "IntVec2");
  BindVec2<float32>(mod, "FloatVec2");
  BindVec2<usize>(mod, "SizeVec2");

  py::enum_<NumericType> numericType(mod, "NumericType");
  numericType.value("int8", NumericType::int8);
  numericType.value("uint8", NumericType::uint8);
  numericType.value("int16", NumericType::int16);
  numericType.value("uint16", NumericType::uint16);
  numericType.value("int32", NumericType::int32);
  numericType.value("uint32", NumericType::uint32);
  numericType.value("int64", NumericType::int64);
  numericType.value("uint64", NumericType::uint64);
  numericType.value("float32", NumericType::float32);
  numericType.value("float64", NumericType::float64);

  py::enum_<DataType> dataType(mod, "DataType");
  dataType.value("int8", DataType::int8);
  dataType.value("uint8", DataType::uint8);
  dataType.value("int16", DataType::int16);
  dataType.value("uint16", DataType::uint16);
  dataType.value("int32", DataType::int32);
  dataType.value("uint32", DataType::uint32);
  dataType.value("int64", DataType::int64);
  dataType.value("uint64", DataType::uint64);
  dataType.value("float32", DataType::float32);
  dataType.value("float64", DataType::float64);
  dataType.value("boolean", DataType::boolean);

  py::enum_<CSVType> csvType(mod, "CSVType");
  csvType.value("int8", CSVType::int8);
  csvType.value("uint8", CSVType::uint8);
  csvType.value("int16", CSVType::int16);
  csvType.value("uint16", CSVType::uint16);
  csvType.value("int32", CSVType::int32);
  csvType.value("uint32", CSVType::uint32);
  csvType.value("int64", CSVType::int64);
  csvType.value("uint64", CSVType::uint64);
  csvType.value("float32", CSVType::float32);
  csvType.value("float64", CSVType::float64);
  csvType.value("boolean", CSVType::boolean);
  csvType.value("string", CSVType::string);

  mod.def(
      "convert_np_dtype_to_datatype",
      [](const py::dtype& dtype) {
        if(PyIsEqual(dtype, py::dtype::of<int8>()))
        {
          return DataType::int8;
        }
        if(PyIsEqual(dtype, py::dtype::of<uint8>()))
        {
          return DataType::uint8;
        }
        if(PyIsEqual(dtype, py::dtype::of<int16>()))
        {
          return DataType::int16;
        }
        if(PyIsEqual(dtype, py::dtype::of<uint16>()))
        {
          return DataType::uint16;
        }
        if(PyIsEqual(dtype, py::dtype::of<int32>()))
        {
          return DataType::int32;
        }
        if(PyIsEqual(dtype, py::dtype::of<uint32>()))
        {
          return DataType::uint32;
        }
        if(PyIsEqual(dtype, py::dtype::of<int64>()))
        {
          return DataType::int64;
        }
        if(PyIsEqual(dtype, py::dtype::of<uint64>()))
        {
          return DataType::uint64;
        }
        if(PyIsEqual(dtype, py::dtype::of<float32>()))
        {
          return DataType::float32;
        }
        if(PyIsEqual(dtype, py::dtype::of<float64>()))
        {
          return DataType::float64;
        }
        if(PyIsEqual(dtype, py::dtype::of<bool>()))
        {
          return DataType::boolean;
        }

        std::string dtypeStr = py::str(static_cast<py::object>(dtype));
        throw std::invalid_argument(fmt::format("Unable to convert dtype to DataType: Unsupported dtype '{}'.", dtypeStr));
      },
      "Convert numpy dtype to simplnx DataType", "dtype"_a);

  mod.def(
      "convert_np_dtype_to_numeric_type",
      [](const py::dtype& dtype) {
        if(PyIsEqual(dtype, py::dtype::of<int8>()))
        {
          return NumericType::int8;
        }
        if(PyIsEqual(dtype, py::dtype::of<uint8>()))
        {
          return NumericType::uint8;
        }
        if(PyIsEqual(dtype, py::dtype::of<int16>()))
        {
          return NumericType::int16;
        }
        if(PyIsEqual(dtype, py::dtype::of<uint16>()))
        {
          return NumericType::uint16;
        }
        if(PyIsEqual(dtype, py::dtype::of<int32>()))
        {
          return NumericType::int32;
        }
        if(PyIsEqual(dtype, py::dtype::of<uint32>()))
        {
          return NumericType::uint32;
        }
        if(PyIsEqual(dtype, py::dtype::of<int64>()))
        {
          return NumericType::int64;
        }
        if(PyIsEqual(dtype, py::dtype::of<uint64>()))
        {
          return NumericType::uint64;
        }
        if(PyIsEqual(dtype, py::dtype::of<float32>()))
        {
          return NumericType::float32;
        }
        if(PyIsEqual(dtype, py::dtype::of<float64>()))
        {
          return NumericType::float64;
        }

        std::string dtypeStr = py::str(static_cast<py::object>(dtype));
        throw std::invalid_argument(fmt::format("Unable to convert dtype to NumericType: Unsupported dtype '{}'.", dtypeStr));
      },
      "Convert numpy dtype to simplnx NumericType", "dtype"_a);

  py::enum_<ArrayHandlingType> arrayHandlingType(mod, "ArrayHandlingType");
  arrayHandlingType.value("Copy", ArrayHandlingType::Copy);
  arrayHandlingType.value("Move", ArrayHandlingType::Move);

  py::class_<Uuid> uuid(mod, "Uuid");
  uuid.def(py::init<>());
  uuid.def(py::init([](std::string_view text) {
    std::optional<Uuid> parsedUuid = Uuid::FromString(text);
    if(!parsedUuid.has_value())
    {
      throw std::invalid_argument(fmt::format("Invalid uuid string '{}'", text));
    }
    return *parsedUuid;
  }));
  uuid.def("__str__", &Uuid::str);
  uuid.def("__repr__", [](const Uuid& self) { return fmt::format("<simplnx.Uuid('{}')>", self.str()); });
  uuid.def("__getitem__", [](const Uuid& self, usize i) { return static_cast<uint8>(self.data.at(i)); });
  uuid.def("__setitem__", [](Uuid& self, usize i, uint8 value) { self.data.at(i) = std::byte{value}; });
  uuid.def("__len__", [](const Uuid& self) { return self.data.size(); });
  // pybind11 binds an operator by writing it on py::self placeholders.
  uuid.def(py::self == py::self); // NOLINT(misc-redundant-expression)
  uuid.def(py::self != py::self); // NOLINT(misc-redundant-expression)
  uuid.def(py::hash(py::self));
  uuid.def_property_readonly("bytes", [](const Uuid& self) { return py::bytes(reinterpret_cast<const char*>(self.data.data()), self.data.size()); });

  py::class_<AtomicBoolProxy, std::shared_ptr<AtomicBoolProxy>> atomicBool(mod, "AtomicBoolProxy");
  atomicBool.def("__bool__", [](const AtomicBoolProxy& self) { return self.get()->load(); });

  py::class_<DataPath> dataPath(mod, "DataPath");
  dataPath.def(py::init<>());
  dataPath.def(py::init<std::vector<std::string>>());
  dataPath.def(py::init<>(&CreateDataPath));
  dataPath.def("__getitem__", [](const DataPath& self, usize index) { return self[index]; });
  dataPath.def("__repr__", [](const DataPath& self) { return fmt::format("DataPath('{}')", self.toString("/")); });
  dataPath.def("__str__", [](const DataPath& self) { return fmt::format("{}", self.toString("/")); });
  dataPath.def("__len__", [](const DataPath& self) { return self.getLength(); });
  dataPath.def("to_string", [](const DataPath& self, const std::string& delimiter) { return self.toString(delimiter); });
  dataPath.def("create_child_path", [](const DataPath& self, const std::string& name) { return self.createChildPath(name); });
  // These bindings expose Python pathlib-style operations for DataPath.
  dataPath.def("parts", [](const DataPath& self) { return self.getPathVector(); });
  dataPath.def("parent", [](const DataPath& self) { return self.getParent(); });
  dataPath.def("name", [](const DataPath& self) { return self.getTargetName(); });
  dataPath.def("with_name", [](const DataPath& self, const std::string& name) {
    auto pathVector = self.getPathVector();
    if(pathVector.empty())
    {
      return DataPath(std::vector<std::string>{name});
    }
    pathVector.back() = name;
    return DataPath(pathVector);
  });

  py::class_<AbstractPipelineNode, std::shared_ptr<AbstractPipelineNode>> abstractPipelineNode(mod, "AbstractPipelineNode");
  abstractPipelineNode.def("to_json_str", [](const AbstractPipelineNode& self) { return self.toJson().dump(); });
  py::class_<PipelineFilter, AbstractPipelineNode, std::shared_ptr<PipelineFilter>> pipelineFilter(mod, "PipelineFilter");

  py::class_<IParameter> parameter(mod, "IParameter");
  parameter.def_property_readonly("uuid", [](const IParameter& self) { return self.uuid(); });

  py::enum_<IParameter::Type> parameterType(parameter, "Type");
  parameterType.value("Value", IParameter::Type::Value);
  parameterType.value("Data", IParameter::Type::Data);

  parameter.def_property_readonly("name", &IParameter::name);
  parameter.def_property_readonly("uuid", &IParameter::uuid);
  parameter.def_property_readonly("human_name", &IParameter::humanName);
  parameter.def_property_readonly("help_text", &IParameter::helpText);
  parameter.def_property_readonly("type", &IParameter::type);
  parameter.def_property_readonly("version", &IParameter::getVersion);

  py::class_<Parameters> parameters(mod, "Parameters");
  parameters.def("__len__", [](const Parameters& self) { return self.size(); });
  parameters.def("__getitem__", [](const Parameters& self, std::string_view key) { return self.at(key); });
  parameters.def("__iter__", [](Parameters& self) { return py::make_iterator(self.begin(), self.end()); });

  py::class_<Parameters::Separator> separator(parameters, "Separator");
  separator.def(py::init<>());
  separator.def(py::init<std::string>(), "name"_a);
  separator.def_readwrite("name", &Parameters::Separator::name);

  parameters.def(py::init<>());
  parameters.def("insert", [](Parameters& self, const IParameter& param) { self.insert(param.clone()); });
  parameters.def("insert", py::overload_cast<Parameters::Separator>(&Parameters::insert));
  parameters.def("insert_linkable_parameter", &PyInsertLinkableParameter<BoolParameter>);
  parameters.def("insert_linkable_parameter", &PyInsertLinkableParameter<ChoicesParameter>);
  parameters.def("link_parameters",
                 [](Parameters& self, std::string groupKey, const std::string& childKey, BoolParameter::ValueType value) { self.linkParameters(std::move(groupKey), childKey, value); });
  parameters.def("link_parameters",
                 [](Parameters& self, std::string groupKey, const std::string& childKey, ChoicesParameter::ValueType value) { self.linkParameters(std::move(groupKey), childKey, value); });
  parameters.def("__getitem__", [](Parameters& self, std::string_view key) { return self.at(key).get(); }, py::return_value_policy::reference_internal);

  py::class_<IArrayThreshold, std::shared_ptr<IArrayThreshold>> iArrayThreshold(mod, "IArrayThreshold");

  py::enum_<IArrayThreshold::UnionOperator> unionOperator(iArrayThreshold, "UnionOperator");
  unionOperator.value("And", IArrayThreshold::UnionOperator::And);
  unionOperator.value("Or", IArrayThreshold::UnionOperator::Or);

  iArrayThreshold.def_property("inverted", &IArrayThreshold::isInverted, &IArrayThreshold::setInverted);
  iArrayThreshold.def_property("union_op", &IArrayThreshold::getUnionOperator, &IArrayThreshold::setUnionOperator);
  iArrayThreshold.def("get_required_paths", &IArrayThreshold::getRequiredPaths);

  py::class_<ArrayThreshold, IArrayThreshold, std::shared_ptr<ArrayThreshold>> arrayThreshold(mod, "ArrayThreshold");

  py::enum_<ArrayThreshold::ComparisonType> comparisonType(arrayThreshold, "ComparisonType");
  comparisonType.value("GreaterThan", ArrayThreshold::ComparisonType::GreaterThan);
  comparisonType.value("LessThan", ArrayThreshold::ComparisonType::LessThan);
  comparisonType.value("Equal", ArrayThreshold::ComparisonType::Operator_Equal);
  comparisonType.value("NotEqual", ArrayThreshold::ComparisonType::Operator_NotEqual);

  arrayThreshold.def(py::init<>());
  arrayThreshold.def_property("array_path", &ArrayThreshold::getArrayPath, &ArrayThreshold::setArrayPath);
  arrayThreshold.def_property("value", &ArrayThreshold::getComparisonValue, &ArrayThreshold::setComparisonValue);
  arrayThreshold.def_property("comparison", &ArrayThreshold::getComparisonType, &ArrayThreshold::setComparisonType);
  arrayThreshold.def_property("component_index", &ArrayThreshold::getComponentIndex, &ArrayThreshold::setComponentIndex);

  py::class_<ArrayThresholdSet, IArrayThreshold, std::shared_ptr<ArrayThresholdSet>> arrayThresholdSet(mod, "ArrayThresholdSet");
  arrayThresholdSet.def(py::init<>());
  arrayThresholdSet.def_property("thresholds", &ArrayThresholdSet::getArrayThresholds, &ArrayThresholdSet::setArrayThresholds);
  arrayThresholdSet.def("__repr__", [](const ArrayThresholdSet& /*self*/) { return "ArrayThresholdSet()"; });

  py::class_<ReadCSVData> readCSVData(mod, "ReadCSVDataParameter");

  py::enum_<ReadCSVData::HeaderMode> csvHeaderMode(readCSVData, "HeaderMode");
  csvHeaderMode.value("Line", ReadCSVData::HeaderMode::LINE);
  csvHeaderMode.value("Custom", ReadCSVData::HeaderMode::CUSTOM);

  readCSVData.def(py::init<>());
  readCSVData.def_readwrite("input_file_path", &ReadCSVData::input_file_path);
  readCSVData.def_readwrite("custom_headers", &ReadCSVData::custom_headers);
  readCSVData.def_readwrite("start_import_row", &ReadCSVData::start_import_row);
  readCSVData.def_readwrite("column_data_types", &ReadCSVData::data_types);
  readCSVData.def_readwrite("skipped_array_mask", &ReadCSVData::skipped_array_mask);
  readCSVData.def_readwrite("headers_line", &ReadCSVData::headers_line);
  readCSVData.def_readwrite("header_mode", &ReadCSVData::header_mode);
  readCSVData.def_readwrite("tuple_dims", &ReadCSVData::tuple_dims);
  readCSVData.def_readwrite("delimiters", &ReadCSVData::delimiters);
  readCSVData.def_readwrite("consecutive_delimiters", &ReadCSVData::consecutive_delimiters);
  readCSVData.def("__repr__", [](const ReadCSVData& /*self*/) { return "ReadCSVDataParameter()"; });

  py::class_<AbstractPlugin, std::shared_ptr<AbstractPlugin>> abstractPlugin(mod, "AbstractPlugin");
  py::class_<PythonPlugin, AbstractPlugin, std::shared_ptr<PythonPlugin>> pythonPlugin(mod, "PythonPlugin");

  py::class_<IDataStore, std::shared_ptr<IDataStore>> iDataStore(mod, "IDataStore");
  iDataStore.def_property_readonly("data_type", &IDataStore::getDataType);
  iDataStore.def_property_readonly("tdims", [](const IDataStore& self) { return PythonTupleShape(self.getTupleShape()); });
  iDataStore.def_property_readonly("cdims", &IDataStore::getComponentShape);

  auto abstractDataStoreInt8 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, Int8AbstractDataStoreType, "Int8AbstractDataStore");
  auto abstractDataStoreUInt8 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, UInt8AbstractDataStoreType, "UInt8AbstractDataStore");
  auto abstractDataStoreInt16 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, Int16AbstractDataStoreType, "Int16AbstractDataStore");
  auto abstractDataStoreUInt16 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, UInt16AbstractDataStoreType, "UInt16AbstractDataStore");
  auto abstractDataStoreInt32 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, Int32AbstractDataStoreType, "Int32AbstractDataStore");
  auto abstractDataStoreUInt32 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, UInt32AbstractDataStoreType, "UInt32AbstractDataStore");
  auto abstractDataStoreInt64 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, Int64AbstractDataStoreType, "Int64AbstractDataStore");
  auto abstractDataStoreUInt64 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, UInt64AbstractDataStoreType, "UInt64AbstractDataStore");
  auto abstractDataStoreFloat32 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, Float32AbstractDataStoreType, "Float32AbstractDataStore");
  auto abstractDataStoreFloat64 = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, Float64AbstractDataStoreType, "Float64AbstractDataStore");
  auto abstractDataStoreBool = SIMPLNX_PY_BIND_ABSTRACT_DATA_STORE(mod, BoolAbstractDataStoreType, "BoolAbstractDataStore");

  auto dataStoreInt8 = BindDataStore<Int8DataStoreType::value_type>(mod, "Int8DataStore");
  auto dataStoreUInt8 = BindDataStore<UInt8DataStoreType::value_type>(mod, "UInt8DataStore");
  auto dataStoreInt16 = BindDataStore<Int16DataStoreType::value_type>(mod, "Int16DataStore");
  auto dataStoreUInt16 = BindDataStore<UInt16DataStoreType::value_type>(mod, "UInt16DataStore");
  auto dataStoreInt32 = BindDataStore<Int32DataStoreType::value_type>(mod, "Int32DataStore");
  auto dataStoreUInt32 = BindDataStore<UInt32DataStoreType::value_type>(mod, "UInt32DataStore");
  auto dataStoreInt64 = BindDataStore<Int64DataStoreType::value_type>(mod, "Int64DataStore");
  auto dataStoreUInt64 = BindDataStore<UInt64DataStoreType::value_type>(mod, "UInt64DataStore");
  auto dataStoreFloat32 = BindDataStore<Float32DataStoreType::value_type>(mod, "Float32DataStore");
  auto dataStoreFloat64 = BindDataStore<Float64DataStoreType::value_type>(mod, "Float64DataStore");
  auto dataStoreBool = BindDataStore<BoolDataStoreType::value_type>(mod, "BoolDataStore");

  py::class_<DataStructure> dataStructure(mod, "DataStructure");
  py::class_<DataObject, std::shared_ptr<DataObject>> dataObject(mod, "DataObject");

  dataObject.def_property_readonly("id", &DataObject::getId);
  dataObject.def_property_readonly("name", &DataObject::getName);
  dataObject.def_property_readonly("type", &DataObject::getDataObjectType);

  dataStructure.def(py::init<>());
  dataStructure.def("__getitem__", py::overload_cast<const DataPath&>(&DataStructure::getSharedData));
  dataStructure.def("__getitem__", [](DataStructure& self, const std::string& path) {
    auto pathConversionResult = DataPath::FromString(path);
    if(!pathConversionResult)
    {
      return std::shared_ptr<DataObject>(nullptr);
    }
    return self.getSharedData(pathConversionResult.value());
  });
  dataStructure.def_property_readonly("size", &DataStructure::getSize);
  dataStructure.def("__len__", &DataStructure::getSize);
  dataStructure.def("remove", py::overload_cast<const DataPath&>(&DataStructure::removeData));
  dataStructure.def("remove", [](DataStructure& self, const std::string& path) {
    auto pathConversionResult = DataPath::FromString(path);
    if(!pathConversionResult)
    {
      return false;
    }
    return self.removeData(pathConversionResult.value());
  });

  dataStructure.def(
      "exists",
      [](const DataStructure& self, std::string_view path) {
        auto convertedPath = DataPath::FromString(path);
        if(!convertedPath)
        {
          return false;
        }
        return self.containsData(convertedPath.value());
      },
      "Returns true if there is a DataStructure object at the given path", "path"_a);
  dataStructure.def("exists", py::overload_cast<const DataPath&>(&DataStructure::containsData, py::const_), "Returns true if there is a DataStructure object at the given path", "path"_a);
  dataStructure.def("__contains__", py::overload_cast<const DataPath&>(&DataStructure::containsData, py::const_), "Returns true if there is a DataStructure object at the given path", "path"_a);
  dataStructure.def("hierarchy_to_str", [](DataStructure& self) {
    std::stringstream ss;
    self.exportHierarchyAsText(ss);
    return ss.str();
  });
  dataStructure.def(
      "hierarchy_to_graphviz",
      [](DataStructure& self) {
        std::stringstream ss;
        self.exportHierarchyAsGraphViz(ss);
        return ss.str();
      },
      "Returns the DataStructure hierarchy expressed in the 'dot' language. Use a GraphViz package to render.");
  dataStructure.def("get_children", [](DataStructure& self, nx::core::DataPath& parentPath) {
    if(parentPath.empty())
    {
      std::vector<DataPath> outputPaths;
      for(const auto* objectPtr : self.getTopLevelData())
      {
        if(objectPtr != nullptr)
        {
          auto topLevelPath = DataPath::FromString(objectPtr->getDataPaths()[0].getTargetName()).value();
          outputPaths.push_back(topLevelPath);
        }
      }
      return outputPaths;
    }

    auto childPathsResult = nx::core::GetAllChildDataPaths(self, parentPath);
    if(childPathsResult)
    {
      return childPathsResult.value();
    }
    return std::vector<DataPath>{};
  });
  dataStructure.def("get_children", [](DataStructure& self, const std::string& parentPath) {
    if(parentPath.empty())
    {
      std::vector<DataPath> outputPaths;
      for(const auto* objectPtr : self.getTopLevelData())
      {
        auto topLevelPath = DataPath::FromString(objectPtr->getDataPaths()[0].getTargetName()).value();
        outputPaths.push_back(topLevelPath);
      }
      return outputPaths;
    }

    auto pathConversionResult = DataPath::FromString(parentPath);
    if(!pathConversionResult)
    {
      return std::vector<DataPath>{};
    }

    auto childPathsResult = nx::core::GetAllChildDataPaths(self, pathConversionResult.value());
    if(childPathsResult)
    {
      return childPathsResult.value();
    }
    return std::vector<DataPath>{};
  });

  auto dataObjectType = py::enum_<DataObject::Type>(dataObject, "DataObjectType");
  dataObjectType.value("DataObject", DataObject::Type::DataObject);
  dataObjectType.value("DynamicListArray", DataObject::Type::DynamicListArray);
  dataObjectType.value("ScalarData", DataObject::Type::ScalarData);
  dataObjectType.value("BaseGroup", DataObject::Type::BaseGroup);
  dataObjectType.value("AttributeMatrix", DataObject::Type::AttributeMatrix);
  dataObjectType.value("DataGroup", DataObject::Type::DataGroup);
  dataObjectType.value("IDataArray", DataObject::Type::IDataArray);
  dataObjectType.value("DataArray", DataObject::Type::DataArray);
  dataObjectType.value("IGeometry", DataObject::Type::IGeometry);
  dataObjectType.value("IGridGeometry", DataObject::Type::IGridGeometry);
  dataObjectType.value("RectGridGeom", DataObject::Type::RectGridGeom);
  dataObjectType.value("ImageGeom", DataObject::Type::ImageGeom);
  dataObjectType.value("INodeGeometry0D", DataObject::Type::INodeGeometry0D);
  dataObjectType.value("VertexGeom", DataObject::Type::VertexGeom);
  dataObjectType.value("INodeGeometry1D", DataObject::Type::INodeGeometry1D);
  dataObjectType.value("EdgeGeom", DataObject::Type::EdgeGeom);
  dataObjectType.value("INodeGeometry2D", DataObject::Type::INodeGeometry2D);
  dataObjectType.value("QuadGeom", DataObject::Type::QuadGeom);
  dataObjectType.value("TriangleGeom", DataObject::Type::TriangleGeom);
  dataObjectType.value("INodeGeometry3D", DataObject::Type::INodeGeometry3D);
  dataObjectType.value("HexahedralGeom", DataObject::Type::HexahedralGeom);
  dataObjectType.value("TetrahedralGeom", DataObject::Type::TetrahedralGeom);
  dataObjectType.value("INeighborList", DataObject::Type::INeighborList);
  dataObjectType.value("NeighborList", DataObject::Type::NeighborList);
  dataObjectType.value("StringArray", DataObject::Type::StringArray);
  dataObjectType.value("AbstractMontage", DataObject::Type::AbstractMontage);
  dataObjectType.value("GridMontage", DataObject::Type::GridMontage);
  dataObjectType.value("Unknown", DataObject::Type::Unknown);
  dataObjectType.value("Any", DataObject::Type::Any);

  py::class_<BaseGroup, DataObject, std::shared_ptr<BaseGroup>> baseGroup(mod, "BaseGroup");
  baseGroup.def("contains", py::overload_cast<const std::string&>(&BaseGroup::contains, py::const_));
  baseGroup.def("__getitem__", py::overload_cast<const std::string&>(&BaseGroup::at), py::return_value_policy::reference_internal);
  baseGroup.def("__len__", &BaseGroup::getSize);
  baseGroup.def("__iter__", [](BaseGroup& self) { return py::make_iterator(self.begin(), self.end()); });
  baseGroup.def("keys", [](const BaseGroup& self) { return self.getDataMap().getNames(); });

  auto baseGroupType = py::enum_<BaseGroup::GroupType>(baseGroup, "GroupType");
  baseGroupType.value("BaseGroup", BaseGroup::GroupType::BaseGroup);
  baseGroupType.value("DataGroup", BaseGroup::GroupType::DataGroup);
  baseGroupType.value("AttributeMatrix", BaseGroup::GroupType::AttributeMatrix);
  baseGroupType.value("IGeometry", BaseGroup::GroupType::IGeometry);
  baseGroupType.value("IGridGeometry", BaseGroup::GroupType::IGridGeometry);
  baseGroupType.value("RectGridGeom", BaseGroup::GroupType::RectGridGeom);
  baseGroupType.value("ImageGeom", BaseGroup::GroupType::ImageGeom);
  baseGroupType.value("INodeGeometry0D", BaseGroup::GroupType::INodeGeometry0D);
  baseGroupType.value("VertexGeom", BaseGroup::GroupType::VertexGeom);
  baseGroupType.value("INodeGeometry1D", BaseGroup::GroupType::INodeGeometry1D);
  baseGroupType.value("EdgeGeom", BaseGroup::GroupType::EdgeGeom);
  baseGroupType.value("INodeGeometry2D", BaseGroup::GroupType::INodeGeometry2D);
  baseGroupType.value("QuadGeom", BaseGroup::GroupType::QuadGeom);
  baseGroupType.value("TriangleGeom", BaseGroup::GroupType::TriangleGeom);
  baseGroupType.value("INodeGeometry3D", BaseGroup::GroupType::INodeGeometry3D);
  baseGroupType.value("HexahedralGeom", BaseGroup::GroupType::HexahedralGeom);
  baseGroupType.value("TetrahedralGeom", BaseGroup::GroupType::TetrahedralGeom);
  baseGroupType.value("Unknown", BaseGroup::GroupType::Unknown);

  py::class_<IGeometry, BaseGroup, std::shared_ptr<IGeometry>> iGeometry(mod, "IGeometry");

  py::enum_<IGeometry::Type> geomType(iGeometry, "Type");
  geomType.value("Image", IGeometry::Type::Image);
  geomType.value("RectGrid", IGeometry::Type::RectGrid);
  geomType.value("Vertex", IGeometry::Type::Vertex);
  geomType.value("Edge", IGeometry::Type::Edge);
  geomType.value("Triangle", IGeometry::Type::Triangle);
  geomType.value("Quad", IGeometry::Type::Quad);
  geomType.value("Tetrahedral", IGeometry::Type::Tetrahedral);
  geomType.value("Hexahedral", IGeometry::Type::Hexahedral);

  py::enum_<IGeometry::LengthUnit> lengthUnit(iGeometry, "LengthUnit");
  lengthUnit.value("Yoctometer", IGeometry::LengthUnit::Yoctometer);
  lengthUnit.value("Zeptometer", IGeometry::LengthUnit::Zeptometer);
  lengthUnit.value("Attometer", IGeometry::LengthUnit::Attometer);
  lengthUnit.value("Femtometer", IGeometry::LengthUnit::Femtometer);
  lengthUnit.value("Picometer", IGeometry::LengthUnit::Picometer);
  lengthUnit.value("Nanometer", IGeometry::LengthUnit::Nanometer);
  lengthUnit.value("Micrometer", IGeometry::LengthUnit::Micrometer);
  lengthUnit.value("Millimeter", IGeometry::LengthUnit::Millimeter);
  lengthUnit.value("Centimeter", IGeometry::LengthUnit::Centimeter);
  lengthUnit.value("Decimeter", IGeometry::LengthUnit::Decimeter);
  lengthUnit.value("Meter", IGeometry::LengthUnit::Meter);
  lengthUnit.value("Decameter", IGeometry::LengthUnit::Decameter);
  lengthUnit.value("Hectometer", IGeometry::LengthUnit::Hectometer);
  lengthUnit.value("Kilometer", IGeometry::LengthUnit::Kilometer);
  lengthUnit.value("Megameter", IGeometry::LengthUnit::Megameter);
  lengthUnit.value("Gigameter", IGeometry::LengthUnit::Gigameter);
  lengthUnit.value("Terameter", IGeometry::LengthUnit::Terameter);
  lengthUnit.value("Petameter", IGeometry::LengthUnit::Petameter);
  lengthUnit.value("Exameter", IGeometry::LengthUnit::Exameter);
  lengthUnit.value("Zettameter", IGeometry::LengthUnit::Zettameter);
  lengthUnit.value("Yottameter", IGeometry::LengthUnit::Yottameter);
  lengthUnit.value("Angstrom", IGeometry::LengthUnit::Angstrom);
  lengthUnit.value("Mil", IGeometry::LengthUnit::Mil);
  lengthUnit.value("Inch", IGeometry::LengthUnit::Inch);
  lengthUnit.value("Foot", IGeometry::LengthUnit::Foot);
  lengthUnit.value("Mile", IGeometry::LengthUnit::Mile);
  lengthUnit.value("Fathom", IGeometry::LengthUnit::Fathom);
  lengthUnit.value("Unspecified", IGeometry::LengthUnit::Unspecified);
  lengthUnit.value("Unknown", IGeometry::LengthUnit::Unknown);
  iGeometry.def_property("units", &IGeometry::getUnits, &IGeometry::setUnits, "Length unit of the geometry. Assigning a unit leaves the coordinate values unchanged.");

  py::class_<IGridGeometry, IGeometry, std::shared_ptr<IGridGeometry>> iGridGeometry(mod, "IGridGeometry");
  iGridGeometry.def_property_readonly("dimensions", [](const IGridGeometry& self) { return self.getDimensions().toTuple(); });
  iGridGeometry.def_property_readonly("num_x_cells", &IGridGeometry::getNumXCells);
  iGridGeometry.def_property_readonly("num_y_cells", &IGridGeometry::getNumYCells);
  iGridGeometry.def_property_readonly("num_z_cells", &IGridGeometry::getNumZCells);

  py::class_<ImageGeom, IGridGeometry, std::shared_ptr<ImageGeom>> imageGeom(mod, "ImageGeom");
  imageGeom.def_property_readonly("spacing", [](const ImageGeom& self) { return self.getSpacing().toTuple(); });
  imageGeom.def_property_readonly("origin", [](const ImageGeom& self) { return self.getOrigin().toTuple(); });

  py::class_<RectGridGeom, IGridGeometry, std::shared_ptr<RectGridGeom>> rectGridGeom(mod, "RectGridGeom");

  py::class_<INodeGeometry0D, IGeometry, std::shared_ptr<INodeGeometry0D>> iNodeGeometry0D(mod, "INodeGeometry0D");
  iNodeGeometry0D.def(
      "resize_vertices",
      [](INodeGeometry0D& nodeGeometry0D, usize size) {
        Result<> resizeResult = nodeGeometry0D.resizeVertexList(size);
        ThrowIfInvalid(resizeResult);
        resizeResult = RequireAttributeMatrix(nodeGeometry0D.getVertexAttributeMatrix(), nodeGeometry0D, "vertex").resizeTuples({size});
        ThrowIfInvalid(resizeResult);
      },
      "This will resize the shared vertex list and also resize the associated attribute matrix");
  py::class_<VertexGeom, INodeGeometry0D, std::shared_ptr<VertexGeom>> vertexGeom(mod, "VertexGeom");

  py::class_<INodeGeometry1D, INodeGeometry0D, std::shared_ptr<INodeGeometry1D>> iNodeGeometry1D(mod, "INodeGeometry1D");
  iNodeGeometry1D.def(
      "resize_edges",
      [](INodeGeometry1D& nodeGeometry1D, usize size) {
        Result<> resizeResult = nodeGeometry1D.resizeEdgeList(size);
        ThrowIfInvalid(resizeResult);
        resizeResult = RequireAttributeMatrix(nodeGeometry1D.getEdgeAttributeMatrix(), nodeGeometry1D, "edge").resizeTuples({size});
        ThrowIfInvalid(resizeResult);
      },
      "This will resize the shared edge list and also resize the associated attribute matrix");
  py::class_<EdgeGeom, INodeGeometry1D, std::shared_ptr<EdgeGeom>> edgeGeom(mod, "EdgeGeom");

  py::class_<INodeGeometry2D, INodeGeometry1D, std::shared_ptr<INodeGeometry2D>> iNodeGeometry2D(mod, "INodeGeometry2D");
  iNodeGeometry2D.def(
      "resize_faces",
      [](INodeGeometry2D& nodeGeometry2D, usize size) {
        Result<> resizeResult = nodeGeometry2D.resizeFaceList(size);
        ThrowIfInvalid(resizeResult);
        // The face attribute matrix is resized together with the shared face list.
        resizeResult = RequireAttributeMatrix(nodeGeometry2D.getFaceAttributeMatrix(), nodeGeometry2D, "face").resizeTuples({size});
        ThrowIfInvalid(resizeResult);
      },
      "This will resize the shared triangle list and also resize the associated attribute matrix");
  py::class_<TriangleGeom, INodeGeometry2D, std::shared_ptr<TriangleGeom>> triangleGeom(mod, "TriangleGeom");
  py::class_<QuadGeom, INodeGeometry2D, std::shared_ptr<QuadGeom>> quadGeom(mod, "QuadGeom");

  py::class_<INodeGeometry3D, INodeGeometry2D, std::shared_ptr<INodeGeometry3D>> iNodeGeometry3D(mod, "INodeGeometry3D");
  iNodeGeometry3D.def(
      "resize_polyhedra",
      [](INodeGeometry3D& nodeGeometry3D, usize size) {
        Result<> resizeResult = nodeGeometry3D.resizePolyhedraList(size);
        ThrowIfInvalid(resizeResult);
        resizeResult = RequireAttributeMatrix(nodeGeometry3D.getPolyhedraAttributeMatrix(), nodeGeometry3D, "polyhedra").resizeTuples({size});
        ThrowIfInvalid(resizeResult);
      },
      "This will resize the shared polyhedra list and also resize the associated attribute matrix");
  py::class_<TetrahedralGeom, INodeGeometry3D, std::shared_ptr<TetrahedralGeom>> tetrahedralGeom(mod, "TetrahedralGeom");
  py::class_<HexahedralGeom, INodeGeometry3D, std::shared_ptr<HexahedralGeom>> hexahedralGeom(mod, "HexahedralGeom");

  py::class_<DataGroup, BaseGroup, std::shared_ptr<DataGroup>> dataGroup(mod, "DataGroup");

  py::class_<AttributeMatrix, BaseGroup, std::shared_ptr<AttributeMatrix>> attributeMatrix(mod, "AttributeMatrix");
  attributeMatrix.def(
      "resize_tuples",
      [](AttributeMatrix& attributeMatrix_, const ShapeType& tupleShape) {
        Result<> resizeResult = attributeMatrix_.resizeTuples(tupleShape);
        ThrowIfInvalid(resizeResult);
      },
      "Resize the tuples with the given shape");
  attributeMatrix.def_property_readonly("tuple_shape", [](const AttributeMatrix& self) { return PythonTupleShape(self.getShape()); }, "Returns the Tuple dimensions of the AttributeMatrix");
  attributeMatrix.def_property_readonly(
      "size",
      [](const AttributeMatrix& self) -> py::object {
        const auto count = self.getNumberOfTuples();
        if(!count.has_value())
        {
          return py::none();
        }
        return py::int_(count->value);
      },
      "Returns the total number of tuples");

  py::class_<IArray, DataObject, std::shared_ptr<IArray>> iArray(mod, "IArray");
  iArray.def_property_readonly("tuple_shape", [](const IArray& self) { return PythonTupleShape(self.getTupleShape()); });
  iArray.def_property_readonly("component_shape", &IArray::getComponentShape);

  py::enum_<IArray::ArrayType> iArrayArrayType(iArray, "ArrayType");
  iArrayArrayType.value("StringArray", IArray::ArrayType::StringArray);
  iArrayArrayType.value("DataArray", IArray::ArrayType::DataArray);
  iArrayArrayType.value("NeighborListArray", IArray::ArrayType::NeighborListArray);
  iArrayArrayType.value("Any", IArray::ArrayType::Any);

  py::class_<IDataArray, IArray, std::shared_ptr<IDataArray>> iDataArray(mod, "IDataArray");
  iDataArray.def_property_readonly("store", py::overload_cast<>(&IDataArray::getIDataStore));
  iDataArray.def_property_readonly("tdims", [](const IDataArray& self) { return PythonTupleShape(self.getTupleShape()); });
  iDataArray.def_property_readonly("cdims", &IDataArray::getComponentShape);
  iDataArray.def_property_readonly("data_type", &IDataArray::getDataType);
  iDataArray.def(
      "resize_tuples",
      [](IDataArray& dataArray, const ShapeType& tupleShape) {
        Result<> resizeResult = dataArray.resizeTuples(tupleShape);
        ThrowIfInvalid(resizeResult);
      },
      "Resize the tuples with the given shape");

  py::class_<StringArray, IArray, std::shared_ptr<StringArray>> stringArray(mod, "StringArray");
  stringArray.def(
      "initialize_with_list",
      [](StringArray& strArr, const py::list& pyList) {
        if(pyList.size() > strArr.size())
        {
          throw std::invalid_argument("Unable to initialize: Input list is larger than target array.");
        }

        // NOLINTNEXTLINE(modernize-use-ranges) pybind11 iterators do not satisfy the std::ranges iterator concepts.
        std::transform(pyList.begin(), pyList.end(), strArr.begin(), [](const py::handle& item) {
          if(!py::isinstance<py::str>(item))
          {
            throw std::invalid_argument("List must contain only strings.");
          }
          return item.cast<std::string>();
        });
      },
      "Initializes the StringArray with a list of strings.  If the number of strings in the list is smaller than the StringArray size, then the StringArray will be initialized with the string list "
      "and the leftover elements at the end of the array will remain unchanged.  If the number of strings in the list is larger than the StringArray size, this method will throw an exception.");
  stringArray.def("__len__", [](StringArray& strArr) { return strArr.size(); });
  stringArray.def("__getitem__", [](StringArray& strArr, usize index) {
    if(index >= strArr.size())
    {
      throw py::index_error("Index out of range");
    }
    return strArr[index];
  });
  stringArray.def("__setitem__", [](StringArray& strArr, usize index, const std::string& value) {
    if(index >= strArr.size())
    {
      throw py::index_error("Index out of range");
    }
    strArr[index] = value;
  });
  stringArray.def("__iter__", [](StringArray& strArr) { return py::make_iterator(strArr.begin(), strArr.end()); });
  stringArray.def_property_readonly("tdims", [](const StringArray& self) { return PythonTupleShape(self.getTupleShape()); });
  stringArray.def_property_readonly("cdims", &StringArray::getComponentShape);
  stringArray.def_property_readonly("values", &StringArray::values);
  stringArray.def(
      "resize_tuples",
      [](StringArray& stringArray_, const ShapeType& tupleShape) {
        Result<> resizeResult = stringArray_.resizeTuples(tupleShape);
        ThrowIfInvalid(resizeResult);
      },
      "Resize the tuples with the given shape");

  auto iNeighborList = py::class_<INeighborList, IArray, std::shared_ptr<INeighborList>>(mod, "INeighborList");

  auto neighborListInt8 = BindNeighborList<Int8NeighborListType::value_type>(mod, "Int8NeighborList");
  auto neighborListUInt8 = BindNeighborList<UInt8NeighborListType::value_type>(mod, "UInt8NeighborList");
  auto neighborListInt16 = BindNeighborList<Int16NeighborListType::value_type>(mod, "Int16NeighborList");
  auto neighborListUInt16 = BindNeighborList<UInt16NeighborListType::value_type>(mod, "UInt16NeighborList");
  auto neighborListInt32 = BindNeighborList<Int32NeighborListType::value_type>(mod, "Int32NeighborList");
  auto neighborListUInt32 = BindNeighborList<UInt32NeighborListType::value_type>(mod, "UInt32NeighborList");
  auto neighborListInt64 = BindNeighborList<Int64NeighborListType::value_type>(mod, "Int64NeighborList");
  auto neighborListUInt64 = BindNeighborList<UInt64NeighborListType::value_type>(mod, "UInt64NeighborList");
  auto neighborListFloat32 = BindNeighborList<Float32NeighborListType::value_type>(mod, "Float32NeighborList");
  auto neighborListFloat64 = BindNeighborList<Float64NeighborListType::value_type>(mod, "Float64NeighborList");

  auto dataArrayInt8 = BindDataArray<Int8ArrayType::value_type>(mod, "Int8Array");
  auto dataArrayUInt8 = BindDataArray<UInt8ArrayType::value_type>(mod, "UInt8Array");
  auto dataArrayInt16 = BindDataArray<Int16ArrayType::value_type>(mod, "Int16Array");
  auto dataArrayUInt16 = BindDataArray<UInt16ArrayType::value_type>(mod, "UInt16Array");
  auto dataArrayInt32 = BindDataArray<Int32ArrayType::value_type>(mod, "Int32Array");
  auto dataArrayUInt32 = BindDataArray<UInt32ArrayType::value_type>(mod, "UInt32Array");
  auto dataArrayInt64 = BindDataArray<Int64ArrayType::value_type>(mod, "Int64Array");
  auto dataArrayUInt64 = BindDataArray<UInt64ArrayType::value_type>(mod, "UInt64Array");
  auto dataArrayFloat32 = BindDataArray<Float32ArrayType::value_type>(mod, "Float32Array");
  auto dataArrayFloat64 = BindDataArray<Float64ArrayType::value_type>(mod, "Float64Array");
  auto dataArrayBool = BindDataArray<BoolArrayType::value_type>(mod, "BoolArray");

  rectGridGeom.def_property_readonly("x_bounds", py::overload_cast<>(&RectGridGeom::getXBoundsRef), py::return_value_policy::reference_internal);
  rectGridGeom.def_property_readonly("y_bounds", py::overload_cast<>(&RectGridGeom::getYBoundsRef), py::return_value_policy::reference_internal);
  rectGridGeom.def_property_readonly("z_bounds", py::overload_cast<>(&RectGridGeom::getZBoundsRef), py::return_value_policy::reference_internal);

  iNodeGeometry0D.def_property_readonly("vertices", py::overload_cast<>(&INodeGeometry0D::getVerticesRef), py::return_value_policy::reference_internal);
  iNodeGeometry0D.def_property_readonly("vertex_data", py::overload_cast<>(&INodeGeometry0D::getVertexAttributeMatrixRef), py::return_value_policy::reference_internal);

  iNodeGeometry1D.def_property_readonly("edges", py::overload_cast<>(&INodeGeometry1D::getEdgesRef), py::return_value_policy::reference_internal);
  iNodeGeometry1D.def_property_readonly("edge_data", py::overload_cast<>(&INodeGeometry1D::getEdgeAttributeMatrixRef), py::return_value_policy::reference_internal);

  iNodeGeometry2D.def_property_readonly("faces", py::overload_cast<>(&INodeGeometry2D::getFacesRef), py::return_value_policy::reference_internal);
  iNodeGeometry2D.def_property_readonly("face_data", py::overload_cast<>(&INodeGeometry2D::getFaceAttributeMatrixRef), py::return_value_policy::reference_internal);

  iNodeGeometry3D.def_property_readonly("polyhedra", py::overload_cast<>(&INodeGeometry3D::getPolyhedraRef), py::return_value_policy::reference_internal);
  iNodeGeometry3D.def_property_readonly("polyhedra_data", py::overload_cast<>(&INodeGeometry3D::getPolyhedraAttributeMatrixRef), py::return_value_policy::reference_internal);

  auto iDataAction = py::class_<IDataAction>(mod, "IDataAction");

  auto dataActionMode = py::enum_<IDataAction::Mode>(iDataAction, "Mode");
  dataActionMode.value("Preflight", IDataAction::Mode::Preflight);
  dataActionMode.value("Execute", IDataAction::Mode::Execute);

  iDataAction.def("apply", &IDataAction::apply);

  auto iDataCreationAction = py::class_<IDataCreationAction, IDataAction>(mod, "IDataCreationAction");

  //  auto iDataCreationActionArrayHandlingType = py::enum_<ArrayHandlingType>(iDataCreationAction, "ArrayHandlingType");
  //  iDataCreationActionArrayHandlingType.value("Copy", ArrayHandlingType::Copy);
  //  iDataCreationActionArrayHandlingType.value("Move", ArrayHandlingType::Move);
  //  iDataCreationActionArrayHandlingType.value("Reference", ArrayHandlingType::Reference);
  //  iDataCreationActionArrayHandlingType.value("Create", ArrayHandlingType::Create);

  auto copyArrayInstanceAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CopyArrayInstanceAction, "CopyArrayInstanceAction", IDataCreationAction);
  copyArrayInstanceAction.def(py::init<const DataPath&, const DataPath&>(), "input_data_array_path"_a, "output_data_array_path"_a);

  auto copyDataObjectAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CopyDataObjectAction, "CopyDataObjectAction", IDataCreationAction);
  copyDataObjectAction.def(py::init<const DataPath&, const DataPath&, const std::vector<DataPath>>(), "path"_a, "new_path"_a, "all_created_paths"_a);

  auto createArrayAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CreateArrayAction, "CreateArrayAction", IDataCreationAction);
  createArrayAction.def(py::init([](DataType type, const std::optional<ShapeType>& tuples, const ShapeType& components, const DataPath& path, const std::string& format, const std::string& fill) {
                          return std::make_unique<CreateArrayAction>(type, ActionTupleShape(tuples), components, path, format, fill);
                        }),
                        "type"_a, "t_dims"_a, "c_dims"_a, "path"_a, "data_format"_a = std::string(""), "fill_value"_a = std::string(""));

  auto createAttributeMatrixAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CreateAttributeMatrixAction, "CreateAttributeMatrixAction", IDataCreationAction);
  createAttributeMatrixAction.def(py::init([](const DataPath& path, const std::optional<ShapeType>& tuples) { return std::make_unique<CreateAttributeMatrixAction>(path, ActionTupleShape(tuples)); }),
                                  "path"_a, "shape"_a);

  auto createDataGroupAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CreateDataGroupAction, "CreateDataGroupAction", IDataCreationAction);
  createDataGroupAction.def(py::init<const DataPath&>(), "path"_a);

  auto createEdgeGeometryAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CreateEdgeGeometryActionType, "CreateEdgeGeometryAction", IDataCreationAction);
  createEdgeGeometryAction.def(py::init([](const DataPath& path, std::optional<usize> edges, std::optional<usize> vertices, const std::string& vertexMatrix, const std::string& edgeMatrix,
                                           const std::string& vertexList, const std::string& edgeList) {
                                 const auto shape = [](std::optional<usize> count) { return count.has_value() ? TupleShapeType({*count}) : TupleShapeType::ExecutionDependent(); };
                                 return std::make_unique<CreateEdgeGeometryActionType>(path, shape(edges), shape(vertices), vertexMatrix, edgeMatrix, vertexList, edgeList);
                               }),
                               "geometry_path"_a, "num_edges"_a, "num_vertices"_a, "vertex_attribute_matrix_name"_a, "edge_attribute_matrix_name"_a, "shared_vertices_name"_a, "shared_edges_name"_a,
                               "Pass None for each count that depends on execution. Zero declares an empty list.");
  createEdgeGeometryAction.def(py::init<const DataPath&, const DataPath&, const DataPath&, const std::string&, const std::string&, const ArrayHandlingType&>(), "geometry_path"_a,
                               "input_vertices_array_path"_a, "input_edges_array_path"_a, "vertex_attribute_matrix_name"_a, "edge_attribute_matrix_name"_a, "array_type"_a);

  auto createTriangleGeometryAction = BindCreateGeometry2DAction<CreateTriangleGeometryActionType>(mod, "CreateTriangleGeometryAction");
  auto createQuadGeometryAction = BindCreateGeometry2DAction<CreateQuadGeometryActionType>(mod, "CreateQuadGeometryAction");

  auto createTetrahedralGeometryAction = BindCreateGeometry3DAction<CreateTetrahedralGeometryActionType>(mod, "CreateTetrahedralGeometryAction");
  auto createHexahedralGeometryAction = BindCreateGeometry3DAction<CreateHexahedralGeometryActionType>(mod, "CreateHexahedralGeometryAction");

  auto createImageGeometryAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CreateImageGeometryAction, "CreateImageGeometryAction", IDataCreationAction);
  createImageGeometryAction.def(py::init<const DataPath&, const CreateImageGeometryAction::DimensionType&, const CreateImageGeometryAction::OriginType&, const CreateImageGeometryAction::SpacingType&,
                                         const std::string&, IGeometry::LengthUnit>(),
                                "path"_a, "dims"_a, "origin"_a, "spacing"_a, "cell_attribute_matrix_name"_a, "units"_a);

  auto createNeighborListAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CreateNeighborListAction, "CreateNeighborListAction", IDataCreationAction);
  createNeighborListAction.def(
      py::init([](DataType type, const std::optional<ShapeType>& tuples, const DataPath& path) { return std::make_unique<CreateNeighborListAction>(type, ActionTupleShape(tuples), path); }), "type"_a,
      "tuple_count"_a, "path"_a);

  auto createRectGridGeometryAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CreateRectGridGeometryAction, "CreateRectGridGeometryAction", IDataCreationAction);
  createRectGridGeometryAction.def(py::init<const DataPath&, usize, usize, usize, const std::string&, const std::string&, const std::string&, const std::string&>(), "path"_a, "x_bounds_dim"_a,
                                   "y_bounds_dim"_a, "z_bounds_dim"_a, "cell_attribute_matrix_name"_a, "x_bounds_name"_a, "y_bounds_name"_a, "z_bounds_name"_a);
  createRectGridGeometryAction.def(py::init<const DataPath&, const DataPath&, const DataPath&, const DataPath&, const std::string&, const ArrayHandlingType&>(), "path"_a, "input_x_bounds_path"_a,
                                   "input_y_bounds_path"_a, "input_z_bounds_path"_a, "cell_attribute_matrix_name"_a, "array_type"_a);

  auto createStringArrayAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CreateStringArrayAction, "CreateStringArrayAction", IDataCreationAction);
  createStringArrayAction.def(
      py::init([](const std::optional<ShapeType>& tuples, const DataPath& path, const std::string& fill) { return std::make_unique<CreateStringArrayAction>(ActionTupleShape(tuples), path, fill); }),
      "t_dims"_a, "path"_a, "initialize_value"_a = std::string(""));

  auto createVertexGeometryAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, CreateVertexGeometryAction, "CreateVertexGeometryAction", IDataCreationAction);
  createVertexGeometryAction.def(py::init<const DataPath&, IGeometry::MeshIndexType, const std::string&, const std::string&, IGeometry::LengthUnit>(), "geometry_path"_a, "num_vertices"_a,
                                 "vertex_attribute_matrix_name"_a, "shared_vertex_list_name"_a, "units"_a = IGeometry::LengthUnit::Meter);
  createVertexGeometryAction.def(py::init<const DataPath&, const DataPath&, const std::string&, const ArrayHandlingType&, IGeometry::LengthUnit>(), "geometry_path"_a, "input_vertices_array_path"_a,
                                 "vertex_attribute_matrix_name"_a, "array_type"_a, "units"_a = IGeometry::LengthUnit::Meter);

  auto deleteDataAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, DeleteDataAction, "DeleteDataAction", IDataAction);

  auto deleteDataActionType = py::enum_<DeleteDataAction::DeleteType>(deleteDataAction, "DeleteType");
  deleteDataActionType.value("JustObject", DeleteDataAction::DeleteType::JustObject);

  deleteDataAction.def(py::init<const DataPath&, DeleteDataAction::DeleteType>(), "path"_a, "type"_a);

  auto importH5ObjectPathsAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, ImportH5ObjectPathsAction, "ImportH5ObjectPathsAction", IDataCreationAction);
  importH5ObjectPathsAction.def(py::init<const std::filesystem::path&, const ImportH5ObjectPathsAction::PathsType&, bool>(), "import_file"_a, "paths"_a, "use_default_geometry_values"_a = false);

  auto moveDataAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, MoveDataAction, "MoveDataAction", IDataAction);
  moveDataAction.def(py::init<const DataPath&, const DataPath&>(), "path"_a, "new_parent_path"_a);

  auto renameDataAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, RenameDataAction, "RenameDataAction", IDataAction);
  renameDataAction.def(py::init<const DataPath&, const std::string&>(), "path"_a, "new_name"_a);

  auto updateImageGeomAction = SIMPLNX_PY_BIND_CLASS_VARIADIC(mod, UpdateImageGeomAction, "UpdateImageGeomAction", IDataAction);
  updateImageGeomAction.def(py::init<const std::optional<FloatVec3Type>&, const std::optional<FloatVec3Type>&, const DataPath&>(), "origin"_a, "spacing"_a, "path"_a);

  auto outputActions = py::class_<OutputActions>(mod, "OutputActions");
  outputActions.def(py::init<>());
  outputActions.def("append_action", [](OutputActions& self, const IDataAction& action) { self.appendAction(action.clone()); });
  outputActions.def("append_execution_dependent_path", &OutputActions::appendExecutionDependentPath, "path"_a,
                    "Show an existing array or matrix with unresolved dimensions after this filter during preflight. Execution retains its input values.");
  outputActions.def("append_deferred_action", [](OutputActions& self, const IDataAction& action) { self.appendDeferredAction(action.clone()); });

  auto arrayCreationParameter = SIMPLNX_PY_BIND_PARAMETER(mod, ArrayCreationParameter, "ArrayCreationParameter");
  auto arraySelectionParameter = SIMPLNX_PY_BIND_PARAMETER(mod, ArraySelectionParameter, "ArraySelectionParameter");
  auto arrayThresholdsParameter = SIMPLNX_PY_BIND_PARAMETER(mod, ArrayThresholdsParameter, "ArrayThresholdsParameter");
  auto attributeMatrixSelectionParameter = SIMPLNX_PY_BIND_PARAMETER(mod, AttributeMatrixSelectionParameter, "AttributeMatrixSelectionParameter");
  auto boolParameter = SIMPLNX_PY_BIND_PARAMETER(mod, BoolParameter, "BoolParameter");
  auto calculatorParameter = SIMPLNX_PY_BIND_PARAMETER(mod, CalculatorParameter, "CalculatorParameter");
  auto cropGeometryParameter = SIMPLNX_PY_BIND_PARAMETER(mod, CropGeometryParameter, "CropGeometryParameter");
  auto choicesParameter = SIMPLNX_PY_BIND_PARAMETER(mod, ChoicesParameter, "ChoicesParameter");
  auto dataGroupCreationParameter = SIMPLNX_PY_BIND_PARAMETER(mod, DataGroupCreationParameter, "DataGroupCreationParameter");
  auto dataGroupSelectionParameter = SIMPLNX_PY_BIND_PARAMETER(mod, DataGroupSelectionParameter, "DataGroupSelectionParameter");
  auto dataObjectNameParameter = SIMPLNX_PY_BIND_PARAMETER(mod, DataObjectNameParameter, "DataObjectNameParameter");
  auto dataPathSelectionParameter = SIMPLNX_PY_BIND_PARAMETER(mod, DataPathSelectionParameter, "DataPathSelectionParameter");
  auto dataStoreFormatParameter = SIMPLNX_PY_BIND_PARAMETER(mod, DataStoreFormatParameter, "DataStoreFormatParameter");
  auto dataTypeParameter = SIMPLNX_PY_BIND_PARAMETER(mod, DataTypeParameter, "DataTypeParameter");
  auto dream3dImportParameter = SIMPLNX_PY_BIND_PARAMETER(mod, Dream3dImportParameter, "Dream3dImportParameter");
  auto dynamicTableParameter = SIMPLNX_PY_BIND_PARAMETER(mod, DynamicTableParameter, "DynamicTableParameter");
  auto ensembleInfoParameter = SIMPLNX_PY_BIND_PARAMETER(mod, EnsembleInfoParameter, "EnsembleInfoParameter");
  auto fileSystemPathParameter = SIMPLNX_PY_BIND_PARAMETER(mod, FileSystemPathParameter, "FileSystemPathParameter");
  auto computeColorTableParameter = SIMPLNX_PY_BIND_PARAMETER(mod, CreateColorMapParameter, "CreateColorMapParameter");
  auto generatedFileListParameter = SIMPLNX_PY_BIND_PARAMETER(mod, GeneratedFileListParameter, "GeneratedFileListParameter");
  auto geometrySelectionParameter = SIMPLNX_PY_BIND_PARAMETER(mod, GeometrySelectionParameter, "GeometrySelectionParameter");
  auto importTextDataParameter = SIMPLNX_PY_BIND_PARAMETER(mod, ReadCSVFileParameter, "ReadCSVFileParameter");
  auto importHDF5DatasetParameter = SIMPLNX_PY_BIND_PARAMETER(mod, ReadHDF5DatasetParameter, "ReadHDF5DatasetParameter");
  auto multiArraySelectionParameter = SIMPLNX_PY_BIND_PARAMETER(mod, MultiArraySelectionParameter, "MultiArraySelectionParameter");
  auto multiPathSelectionParameter = SIMPLNX_PY_BIND_PARAMETER(mod, MultiPathSelectionParameter, "MultiPathSelectionParameter");
  auto neighborListSelectionParameter = SIMPLNX_PY_BIND_PARAMETER(mod, NeighborListSelectionParameter, "NeighborListSelectionParameter");
  auto int8Parameter = BindNumberParameter<Int8ParameterType>(mod, "Int8Parameter");
  auto uInt8Parameter = BindNumberParameter<UInt8ParameterType>(mod, "UInt8Parameter");
  auto int16Parameter = BindNumberParameter<Int16ParameterType>(mod, "Int16Parameter");
  auto uInt16Parameter = BindNumberParameter<UInt16ParameterType>(mod, "UInt16Parameter");
  auto int32Parameter = BindNumberParameter<Int32ParameterType>(mod, "Int32Parameter");
  auto uInt32Parameter = BindNumberParameter<UInt32ParameterType>(mod, "UInt32Parameter");
  auto int64Parameter = BindNumberParameter<Int64ParameterType>(mod, "Int64Parameter");
  auto uInt64Parameter = BindNumberParameter<UInt64ParameterType>(mod, "UInt64Parameter");
  auto float32Parameter = BindNumberParameter<Float32ParameterType>(mod, "Float32Parameter");
  auto float64Parameter = BindNumberParameter<Float64ParameterType>(mod, "Float64Parameter");
  auto numericTypeParameter = SIMPLNX_PY_BIND_PARAMETER(mod, NumericTypeParameter, "NumericTypeParameter");
  auto stringParameter = SIMPLNX_PY_BIND_PARAMETER(mod, StringParameter, "StringParameter");
  auto vectorInt8Parameter = BindVectorParameter<VectorInt8ParameterType>(mod, "VectorInt8Parameter");
  auto vectorUInt8Parameter = BindVectorParameter<VectorUInt8ParameterType>(mod, "VectorUInt8Parameter");
  auto vectorInt16Parameter = BindVectorParameter<VectorInt16ParameterType>(mod, "VectorInt16Parameter");
  auto vectorUInt16Parameter = BindVectorParameter<VectorUInt16ParameterType>(mod, "VectorUInt16Parameter");
  auto vectorInt32Parameter = BindVectorParameter<VectorInt32ParameterType>(mod, "VectorInt32Parameter");
  auto vectorUInt32Parameter = BindVectorParameter<VectorUInt32ParameterType>(mod, "VectorUInt32Parameter");
  auto vectorInt64Parameter = BindVectorParameter<VectorInt64ParameterType>(mod, "VectorInt64Parameter");
  auto vectorUInt64Parameter = BindVectorParameter<VectorUInt64ParameterType>(mod, "VectorUInt64Parameter");
  auto vectorFloat32Parameter = BindVectorParameter<VectorFloat32ParameterType>(mod, "VectorFloat32Parameter");
  auto vectorFloat64Parameter = BindVectorParameter<VectorFloat64ParameterType>(mod, "VectorFloat64Parameter");

  py::class_<ReadHDF5DatasetParameter::DatasetImportInfo> datasetImportInfo(importHDF5DatasetParameter, "DatasetImportInfo");
  datasetImportInfo.def(py::init<>());
  datasetImportInfo.def_readwrite("dataset_path", &ReadHDF5DatasetParameter::DatasetImportInfo::data_set_path);
  datasetImportInfo.def_readwrite("component_dims", &ReadHDF5DatasetParameter::DatasetImportInfo::component_dimensions);
  datasetImportInfo.def_readwrite("tuple_dims", &ReadHDF5DatasetParameter::DatasetImportInfo::tuple_dimensions);

  py::class_<ReadHDF5DatasetParameter::ValueType> importHdf5DatasetInfo(importHDF5DatasetParameter, "ValueType");
  importHdf5DatasetInfo.def(py::init<>());
  importHdf5DatasetInfo.def_readwrite("parent", &ReadHDF5DatasetParameter::ValueType::parent);
  importHdf5DatasetInfo.def_readwrite("input_file", &ReadHDF5DatasetParameter::ValueType::input_file);
  importHdf5DatasetInfo.def_readwrite("datasets", &ReadHDF5DatasetParameter::ValueType::datasets);
  importHdf5DatasetInfo.def("__repr__", [](const ReadHDF5DatasetParameter::ValueType& /*self*/) { return "ReadHDF5DatasetParameter.ValueType()"; });

  py::enum_<GeneratedFileListParameter::OrderingType> generatedFileListOrdering(generatedFileListParameter, "Ordering");
  generatedFileListOrdering.value("LowToHigh", GeneratedFileListParameter::OrderingType::LowToHigh);
  generatedFileListOrdering.value("HighToLow", GeneratedFileListParameter::OrderingType::HighToLow);

  py::class_<GeneratedFileListParameter::ValueType> generatedFileList(generatedFileListParameter, "ValueType");
  generatedFileList.def(py::init<>());
  generatedFileList.def_readwrite("start_index", &GeneratedFileListParameter::ValueType::start_index);
  generatedFileList.def_readwrite("end_index", &GeneratedFileListParameter::ValueType::end_index);
  generatedFileList.def_readwrite("increment_index", &GeneratedFileListParameter::ValueType::increment_index);
  generatedFileList.def_readwrite("padding_digits", &GeneratedFileListParameter::ValueType::padding_digits);
  generatedFileList.def_readwrite("ordering", &GeneratedFileListParameter::ValueType::ordering);
  generatedFileList.def_readwrite("input_path", &GeneratedFileListParameter::ValueType::input_path);
  generatedFileList.def_readwrite("file_prefix", &GeneratedFileListParameter::ValueType::file_prefix);
  generatedFileList.def_readwrite("file_suffix", &GeneratedFileListParameter::ValueType::file_suffix);
  generatedFileList.def_readwrite("file_extension", &GeneratedFileListParameter::ValueType::file_extension);
  generatedFileList.def("generate", &GeneratedFileListParameter::ValueType::generate);
  generatedFileList.def("generate_and_validate", &GeneratedFileListParameter::ValueType::generateAndValidate);

  py::class_<Dream3dImportParameter::ImportData> dream3dImportData(dream3dImportParameter, "ImportData");
  auto pathImportPolicy = py::enum_<Dream3dImportParameter::PathImportPolicy>(dream3dImportParameter, "PathImportPolicy");
  pathImportPolicy.value("All", Dream3dImportParameter::PathImportPolicy::All);
  pathImportPolicy.value("IncludeList", Dream3dImportParameter::PathImportPolicy::IncludeList);
  pathImportPolicy.value("ExcludeList", Dream3dImportParameter::PathImportPolicy::ExcludeList);
  pathImportPolicy.value("LegacySelection", Dream3dImportParameter::PathImportPolicy::LegacySelection);
  dream3dImportData.def(py::init<std::filesystem::path, Dream3dImportParameter::PathImportPolicy, std::vector<nx::core::DataPath>>(), py::arg("file_path"),
                        py::arg("path_import_policy") = Dream3dImportParameter::PathImportPolicy::All, py::arg("data_paths") = std::vector<nx::core::DataPath>());
  dream3dImportData.def_readwrite("file_path", &Dream3dImportParameter::ImportData::file_path);
  dream3dImportData.def_readwrite("data_paths", &Dream3dImportParameter::ImportData::data_paths);
  dream3dImportData.def_readwrite("legacy_excluded_containers", &Dream3dImportParameter::ImportData::legacy_excluded_containers);
  dream3dImportData.def_readwrite("path_import_policy", &Dream3dImportParameter::ImportData::import_policy);
  dream3dImportData.def("__repr__", [](const Dream3dImportParameter::ImportData& /*self*/) { return "Dream3dImportParameter.ImportData()"; });

  auto arraySelectionParameterDataLocation = py::enum_<ArraySelectionParameter::DataLocation>(arraySelectionParameter, "DataLocation");
  arraySelectionParameterDataLocation.value("Any", ArraySelectionParameter::DataLocation::Any);
  arraySelectionParameterDataLocation.value("InMemory", ArraySelectionParameter::DataLocation::InMemory);
  arraySelectionParameterDataLocation.value("OutOfCore", ArraySelectionParameter::DataLocation::OutOfCore);

  auto dynamicTableInfo = py::class_<DynamicTableInfo>(mod, "DynamicTableInfo");

  auto dynamicTableVectorInfo = py::class_<DynamicTableInfo::VectorInfo>(dynamicTableInfo, "VectorInfo");

  auto dynamicTableStaticVectorInfo = py::class_<DynamicTableInfo::StaticVectorInfo>(dynamicTableInfo, "StaticVectorInfo");
  dynamicTableStaticVectorInfo.def(py::init<usize>(), "size"_a);
  dynamicTableStaticVectorInfo.def(py::init<DynamicTableInfo::HeadersListType>(), "headers"_a);

  auto dynamicTableDynamicVectorInfo = py::class_<DynamicTableInfo::DynamicVectorInfo>(dynamicTableInfo, "DynamicVectorInfo");
  dynamicTableDynamicVectorInfo.def(py::init<usize, usize, std::string>(), "min_size"_a, "default_size"_a, "header_template"_a);
  dynamicTableDynamicVectorInfo.def(py::init<usize, std::string>(), "min_size"_a, "header_template"_a);

  dynamicTableVectorInfo.def(py::init<DynamicTableInfo::StaticVectorInfo>(), "vector_info"_a);
  dynamicTableVectorInfo.def(py::init<DynamicTableInfo::DynamicVectorInfo>(), "vector_info"_a);

  py::implicitly_convertible<DynamicTableInfo::StaticVectorInfo, DynamicTableInfo::VectorInfo>();
  py::implicitly_convertible<DynamicTableInfo::DynamicVectorInfo, DynamicTableInfo::VectorInfo>();

  dynamicTableInfo.def(py::init<>());
  dynamicTableInfo.def(py::init<DynamicTableInfo::VectorInfo, DynamicTableInfo::VectorInfo>(), "rows_info"_a, "cols_info"_a);
  dynamicTableInfo.def("set_rows_info", &DynamicTableInfo::setRowsInfo, "info"_a);
  dynamicTableInfo.def("set_cols_info", &DynamicTableInfo::setColsInfo, "info"_a);

  auto fileSystemPathParameterPathType = py::enum_<FileSystemPathParameter::PathType>(fileSystemPathParameter, "PathType");
  fileSystemPathParameterPathType.value("InputFile", FileSystemPathParameter::PathType::InputFile);
  fileSystemPathParameterPathType.value("InputDir", FileSystemPathParameter::PathType::InputDir);
  fileSystemPathParameterPathType.value("OutputFile", FileSystemPathParameter::PathType::OutputFile);
  fileSystemPathParameterPathType.value("OutputDir", FileSystemPathParameter::PathType::OutputDir);

  auto calculatorParameterAngleUnits = py::enum_<CalculatorParameter::AngleUnits>(calculatorParameter, "AngleUnits");
  calculatorParameterAngleUnits.value("Radians", CalculatorParameter::AngleUnits::Radians);
  calculatorParameterAngleUnits.value("Degrees", CalculatorParameter::AngleUnits::Degrees);

  auto calculatorParameterValueType = py::class_<CalculatorParameter::ValueType>(calculatorParameter, "ValueType");
  calculatorParameterValueType.def(py::init<DataPath, std::string, CalculatorParameter::AngleUnits>());
  calculatorParameterValueType.def_readwrite("selected_group", &CalculatorParameter::ValueType::m_selected_group);
  calculatorParameterValueType.def_readwrite("equation", &CalculatorParameter::ValueType::equation);
  calculatorParameterValueType.def_readwrite("units", &CalculatorParameter::ValueType::m_units);

  auto calculatorParameterTypeEnum = py::enum_<CropGeometryParameter::CropValues::TypeEnum>(cropGeometryParameter, "TypeEnum");
  calculatorParameterTypeEnum.value("NoCropping", CropGeometryParameter::CropValues::TypeEnum::NoCropping);
  calculatorParameterTypeEnum.value("VoxelSubvolume", CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume);
  calculatorParameterTypeEnum.value("PhysicalSubvolume", CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume);

  auto cropGeometryParameterCropValues = py::class_<CropGeometryParameter::ValueType>(cropGeometryParameter, "ValueType");
  cropGeometryParameterCropValues.def(py::init<>());
  cropGeometryParameterCropValues.def(
      py::init<CropGeometryParameter::ValueType::TypeEnum, bool, bool, bool, bool, SizeVec2Type, SizeVec2Type, SizeVec2Type, FloatVec2Type, FloatVec2Type, FloatVec2Type>());
  cropGeometryParameterCropValues.def_readwrite("is_2d", &CropGeometryParameter::ValueType::is_2d);
  cropGeometryParameterCropValues.def_readwrite("crop_x", &CropGeometryParameter::ValueType::crop_x);
  cropGeometryParameterCropValues.def_readwrite("crop_y", &CropGeometryParameter::ValueType::crop_y);
  cropGeometryParameterCropValues.def_readwrite("crop_z", &CropGeometryParameter::ValueType::crop_z);
  cropGeometryParameterCropValues.def_readwrite("x_bound_voxels", &CropGeometryParameter::ValueType::x_bound_voxels);
  cropGeometryParameterCropValues.def_readwrite("y_bound_voxels", &CropGeometryParameter::ValueType::y_bound_voxels);
  cropGeometryParameterCropValues.def_readwrite("z_bound_voxels", &CropGeometryParameter::ValueType::z_bound_voxels);
  cropGeometryParameterCropValues.def_readwrite("x_bound_physical", &CropGeometryParameter::ValueType::x_bound_physical);
  cropGeometryParameterCropValues.def_readwrite("y_bound_physical", &CropGeometryParameter::ValueType::y_bound_physical);
  cropGeometryParameterCropValues.def_readwrite("z_bound_physical", &CropGeometryParameter::ValueType::z_bound_physical);
  cropGeometryParameterCropValues.def_readwrite("type", &CropGeometryParameter::ValueType::type);

  BindParameterConstructor(arrayCreationParameter);

  arraySelectionParameter.def(
      py::init([](const std::string& name, const std::string& humanName, const std::string& helpText, const ArraySelectionParameter::ValueType& defaultValue,
                  const ArraySelectionParameter::AllowedArrayTypesType& allowedArrayTypes, DataTypeSetType allowedDataTypes, ArraySelectionParameter::AllowedComponentShapesType requiredComps,
                  ArraySelectionParameter::DataLocation location) {
        using AllowedDataTypesType = ArraySelectionParameter::AllowedDataTypesType;
        if(allowedDataTypes.empty())
        {
          if(allowedArrayTypes != ArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::StringArray})
          {
            throw py::value_error(fmt::format("ArraySelectionParameter '{}': allowed_data_types is empty. Specify the accepted element types or use get_all_data_types(). An empty set requires "
                                              "StringArray as the only allowed kind.",
                                              name));
          }
          return std::make_unique<ArraySelectionParameter>(name, humanName, helpText, defaultValue, allowedArrayTypes, AllowedDataTypesType::StringOnly(), std::move(requiredComps), location);
        }
        return std::make_unique<ArraySelectionParameter>(name, humanName, helpText, defaultValue, allowedArrayTypes, std::move(allowedDataTypes), std::move(requiredComps), location);
      }),
      "name"_a, "human_name"_a, "help_text"_a, "default_value"_a, "allowed_array_types"_a, "allowed_data_types"_a, "required_comps"_a = ArraySelectionParameter::AllowedComponentShapesType{},
      "location"_a = ArraySelectionParameter::DataLocation::Any);
  arraySelectionParameter.def(
      py::init([](const std::string& name, const std::string& humanName, const std::string& helpText, const ArraySelectionParameter::ValueType& defaultValue, DataTypeSetType allowedDataTypes,
                  ArraySelectionParameter::AllowedComponentShapesType requiredComps, ArraySelectionParameter::DataLocation location) {
        if(PyErr_WarnEx(PyExc_DeprecationWarning, "Pass allowed_array_types and allowed_data_types to ArraySelectionParameter. The legacy constructor only accepts DataArray inputs.", 1) < 0)
        {
          throw py::error_already_set();
        }
        return std::make_unique<ArraySelectionParameter>(name, humanName, helpText, defaultValue, GetDataArrayOnlyTypes(), std::move(allowedDataTypes), std::move(requiredComps), location);
      }),
      "name"_a, "human_name"_a, "help_text"_a, "default_value"_a, "allowed_types"_a, "required_comps"_a = ArraySelectionParameter::AllowedComponentShapesType{},
      "location"_a = ArraySelectionParameter::DataLocation::Any);

  arrayThresholdsParameter.def(py::init<const std::string&, const std::string&, const std::string&, const ArrayThresholdsParameter::ValueType&, ArrayThresholdsParameter::AllowedComponentShapesType>(),
                               "name"_a, "human_name"_a, "help_text"_a, "default_value"_a, "required_comps"_a = ArrayThresholdsParameter::AllowedComponentShapesType{});

  BindParameterConstructor(attributeMatrixSelectionParameter);

  BindParameterConstructor(boolParameter);

  BindParameterConstructor(calculatorParameter);

  choicesParameter.def(py::init<const std::string&, const std::string&, const std::string&, ChoicesParameter::ValueType, const ChoicesParameter::ChoicesType&>(), "name"_a, "human_name"_a,
                       "help_text"_a, "default_value"_a, "choices"_a);

  BindParameterConstructor(dataGroupCreationParameter);

  dataGroupSelectionParameter.def(
      py::init<const std::string&, const std::string&, const std::string&, const DataGroupSelectionParameter::ValueType&, const DataGroupSelectionParameter::AllowedTypeSetType&>(), "name"_a,
      "human_name"_a, "help_text"_a, "default_value"_a, "allowed_types"_a);

  BindParameterConstructor(dataObjectNameParameter);

  BindParameterConstructor(dataPathSelectionParameter);

  BindParameterConstructor(dataStoreFormatParameter);

  BindParameterConstructor(dataTypeParameter);

  BindParameterConstructor(dream3dImportParameter);

  dynamicTableParameter.def(py::init<const std::string&, const std::string&, const std::string&, const DynamicTableParameter::ValueType&, const DynamicTableInfo&>(), "name"_a, "human_name"_a,
                            "help_text"_a, "default_value"_a, "table_info"_a);
  dynamicTableParameter.def(py::init<const std::string&, const std::string&, const std::string&, const DynamicTableInfo&>(), "name"_a, "human_name"_a, "help_text"_a, "table_info"_a);

  BindParameterConstructor(ensembleInfoParameter);

  fileSystemPathParameter.def(py::init<const std::string&, const std::string&, const std::string&, const FileSystemPathParameter::ValueType&, const FileSystemPathParameter::ExtensionsType&,
                                       FileSystemPathParameter::PathType, bool>(),
                              "name"_a, "human_name"_a, "help_text"_a, "default_value"_a, "extensions_type"_a, "path_type"_a, "accept_all_extensions"_a = false);

  BindParameterConstructor(computeColorTableParameter);

  BindParameterConstructor(generatedFileListParameter);

  geometrySelectionParameter.def(
      py::init<const std::string&, const std::string&, const std::string&, const GeometrySelectionParameter::ValueType&, const GeometrySelectionParameter::AllowedTypeSetType&>(), "name"_a,
      "human_name"_a, "help_text"_a, "default_value"_a, "allowed_types"_a);

  BindParameterConstructor(importTextDataParameter);

  BindParameterConstructor(importHDF5DatasetParameter);

  multiArraySelectionParameter.def(py::init(&MakePythonMultiArraySelectionParameter), "name"_a, "human_name"_a, "help_text"_a, "default_value"_a, "allowed_types"_a, "allowed_data_types"_a,
                                   "required_comps"_a = MultiArraySelectionParameter::AllowedComponentShapesType{});
  multiArraySelectionParameter.def(py::init(&MakePythonMultiArraySelectionParameter), "name"_a, "human_name"_a, "help_text"_a, "default_value"_a, "allowed_array_types"_a, "allowed_data_types"_a,
                                   "required_comps"_a = MultiArraySelectionParameter::AllowedComponentShapesType{});

  BindParameterConstructor(multiPathSelectionParameter);

  neighborListSelectionParameter.def(
      py::init<const std::string&, const std::string&, const std::string&, const NeighborListSelectionParameter::ValueType&, const NeighborListSelectionParameter::AllowedTypeSetType&>(), "name"_a,
      "human_name"_a, "help_text"_a, "default_value"_a, "allowed_types"_a);

  BindParameterConstructor(numericTypeParameter);

  BindParameterConstructor(stringParameter);

  py::class_<IFilter /*, PyFilter*/> filter(mod, "IFilter");

  py::class_<IFilter::Message> filterMessage(filter, "Message");

  py::enum_<IFilter::Message::Type> filterMessageType(filterMessage, "Type");
  filterMessageType.value("Info", IFilter::Message::Type::Info);
  filterMessageType.value("Debug", IFilter::Message::Type::Debug);
  filterMessageType.value("Progress", IFilter::Message::Type::Progress);
  filterMessageType.value("Warning", IFilter::Message::Type::Warning);
  filterMessageType.value("Error", IFilter::Message::Type::Error);

  filterMessage.def(py::init<>());
  filterMessage.def(py::init<IFilter::Message::Type, const std::string&>());
  filterMessage.def(py::init([](IFilter::Message::Type type, std::string message, int32 progress) { return IFilter::Message{.type = type, .message = std::move(message), .progress = progress}; }),
                    "type"_a, "message"_a, "progress"_a);
  filterMessage.def_readwrite("type", &IFilter::Message::type);
  filterMessage.def_readwrite("message", &IFilter::Message::message);
  filterMessage.def_readwrite("progress", &IFilter::Message::progress);

  // Progress information now lives on Message itself, so ProgressMessage is no longer a distinct
  // type. This factory keeps the IFilter.ProgressMessage(message, progress) call shape working.
  filter.def_static(
      "ProgressMessage", [](std::string message, int32 progress) { return IFilter::Message{.type = IFilter::Message::Type::Progress, .message = std::move(message), .progress = progress}; },
      "message"_a, "progress"_a);

  py::class_<IFilter::MessageHandler> messageHandler(filter, "MessageHandler");
  messageHandler.def(py::init<>());
  messageHandler.def_readwrite("callback", &IFilter::MessageHandler::m_callback);
  messageHandler.def("send_message", [](const IFilter::MessageHandler& self, const IFilter::Message& message) { self.sendMessage(message); }, "message"_a);
  messageHandler.def("send_info_message", [](const IFilter::MessageHandler& self, std::string message) { self.sendInfoMessage(std::move(message)); }, "message"_a);
  messageHandler.def("send_debug_message", [](const IFilter::MessageHandler& self, std::string message) { self.sendDebugMessage(std::move(message)); }, "message"_a);
  messageHandler.def("send_warning_message", [](const IFilter::MessageHandler& self, std::string message) { self.sendWarningMessage(std::move(message)); }, "message"_a);
  messageHandler.def("send_error_message", [](const IFilter::MessageHandler& self, std::string message) { self.sendErrorMessage(std::move(message)); }, "message"_a);
  messageHandler.def(
      "send_progress_message", [](const IFilter::MessageHandler& self, std::string message, int32 percent) { self.sendProgressMessage(std::move(message), percent); }, "message"_a, "percent"_a);
  messageHandler.def(
      "send_progress_count",
      [](const IFilter::MessageHandler& self, std::string label, usize current, usize max, const std::string& detail) { self.sendProgressCount(std::move(label), current, max, detail); }, "label"_a,
      "current"_a, "max"_a, "detail"_a = std::string{});
  messageHandler.def(
      "send_progress_percent",
      [](const IFilter::MessageHandler& self, std::string label, usize current, usize max, int32 decimals, const std::string& detail) {
        self.sendProgressPercent(std::move(label), current, max, decimals, detail);
      },
      "label"_a, "current"_a, "max"_a, "decimals"_a = 2, "detail"_a = std::string{});
  messageHandler.def("__call__", [](const IFilter::MessageHandler& self, const IFilter::Message& message) { self.sendMessage(message); });

  py::class_<IFilter::PreflightValue> preflightValue(filter, "PreflightValue");
  preflightValue.def(py::init<>());
  preflightValue.def(py::init<std::string, std::string>(), "name"_a, "value"_a);
  preflightValue.def_readwrite("name", &IFilter::PreflightValue::name);
  preflightValue.def_readwrite("value", &IFilter::PreflightValue::value);

  py::class_<IFilter::PreflightResult> preflightResult(filter, "PreflightResult");
  preflightResult.def(py::init<>());
  preflightResult.def(py::init<>([](std::optional<OutputActions> outputActions_, std::optional<std::vector<Error>> errors, std::optional<std::vector<Warning>> warnings,
                                    std::optional<std::vector<IFilter::PreflightValue>> preflightValues) {
                        IFilter::PreflightResult newPreflightResult{};
                        if(outputActions_.has_value() && errors.has_value())
                        {
                          throw std::invalid_argument("IFilter.PreflightResult cannot be constructed with both output_actions and errors set");
                        }
                        if(outputActions_.has_value())
                        {
                          newPreflightResult.output_actions = {std::move(*outputActions_)};
                        }
                        if(errors.has_value())
                        {
                          newPreflightResult.output_actions = {nonstd::make_unexpected(std::move(*errors))};
                        }
                        if(warnings.has_value())
                        {
                          newPreflightResult.output_actions.warnings() = std::move(*warnings);
                        }
                        if(preflightValues.has_value())
                        {
                          newPreflightResult.output_values = std::move(*preflightValues);
                        }
                        return newPreflightResult;
                      }),
                      "output_actions"_a = py::none(), "errors"_a = py::none(), "warnings"_a = py::none(), "preflight_values"_a = py::none());
  preflightResult.def("set_errors", [](IFilter::PreflightResult& self, std::vector<Error> errors) { self.output_actions.expected = nonstd::make_unexpected(std::move(errors)); });
  // preflightResult.def_readwrite("output_actions", &IFilter::PreflightResult::outputActions);
  preflightResult.def("get_result", [](IFilter::PreflightResult& self) {
    if(self.output_actions.valid())
    {
      return std::vector<Error>{};
    }
    return self.output_actions.errors();
  });
  preflightResult.def_readwrite("output_values", &IFilter::PreflightResult::output_values);

  py::class_<IFilter::ExecuteResult> executeResult(filter, "ExecuteResult");
  executeResult.def(py::init<>());
  executeResult.def_property_readonly("errors", [](const IFilter::ExecuteResult& self) {
    if(self.result.valid())
    {
      return ErrorCollectionType{};
    }
    return self.result.errors();
  });
  executeResult.def_property_readonly("warnings", [](const IFilter::ExecuteResult& self) { return self.result.warnings(); });
  executeResult.def("__bool__", [](const IFilter::ExecuteResult& self) { return self.result.valid(); });
  executeResult.def("__repr__", [](const IFilter::ExecuteResult& self) {
    return fmt::format("<simplnx.IFilter.ExecuteResult(errors=[{}], warnings=[{}])>", fmt::join(self.result.valid() ? ErrorCollectionType{} : self.result.errors(), ", "),
                       fmt::join(self.result.warnings(), ", "));
  });

  filter.def("name", &IFilter::name);
  filter.def("uuid", &IFilter::uuid);
  filter.def("human_name", &IFilter::humanName);
  filter.def("parameters", &IFilter::parameters);
  filter.def("parameters_version", &IFilter::parametersVersion);
  filter.def("preflight2", [internalsPtr](const IFilter& self, DataStructure& dataStructure_, const py::kwargs& kwargs) {
    Arguments convertedArgs = ConvertDictToArgs(*internalsPtr, self.parameters(), kwargs);
    py::gil_scoped_release releaseGIL{};
    IFilter::PreflightResult filterPreflightResult = self.preflight(dataStructure_, convertedArgs, CreatePyMessageHandler());
    return filterPreflightResult;
  });
  filter.def(
      "execute2",
      [internalsPtr](const IFilter& self, DataStructure& dataStructure_, const py::kwargs& kwargs) {
        Arguments convertedArgs = ConvertDictToArgs(*internalsPtr, self.parameters(), kwargs);
        py::gil_scoped_release releaseGIL{};
        IFilter::ExecuteResult filterExecuteResult = self.execute(dataStructure_, convertedArgs, nullptr, CreatePyMessageHandler());
        return filterExecuteResult;
      },
      "data_structure"_a, "Executes the filter");

  py::class_<Pipeline, AbstractPipelineNode, std::shared_ptr<Pipeline>> pipeline(mod, "Pipeline");
  pipeline.def(py::init<const std::string&>(), "name"_a = std::string("Untitled Pipeline"));
  pipeline.def_static(
      "from_file",
      [](const std::filesystem::path& path) {
        Result<Pipeline> pipelineResult = Pipeline::FromFile(path);
        if(pipelineResult.invalid())
        {
          throw std::runtime_error(fmt::format("Errors={}", pipelineResult.errors()));
        }
        return pipelineResult.value();
      },
      "path"_a);
  pipeline.def(
      "to_file",
      [](const Pipeline& self, const std::filesystem::path& path) {
        nlohmann::json pipelineJson = self.toJson();
        std::ofstream file(path);
        if(!file.is_open())
        {
          throw std::runtime_error(fmt::format("Failed to open '{}'", path.string()));
        }
        file << pipelineJson.dump(2) << "\n";
        file.flush();
        if(!file)
        {
          throw std::runtime_error(fmt::format("Failed to write pipeline json to '{}'", path.string()));
        }
      },
      "path"_a);
  pipeline.def_property("name", &Pipeline::getName, &Pipeline::setName);
  pipeline.def("execute", &ExecutePipeline);
  pipeline.def("__getitem__", [](Pipeline& self, Pipeline::index_type index) { return self.at(index); }, py::return_value_policy::reference_internal);
  pipeline.def("__len__", &Pipeline::size);
  pipeline.def("size", &Pipeline::size);
  pipeline.def("__iter__", [](Pipeline& self) { return py::make_iterator(self.begin(), self.end()); }, py::keep_alive<0, 1>());
  pipeline.def(
      "insert",
      [internalsPtr](Pipeline& self, Pipeline::index_type index, const IFilter& filter_, const py::dict& args) {
        self.insertAt(index, filter_.clone(), ConvertDictToArgs(*internalsPtr, filter_.parameters(), args));
      },
      "index"_a, "filter"_a, "args"_a = py::dict());
  pipeline.def(
      "append",
      [internalsPtr](Pipeline& self, const IFilter& filter_, const py::dict& args) { self.insertAt(self.size(), filter_.clone(), ConvertDictToArgs(*internalsPtr, filter_.parameters(), args)); },
      "filter"_a, "args"_a = py::dict());
  pipeline.def("clear", &Pipeline::clear);
  pipeline.def("remove", &Pipeline::removeAt, "index"_a);

  pipelineFilter.def("get_args", [internalsPtr](PipelineFilter& self) { return ConvertArgsToDict(*internalsPtr, self.getParameters(), self.getArguments()); });
  pipelineFilter.def("set_args", [internalsPtr](PipelineFilter& self, py::dict& args) { self.setArguments(ConvertDictToArgs(*internalsPtr, self.getParameters(), args)); }, "args"_a);
  pipelineFilter.def("get_filter", [](PipelineFilter& self) { return self.getFilter(); }, py::return_value_policy::reference_internal);
  pipelineFilter.def(
      "name",
      [](const PipelineFilter& self) {
        const IFilter* filterPtr = self.getFilter();
        if(filterPtr == nullptr)
        {
          throw std::runtime_error("PipelineFilter doesn't contain a filter (nullptr)");
        }
        return filterPtr->name();
      },
      "Returns the C++ name of the filter");
  pipelineFilter.def(
      "human_name",
      [](const PipelineFilter& self) {
        const IFilter* filterPtr = self.getFilter();
        if(filterPtr == nullptr)
        {
          throw std::runtime_error("PipelineFilter doesn't contain a filter (nullptr)");
        }
        return filterPtr->humanName();
      },
      "Returns the human facing name of the filter");
  pipelineFilter.def_property("comments", &PipelineFilter::getComments, &PipelineFilter::setComments);
  pipelineFilter.def("update_arg", [internalsPtr](PipelineFilter& self, const std::string& key, py::handle value) {
    Uuid paramUuid = self.getParameters().at(key)->uuid();
    std::any convertedValue = internalsPtr->at(paramUuid).from_py_object_func(value);
    Arguments args = self.getArguments();
    args.insertOrAssign(key, std::move(convertedValue));
    self.setArguments(args);
  });

  py::class_<PyFilter, IFilter> pyFilter(mod, "PyFilter");
  pyFilter.def(py::init<>([](py::object object) { return std::make_unique<PyFilter>(std::move(object)); }));

  // Register conversions after their value types and before their filters.
  // This order lets filter binding generate the correct Python signatures.

  internalsPtr->addConversion<ArrayCreationParameter>();
  internalsPtr->addConversion<ArraySelectionParameter>();
  internalsPtr->addConversion<ArrayThresholdsParameter>();
  internalsPtr->addConversion<AttributeMatrixSelectionParameter>();
  internalsPtr->addConversion<BoolParameter>();
  internalsPtr->addConversion<CalculatorParameter>();
  internalsPtr->addConversion<CropGeometryParameter>();
  internalsPtr->addConversion<ChoicesParameter>();
  internalsPtr->addConversion<DataGroupCreationParameter>();
  internalsPtr->addConversion<DataGroupSelectionParameter>();
  internalsPtr->addConversion<DataObjectNameParameter>();
  internalsPtr->addConversion<DataPathSelectionParameter>();
  internalsPtr->addConversion<DataStoreFormatParameter>();
  internalsPtr->addConversion<DataTypeParameter>();
  internalsPtr->addConversion<Dream3dImportParameter>();
  internalsPtr->addConversion<DynamicTableParameter>();
  internalsPtr->addConversion<EnsembleInfoParameter>();
  internalsPtr->addConversion<FileSystemPathParameter>();
  internalsPtr->addConversion<CreateColorMapParameter>();
  internalsPtr->addConversion<GeneratedFileListParameter>();
  internalsPtr->addConversion<GeometrySelectionParameter>();
  internalsPtr->addConversion<ReadCSVFileParameter>();
  internalsPtr->addConversion<ReadHDF5DatasetParameter>();
  internalsPtr->addConversion<MultiArraySelectionParameter>();
  internalsPtr->addConversion<MultiPathSelectionParameter>();
  internalsPtr->addConversion<NeighborListSelectionParameter>();
  internalsPtr->addConversion<Int8ParameterType>();
  internalsPtr->addConversion<UInt8ParameterType>();
  internalsPtr->addConversion<Int16ParameterType>();
  internalsPtr->addConversion<UInt16ParameterType>();
  internalsPtr->addConversion<Int32ParameterType>();
  internalsPtr->addConversion<UInt32ParameterType>();
  internalsPtr->addConversion<Int64ParameterType>();
  internalsPtr->addConversion<UInt64ParameterType>();
  internalsPtr->addConversion<Float32ParameterType>();
  internalsPtr->addConversion<Float64ParameterType>();
  internalsPtr->addConversion<NumericTypeParameter>();
  internalsPtr->addConversion<StringParameter>();
  internalsPtr->addConversion<VectorInt8ParameterType>();
  internalsPtr->addConversion<VectorUInt8ParameterType>();
  internalsPtr->addConversion<VectorInt16ParameterType>();
  internalsPtr->addConversion<VectorUInt16ParameterType>();
  internalsPtr->addConversion<VectorInt32ParameterType>();
  internalsPtr->addConversion<VectorUInt32ParameterType>();
  internalsPtr->addConversion<VectorInt64ParameterType>();
  internalsPtr->addConversion<VectorUInt64ParameterType>();
  internalsPtr->addConversion<VectorFloat32ParameterType>();
  internalsPtr->addConversion<VectorFloat64ParameterType>();

  SimplnxCore::BindFilters(mod, *internalsPtr);

  mod.def("get_all_data_types", &GetAllDataTypes);
  mod.def("get_all_array_types", &GetAllArrayTypes);
  mod.def("get_data_array_only_types", &GetDataArrayOnlyTypes);
  mod.def("get_numeric_array_types", &GetNumericArrayTypes);

  mod.def("convert_numeric_type_to_data_type", &ConvertNumericTypeToDataType);
  mod.def("convert_data_type_to_numeric_type", &ConvertDataTypeToNumericType);

  mod.def("get_all_registered_filters", [internalsPtr]() {
    std::vector<py::type> pyFilterList;

    const FilterList* filterListPtr = internalsPtr->getApp()->getFilterList();
    if(filterListPtr == nullptr)
    {
      throw std::runtime_error("The FilterList for simplnx does not exist");
    }

    FilterList::FilterContainerType filterHandles = filterListPtr->getFilterHandles();

    for(const FilterHandle& handle : filterHandles)
    {
      py::object filterObject = py::cast(filterListPtr->createFilter(handle.getFilterId()));
      py::type filterType = py::type::of(filterObject);
      pyFilterList.push_back(filterType);
    }

    return pyFilterList;
  });

  mod.def("get_filters", [corePluginPtr]() {
    auto filterHandles = corePluginPtr->getFilterHandles();
    std::vector<py::type> filterList;
    for(const auto& handle : filterHandles)
    {
      py::object filterObject = py::cast(corePluginPtr->createFilter(handle.getFilterId()));
      py::type filterType = py::type::of(filterObject);
      filterList.push_back(filterType);
    }
    return filterList;
  });

  mod.def("test_filter", [](const IFilter& filter_) { return py::make_tuple(filter_.uuid(), filter_.name(), filter_.humanName(), filter_.className(), filter_.defaultTags()); });

  mod.def("load_python_plugin", [internalsPtr](py::module_& mod_) { internalsPtr->loadPythonPlugin(mod_); });

  mod.def("get_python_plugins", [internalsPtr]() {
    auto plugins = internalsPtr->getPythonPlugins();
    std::vector<std::shared_ptr<AbstractPlugin>> abstractPlugins(plugins.cbegin(), plugins.cend());
    return abstractPlugins;
  });

  mod.def("get_python_filter_ids", [internalsPtr]() {
    auto plugins = internalsPtr->getPythonPlugins();
    std::vector<Uuid> ids;
    for(const auto& plugin : plugins)
    {
      auto handles = plugin->getFilterHandles();
      for(const auto& handle : handles)
      {
        ids.push_back(handle.getFilterId());
      }
    }
    return ids;
  });

  mod.def("reload_python_plugins", [internalsPtr]() { internalsPtr->reloadPythonPlugins(); });
  mod.def("unload_python_plugins", [internalsPtr]() { internalsPtr->unloadPythonPlugins(); });

  py::class_<ManualImportFinder> manualImportFinder(mod, "ManualImportFinder");
  manualImportFinder.def(py::init<>());
  manualImportFinder.def("find_spec", &ManualImportFinder::findSpec, "fullname"_a, "path"_a = py::none(), "target"_a = py::none());
  manualImportFinder.def("insert", &ManualImportFinder::insert, "path"_a);
  manualImportFinder.def("remove_path", &ManualImportFinder::removePath, "path"_a);
  manualImportFinder.def("remove_module", &ManualImportFinder::removeModule, "mod_name"_a);
  manualImportFinder.def("clear", &ManualImportFinder::clear);
  manualImportFinder.def("contains_path", &ManualImportFinder::containsPath, "path"_a);
  manualImportFinder.def("contains_module", &ManualImportFinder::containsModule, "mod_name"_a);

  // These helper bindings create common geometry objects through their filters.
  mod.def(
      "create_image_geometry",
      [](DataStructure& ds, const DataPath& geometryPath, const std::vector<uint64>& dims, const std::vector<float32>& origin, const std::vector<float32>& spacing,
         const std::string& cellAttrMatrixName) {
        CreateGeometryFilter geometryFilter;
        Arguments args;

        args.insertOrAssign(CreateGeometryFilter::k_GeometryType_Key, std::make_any<ChoicesParameter::ValueType>(CreateGeometryFilter::k_ImageGeometry));
        args.insertOrAssign(CreateGeometryFilter::k_GeometryPath_Key, std::make_any<DataPath>(geometryPath));
        args.insertOrAssign(CreateGeometryFilter::k_Dimensions_Key, std::make_any<VectorUInt64ParameterType::ValueType>(dims));
        args.insertOrAssign(CreateGeometryFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(origin));
        args.insertOrAssign(CreateGeometryFilter::k_Spacing_Key, std::make_any<VectorFloat32ParameterType::ValueType>(spacing));
        args.insertOrAssign(CreateGeometryFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(cellAttrMatrixName));

        // Return the filter Result so Python receives geometry metadata validation errors.
        return geometryFilter.execute(ds, args).result;
      },
      "data_structure"_a, "geometry_path"_a, "dimensions"_a, "origin"_a, "spacing"_a, "cell_attr_matrix_name"_a = "Cell Data");

  mod.def(
      "create_rect_grid_geometry",
      [](DataStructure& ds, const DataPath& geometryPath, const DataPath& xBoundsPath, const DataPath& yBoundsPath, const DataPath& zBoundsPath, const std::string& cellAttrMatrixName,
         ArrayHandlingType arrayHandling) {
        CreateGeometryFilter geometryFilter;
        Arguments args;

        args.insertOrAssign(CreateGeometryFilter::k_GeometryType_Key, std::make_any<ChoicesParameter::ValueType>(CreateGeometryFilter::k_RectGridGeometry));
        args.insertOrAssign(CreateGeometryFilter::k_GeometryPath_Key, std::make_any<DataPath>(geometryPath));
        args.insertOrAssign(CreateGeometryFilter::k_XBoundsPath_Key, std::make_any<DataPath>(xBoundsPath));
        args.insertOrAssign(CreateGeometryFilter::k_YBoundsPath_Key, std::make_any<DataPath>(yBoundsPath));
        args.insertOrAssign(CreateGeometryFilter::k_ZBoundsPath_Key, std::make_any<DataPath>(zBoundsPath));
        args.insertOrAssign(CreateGeometryFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(cellAttrMatrixName));
        args.insertOrAssign(CreateGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(arrayHandling)));

        IFilter::ExecuteResult geometryResult = geometryFilter.execute(ds, args);
        return geometryResult.result;
      },
      "data_structure"_a, "geometry_path"_a, "x_bounds_path"_a, "y_bounds_path"_a, "z_bounds_path"_a, "cell_attr_matrix_name"_a = "Cell Data", "array_handling"_a = ArrayHandlingType::Copy);

  mod.def(
      "create_vertex_geometry",
      [](DataStructure& ds, const DataPath& geometryPath, const DataPath& verticesPath, const std::string& vertexAttrMatrixName, ArrayHandlingType arrayHandling) {
        CreateGeometryFilter geometryFilter;
        Arguments args;

        args.insertOrAssign(CreateGeometryFilter::k_GeometryType_Key, std::make_any<ChoicesParameter::ValueType>(CreateGeometryFilter::k_VertexGeometry));
        args.insertOrAssign(CreateGeometryFilter::k_GeometryPath_Key, std::make_any<DataPath>(geometryPath));
        args.insertOrAssign(CreateGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(arrayHandling)));
        args.insertOrAssign(CreateGeometryFilter::k_VertexListPath_Key, std::make_any<DataPath>(verticesPath));
        args.insertOrAssign(CreateGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(vertexAttrMatrixName));

        IFilter::ExecuteResult geometryResult = geometryFilter.execute(ds, args);
        return geometryResult.result;
      },
      "data_structure"_a, "geometry_path"_a, "vertices_path"_a, "vertex_attr_matrix_name"_a = "Vertex Data", "array_handling"_a = ArrayHandlingType::Copy);

  mod.def(
      "create_edge_geometry",
      [](DataStructure& ds, const DataPath& geometryPath, const DataPath& verticesPath, const DataPath& edgeListPath, const std::string& vertexAttrMatrixName, const std::string& edgeAttrMatrixName,
         ArrayHandlingType arrayHandling) {
        CreateGeometryFilter geometryFilter;
        Arguments args;

        args.insertOrAssign(CreateGeometryFilter::k_GeometryType_Key, std::make_any<ChoicesParameter::ValueType>(CreateGeometryFilter::k_EdgeGeometry));
        args.insertOrAssign(CreateGeometryFilter::k_GeometryPath_Key, std::make_any<DataPath>(geometryPath));
        args.insertOrAssign(CreateGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(arrayHandling)));
        args.insertOrAssign(CreateGeometryFilter::k_VertexListPath_Key, std::make_any<DataPath>(verticesPath));
        args.insertOrAssign(CreateGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(vertexAttrMatrixName));
        args.insertOrAssign(CreateGeometryFilter::k_EdgeListPath_Key, std::make_any<DataPath>(edgeListPath));
        args.insertOrAssign(CreateGeometryFilter::k_EdgeAttributeMatrixName_Key, std::make_any<std::string>(edgeAttrMatrixName));

        IFilter::ExecuteResult geometryResult = geometryFilter.execute(ds, args);
        return geometryResult.result;
      },
      "data_structure"_a, "geometry_path"_a, "vertices_path"_a, "edge_list_path"_a, "vertex_attr_matrix_name"_a = "Vertex Data", "edge_attr_matrix_name"_a = "Edge Data",
      "array_handling"_a = ArrayHandlingType::Copy);

  mod.def(
      "create_triangle_geometry",
      [](DataStructure& ds, const DataPath& geometryPath, const DataPath& verticesPath, const DataPath& triangleListPath, const std::string& vertexAttrMatrixName,
         const std::string& faceAttrMatrixName, ArrayHandlingType arrayHandling) {
        CreateGeometryFilter geometryFilter;
        Arguments args;

        args.insertOrAssign(CreateGeometryFilter::k_GeometryType_Key, std::make_any<ChoicesParameter::ValueType>(CreateGeometryFilter::k_TriangleGeometry));
        args.insertOrAssign(CreateGeometryFilter::k_GeometryPath_Key, std::make_any<DataPath>(geometryPath));
        args.insertOrAssign(CreateGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(arrayHandling)));
        args.insertOrAssign(CreateGeometryFilter::k_VertexListPath_Key, std::make_any<DataPath>(verticesPath));
        args.insertOrAssign(CreateGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(vertexAttrMatrixName));
        args.insertOrAssign(CreateGeometryFilter::k_TriangleListPath_Key, std::make_any<DataPath>(triangleListPath));
        args.insertOrAssign(CreateGeometryFilter::k_FaceAttributeMatrixName_Key, std::make_any<std::string>(faceAttrMatrixName));

        IFilter::ExecuteResult geometryResult = geometryFilter.execute(ds, args);
        return geometryResult.result;
      },
      "data_structure"_a, "geometry_path"_a, "vertices_path"_a, "triangle_list_path"_a, "vertex_attr_matrix_name"_a = "Vertex Data", "face_attr_matrix_name"_a = "Face Data",
      "array_handling"_a = ArrayHandlingType::Copy);

  mod.def(
      "create_quad_geometry",
      [](DataStructure& ds, const DataPath& geometryPath, const DataPath& verticesPath, const DataPath& quadListPath, const std::string& vertexAttrMatrixName, const std::string& faceAttrMatrixName,
         ArrayHandlingType arrayHandling) {
        CreateGeometryFilter geometryFilter;
        Arguments args;

        args.insertOrAssign(CreateGeometryFilter::k_GeometryType_Key, std::make_any<ChoicesParameter::ValueType>(CreateGeometryFilter::k_QuadGeometry));
        args.insertOrAssign(CreateGeometryFilter::k_GeometryPath_Key, std::make_any<DataPath>(geometryPath));
        args.insertOrAssign(CreateGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(arrayHandling)));
        args.insertOrAssign(CreateGeometryFilter::k_VertexListPath_Key, std::make_any<DataPath>(verticesPath));
        args.insertOrAssign(CreateGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(vertexAttrMatrixName));
        args.insertOrAssign(CreateGeometryFilter::k_QuadrilateralListPath_Key, std::make_any<DataPath>(quadListPath));
        args.insertOrAssign(CreateGeometryFilter::k_FaceAttributeMatrixName_Key, std::make_any<std::string>(faceAttrMatrixName));

        IFilter::ExecuteResult geometryResult = geometryFilter.execute(ds, args);
        return geometryResult.result;
      },
      "data_structure"_a, "geometry_path"_a, "vertices_path"_a, "quad_list_path"_a, "vertex_attr_matrix_name"_a = "Vertex Data", "face_attr_matrix_name"_a = "Quad Data",
      "array_handling"_a = ArrayHandlingType::Copy);

  mod.def(
      "create_tetrahedral_geometry",
      [](DataStructure& ds, const DataPath& geometryPath, const DataPath& verticesPath, const DataPath& tetrahedralListPath, const std::string& vertexAttrMatrixName,
         const std::string& cellAttrMatrixName, ArrayHandlingType arrayHandling) {
        CreateGeometryFilter geometryFilter;
        Arguments args;

        args.insertOrAssign(CreateGeometryFilter::k_GeometryType_Key, std::make_any<ChoicesParameter::ValueType>(CreateGeometryFilter::k_TetGeometry));
        args.insertOrAssign(CreateGeometryFilter::k_GeometryPath_Key, std::make_any<DataPath>(geometryPath));
        args.insertOrAssign(CreateGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(arrayHandling)));
        args.insertOrAssign(CreateGeometryFilter::k_VertexListPath_Key, std::make_any<DataPath>(verticesPath));
        args.insertOrAssign(CreateGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(vertexAttrMatrixName));
        args.insertOrAssign(CreateGeometryFilter::k_TetrahedralListPath_Key, std::make_any<DataPath>(tetrahedralListPath));
        args.insertOrAssign(CreateGeometryFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(cellAttrMatrixName));

        IFilter::ExecuteResult geometryResult = geometryFilter.execute(ds, args);
        return geometryResult.result;
      },
      "data_structure"_a, "geometry_path"_a, "vertices_path"_a, "tetrahedral_list_path"_a, "vertex_attr_matrix_name"_a = "Vertex Data", "cell_attr_matrix_name"_a = "Cell Data",
      "array_handling"_a = ArrayHandlingType::Copy);

  mod.def(
      "create_hexahedral_geometry",
      [](DataStructure& ds, const DataPath& geometryPath, const DataPath& verticesPath, const DataPath& hexahedralListPath, const std::string& vertexAttrMatrixName,
         const std::string& cellAttrMatrixName, ArrayHandlingType arrayHandling) {
        CreateGeometryFilter geometryFilter;
        Arguments args;

        args.insertOrAssign(CreateGeometryFilter::k_GeometryType_Key, std::make_any<ChoicesParameter::ValueType>(CreateGeometryFilter::k_HexGeometry));
        args.insertOrAssign(CreateGeometryFilter::k_GeometryPath_Key, std::make_any<DataPath>(geometryPath));
        args.insertOrAssign(CreateGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(arrayHandling)));
        args.insertOrAssign(CreateGeometryFilter::k_VertexListPath_Key, std::make_any<DataPath>(verticesPath));
        args.insertOrAssign(CreateGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(vertexAttrMatrixName));
        args.insertOrAssign(CreateGeometryFilter::k_HexahedralListPath_Key, std::make_any<DataPath>(hexahedralListPath));
        args.insertOrAssign(CreateGeometryFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(cellAttrMatrixName));

        IFilter::ExecuteResult geometryResult = geometryFilter.execute(ds, args);
        return geometryResult.result;
      },
      "data_structure"_a, "geometry_path"_a, "vertices_path"_a, "hexahedral_list_path"_a, "vertex_attr_matrix_name"_a = "Vertex Data", "cell_attr_matrix_name"_a = "Cell Data",
      "array_handling"_a = ArrayHandlingType::Copy);

  mod.def("append_to_dream3d_file", &dream3d::AppendFile, "path"_a, "data_structure"_a, "data_path"_a);
}
