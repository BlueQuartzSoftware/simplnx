#include "SimplnxCore/Filters/CopyDataObjectFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/EmptyListStore.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CopyDataObjectAction.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Parameters/MultiPathSelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
const int32 k_TupleDimMismatchWarningCode = -27361;
}

TEST_CASE("SimplnxCore::CopyDataObjectFilter(Valid Execution)", "[SimplnxCore][CopyDataObjectFilter]")
{
  unit_test::LoadPlugins();

  static const DataPath kDataPath1({constants::k_SmallIN100, "Phase Data"});
  static const DataPath kDataPath2({constants::k_SmallIN100, constants::k_EbsdScanData, "Phases"});

  CopyDataObjectFilter filter;
  DataStructure dataStructure = unit_test::CreateDataStructure();
  Arguments args;

  SECTION("Copy to Same Parent")
  {
    args.insert(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>({kDataPath1, kDataPath2}));
    args.insert(CopyDataObjectFilter::k_UseNewParent_Key, std::make_any<bool>(false));
    args.insert(CopyDataObjectFilter::k_NewPathSuffix_Key, std::make_any<std::string>("_COPY"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);

    const auto* path1CopyPtr = dataStructure.getDataAs<DataGroup>(DataPath({constants::k_SmallIN100, "Phase Data_COPY"}));
    const auto* path2CopyPtr = dataStructure.getDataAs<Int32ArrayType>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, "Phases_COPY"}));
    REQUIRE(path1CopyPtr != nullptr);
    REQUIRE(path2CopyPtr != nullptr);
  }
  SECTION("Copy to New Parent")
  {
    static const DataPath kCopyPath({constants::k_SmallIN100});

    args.insert(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>({kDataPath1, kDataPath2}));
    args.insert(CopyDataObjectFilter::k_UseNewParent_Key, std::make_any<bool>(true));
    args.insert(CopyDataObjectFilter::k_NewPath_Key, std::make_any<DataPath>(kCopyPath));
    args.insert(CopyDataObjectFilter::k_NewPathSuffix_Key, std::make_any<std::string>("_COPY"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);

    DataGroup* copiedDataGroupPtr = dataStructure.getDataAs<DataGroup>(kCopyPath.createChildPath(kDataPath1.getTargetName() + "_COPY"));
    Int32ArrayType* copiedArrayPtr = dataStructure.getDataAs<Int32ArrayType>(kCopyPath.createChildPath(kDataPath2.getTargetName() + "_COPY"));
    REQUIRE(copiedDataGroupPtr != nullptr);
    REQUIRE(copiedArrayPtr != nullptr);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CopyDataObjectFilter preserves geometry length units", "[SimplnxCore][CopyDataObjectFilter]")
{
  DataStructure dataStructure;
  const DataPath vertexPath({"Points"});
  const DataPath imagePath({"Image"});
  CreateVertexGeometryAction createPoints(vertexPath, 2, "Vertex Data", VertexGeom::k_SharedVertexListName, IGeometry::LengthUnit::Millimeter);
  auto pointsResult = createPoints.apply(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(pointsResult);
  CreateImageGeometryAction createImage(imagePath, {2, 3, 1}, {0, 0, 0}, {0.5F, 0.5F, 1.0F}, "Cell Data", IGeometry::LengthUnit::Micrometer);
  auto imageResult = createImage.apply(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(imageResult);

  CopyDataObjectFilter filter;
  Arguments args;
  args.insert(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>({vertexPath, imagePath}));
  args.insert(CopyDataObjectFilter::k_NewPathSuffix_Key, std::make_any<std::string>("_COPY"));
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const auto* pointsCopyPtr = dataStructure.getDataAs<VertexGeom>(DataPath({"Points_COPY"}));
  const auto* imageCopyPtr = dataStructure.getDataAs<ImageGeom>(DataPath({"Image_COPY"}));
  REQUIRE(pointsCopyPtr != nullptr);
  REQUIRE(imageCopyPtr != nullptr);
  CHECK(pointsCopyPtr->getUnits() == IGeometry::LengthUnit::Millimeter);
  CHECK(imageCopyPtr->getUnits() == IGeometry::LengthUnit::Micrometer);
}

TEST_CASE("SimplnxCore::CopyDataObjectFilter(Invalid Parameters)", "[SimplnxCore][CopyDataObjectFilter]")
{
  unit_test::LoadPlugins();

  CopyDataObjectFilter filter;
  DataStructure dataStructure = unit_test::CreateDataStructure();
  Arguments args;

  SECTION("Data to be copied does not exist")
  {
    const DataPath dataPath({constants::k_SmallIN100, "Bad Data Foo"});

    args.insert(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>({dataPath}));

    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  }
  SECTION("Same parent copy data suffix is empty")
  {
    const DataPath dataPath({constants::k_SmallIN100, "Phase Data"});
    const DataPath copyPath({constants::k_SmallIN100, constants::k_EbsdScanData});

    args.insert(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>({dataPath}));
    args.insert(CopyDataObjectFilter::k_UseNewParent_Key, std::make_any<bool>(false));
    args.insert(CopyDataObjectFilter::k_NewPathSuffix_Key, std::make_any<std::string>(""));

    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  }
  SECTION("Copy data new parent tuple mismatch")
  {
    AttributeMatrix::Create(dataStructure, "TestAttributeMatrix", TupleShapeType({10, 5, 1}));

    const DataPath dataPath({constants::k_SmallIN100, constants::k_EbsdScanData, "Phases"});
    const DataPath copyPath({"TestAttributeMatrix"});

    args.insert(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>({dataPath}));
    args.insert(CopyDataObjectFilter::k_UseNewParent_Key, std::make_any<bool>(true));
    args.insert(CopyDataObjectFilter::k_NewPath_Key, std::make_any<DataPath>(copyPath));
    args.insert(CopyDataObjectFilter::k_NewPathSuffix_Key, std::make_any<std::string>("_COPY"));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);

    REQUIRE_FALSE(preflightResult.output_actions.warnings().empty());

    bool found = false;
    for(const auto& warning : preflightResult.output_actions.warnings())
    {
      if(warning.code == ::k_TupleDimMismatchWarningCode)
      {
        found = true;
      }
    }

    REQUIRE(found);

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CopyDataObjectFilter: SIMPL Backwards Compatibility", "[SimplnxCore][CopyDataObjectFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "CopyDataObjectFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<CopyDataObjectFilter>::uuid);
  CHECK(args.value<std::string>(CopyDataObjectFilter::k_NewPathSuffix_Key) == "TestName");
}

TEST_CASE("SimplnxCore::CopyDataObject: Child names containing the geometry name are kept", "[SimplnxCore][CopyDataObject]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "A");
  REQUIRE(groupPtr != nullptr);
  auto* childPtr = DataGroup::Create(dataStructure, "A child", groupPtr->getId());
  REQUIRE(childPtr != nullptr);
  auto* arrayPtr =
      Int32ArrayType::Create(dataStructure, "x", data_store_utilities::CreateDataStore<int32>(dataStructure, childPtr->getDataPaths().front().createChildPath("x"), {2}, {1}), childPtr->getId());
  REQUIRE(arrayPtr != nullptr);
  arrayPtr->fill(7);
  CopyDataObjectFilter filter;
  Arguments args;
  args.insertOrAssign(CopyDataObjectFilter::k_DataPath_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{DataPath({"A"})}));
  args.insertOrAssign(CopyDataObjectFilter::k_NewPathSuffix_Key, std::make_any<std::string>("_copy"));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  SECTION("Declared recursive paths keep child names")
  {
    const CopyDataObjectAction* copyActionPtr = nullptr;
    for(const auto& action : preflightResult.output_actions.value().actions)
    {
      const auto* candidatePtr = dynamic_cast<const CopyDataObjectAction*>(action.get());
      if(candidatePtr != nullptr && candidatePtr->path() == DataPath({"A"}))
      {
        copyActionPtr = candidatePtr;
        break;
      }
    }
    REQUIRE(copyActionPtr != nullptr);
    const auto createdPaths = copyActionPtr->getAllCreatedPaths();
    REQUIRE(std::ranges::find(createdPaths, DataPath({"A_copy", "A child"})) != createdPaths.end());
    REQUIRE(std::ranges::find(createdPaths, DataPath({"A_copy", "A child", "x"})) != createdPaths.end());
    REQUIRE(std::ranges::find(createdPaths, DataPath({"A_copy", "A_copy child"})) == createdPaths.end());
  }
  SECTION("Copied objects keep child names")
  {
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(dataStructure.getDataAs<Int32ArrayType>(DataPath({"A_copy", "A child", "x"})) != nullptr);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CopyDataObject: Recursive paths use the new parent", "[SimplnxCore][CopyDataObject]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  auto* oldParentPtr = DataGroup::Create(dataStructure, "OldParent");
  REQUIRE(oldParentPtr != nullptr);
  auto* groupPtr = DataGroup::Create(dataStructure, "A", oldParentPtr->getId());
  REQUIRE(groupPtr != nullptr);
  auto* childPtr = DataGroup::Create(dataStructure, "child", groupPtr->getId());
  REQUIRE(childPtr != nullptr);
  auto* newParentPtr = DataGroup::Create(dataStructure, "NewParent");
  REQUIRE(newParentPtr != nullptr);

  const DataPath sourcePath({"OldParent", "A"});
  const DataPath copiedPath({"NewParent", "A_copy"});
  const DataPath copiedChildPath = copiedPath.createChildPath("child");
  CopyDataObjectFilter filter;
  Arguments args;
  args.insertOrAssign(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>(MultiPathSelectionParameter::ValueType{sourcePath}));
  args.insertOrAssign(CopyDataObjectFilter::k_UseNewParent_Key, true);
  args.insertOrAssign(CopyDataObjectFilter::k_NewPath_Key, std::make_any<DataPath>(DataPath({"NewParent"})));
  args.insertOrAssign(CopyDataObjectFilter::k_NewPathSuffix_Key, std::make_any<std::string>("_copy"));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.value().actions.size() == 1);
  const auto* copyActionPtr = dynamic_cast<const CopyDataObjectAction*>(preflightResult.output_actions.value().actions.front().get());
  REQUIRE(copyActionPtr != nullptr);
  REQUIRE(copyActionPtr->path() == sourcePath);
  REQUIRE(copyActionPtr->newPath() == copiedPath);
  const auto createdPaths = copyActionPtr->getAllCreatedPaths();
  REQUIRE(createdPaths.size() == 2);
  REQUIRE(std::ranges::find(createdPaths, copiedPath) != createdPaths.end());
  REQUIRE(std::ranges::find(createdPaths, copiedChildPath) != createdPaths.end());
  REQUIRE(std::ranges::find(createdPaths, DataPath({"OldParent", "A_copy", "child"})) == createdPaths.end());

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto* copiedGroupPtr = dataStructure.getDataAs<DataGroup>(copiedPath);
  const auto* copiedChildPtr = dataStructure.getDataAs<DataGroup>(copiedChildPath);
  REQUIRE(copiedGroupPtr != nullptr);
  REQUIRE(copiedChildPtr != nullptr);
  REQUIRE(copiedGroupPtr->getId() != groupPtr->getId());
  REQUIRE(copiedChildPtr->getId() != childPtr->getId());
  REQUIRE(dataStructure.getDataAs<DataGroup>(DataPath({"OldParent", "A_copy"})) == nullptr);
  REQUIRE(dataStructure.getDataAs<DataGroup>(DataPath({"OldParent", "A_copy", "child"})) == nullptr);
  REQUIRE(dataStructure.getDataAs<DataGroup>(sourcePath) == groupPtr);
  REQUIRE(dataStructure.getDataAs<DataGroup>(sourcePath.createChildPath("child")) == childPtr);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CopyDataObjectFilter: StringArray copy has independent values", "[SimplnxCore][CopyDataObjectFilter][StringArray]")
{
  DataStructure dataStructure;
  auto* originalPtr = StringArray::CreateWithValues(dataStructure, "Original", {2}, {"a", "b"});
  REQUIRE(originalPtr != nullptr);
  CopyDataObjectFilter filter;
  Arguments args;
  args.insert(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>(MultiPathSelectionParameter::ValueType{DataPath({"Original"})}));
  args.insert(CopyDataObjectFilter::k_UseNewParent_Key, std::make_any<bool>(false));
  args.insert(CopyDataObjectFilter::k_NewPathSuffix_Key, std::make_any<std::string>("_COPY"));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  DataStructure preview(dataStructure);
  auto applyResult = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applyResult);
  CHECK(preview.getDataRefAs<StringArray>(DataPath({"Original_COPY"})).isPlaceholder());

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  auto* copyPtr = dataStructure.getDataAs<StringArray>(DataPath({"Original_COPY"}));
  REQUIRE(copyPtr != nullptr);
  REQUIRE(copyPtr != originalPtr);
  REQUIRE(copyPtr->getTupleShape().copyDimensions() == ShapeType{2});
  REQUIRE(copyPtr->values() == std::vector<std::string>{"a", "b"});
  (*copyPtr)[0] = "z";
  REQUIRE((*copyPtr)[0] == "z");
  REQUIRE((*originalPtr)[0] == "a");
  (*originalPtr)[1] = "y";
  REQUIRE((*originalPtr)[1] == "y");
  REQUIRE((*copyPtr)[1] == "b");
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CopyDataObjectFilter: preflight plans the storage that execution uses for disk-backed arrays", "[SimplnxCore][CopyDataObjectFilter][.OocStoreContract]")
{
  auto& collection = data_store_utilities::GetIOCollection();
  DataStructure dataStructure;
  const ShapeType tuples{2, 3};
  auto numbers = collection.createDataStoreWithType<int32>("HDF5-OOC", tuples, {2});
  auto lists = collection.createListStoreWithType<int32>("HDF5-OOC", tuples);
  REQUIRE(numbers != nullptr);
  REQUIRE(lists != nullptr);
  REQUIRE(numbers->getStoreType() == IDataStore::StoreType::OutOfCore);
  REQUIRE(lists->isOutOfCore());
  numbers->setValue(0, 17);
  lists->setList(0, std::vector<int32>{2, 5});
  REQUIRE(Int32ArrayType::Create(dataStructure, "Numbers", numbers) != nullptr);
  REQUIRE(Int32NeighborListType::Create(dataStructure, "Lists", lists) != nullptr);

  CopyDataObjectFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>(MultiPathSelectionParameter::ValueType{DataPath({"Numbers"}), DataPath({"Lists"})}));
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  DataStructure preview(dataStructure);
  auto result = preflight.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  const auto& plannedNumbers = preview.getDataRefAs<Int32ArrayType>(DataPath({"Numbers_COPY"}));
  const auto& plannedLists = preview.getDataRefAs<Int32NeighborListType>(DataPath({"Lists_COPY"}));
  CHECK(plannedNumbers.getStoreType() == IDataStore::StoreType::Empty);
  CHECK(plannedLists.getIListStoreAs<EmptyListStore<int32>>() != nullptr);
  CHECK(plannedLists.getStore()->isOutOfCore());

  // The destination policy, not the source store, selects the format of a numeric copy.
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto& copiedNumbers = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Numbers_COPY"}));
  CHECK(plannedNumbers.getDataFormat() == copiedNumbers.getDataFormat());
  CHECK(copiedNumbers[0] == 17);
}

TEST_CASE("SimplnxCore::CopyDataObjectFilter: preview into a matrix defers only unknown counts", "[SimplnxCore][CopyDataObjectFilter][TupleShape]")
{
  const bool pendingSource = GENERATE(false, true);
  const bool pendingParent = GENERATE(false, true);
  CAPTURE(pendingSource, pendingParent);
  DataStructure data;
  const DataPath source({"Source", "Values"});
  const DataPath target({"Destination"});
  const auto pending = TupleShapeType::ExecutionDependent();
  REQUIRE(DataGroup::Create(data, "Source") != nullptr);
  auto* aliasPtr = DataGroup::Create(data, "Alias");
  REQUIRE(aliasPtr != nullptr);
  auto* matrixPtr = AttributeMatrix::Create(data, "Destination", pendingParent ? pending : TupleShapeType({4}));
  REQUIRE(matrixPtr != nullptr);
  const CreateArrayAction action(DataType::int32, pendingSource ? pending : TupleShapeType({3}), ShapeType{2}, source);
  const auto setup = action.apply(data, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(setup);
  const auto id = unit_test::GetRequiredData<IArray>(data, source).getId();
  REQUIRE(data.setAdditionalParent(id, aliasPtr->getId()));
  CHECK_FALSE(data.setAdditionalParent(id, matrixPtr->getId()));
  CopyDataObjectFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CopyDataObjectFilter::k_DataPath_Key, std::make_any<MultiPathSelectionParameter::ValueType>({source}));
  args.insertOrAssign(CopyDataObjectFilter::k_UseNewParent_Key, std::make_any<bool>(true));
  args.insertOrAssign(CopyDataObjectFilter::k_NewPath_Key, std::make_any<DataPath>(target));
  args.insertOrAssign(CopyDataObjectFilter::k_NewPathSuffix_Key, std::make_any<std::string>("_copy"));
  const auto destination = target.createChildPath("Values_copy");
  auto preflight = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  DataStructure live(data);
  const auto rejected = preflight.output_actions.value().applyAll(live, IDataAction::Mode::Execute);
  if(pendingSource && pendingParent)
  {
    // A new deferred child may be declared inside its own unresolved matrix.
    SIMPLNX_RESULT_REQUIRE_VALID(rejected);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(rejected);
    CHECK_FALSE(live.containsData(destination));
  }
  CHECK(live.getId(source) == id);
  const auto applied = preflight.output_actions.value().applyAll(data, IDataAction::Mode::Preflight);
  if(!pendingSource && !pendingParent)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(applied);
    CHECK(data.getId(source) == id);
    CHECK_FALSE(data.containsData(destination));
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto& array = unit_test::GetRequiredData<Int32ArrayType>(data, destination);
  CHECK(array.getNumberOfTuples().has_value() == !pendingSource);
  CHECK(array.getNumberOfComponents() == 2);
  CHECK(data.getId(DataPath({"Alias", "Values"})) == id);
  CHECK(matrixPtr->getNumberOfTuples().has_value() == !pendingParent);
  if(pendingParent && pendingSource)
  {
    const auto resolved = matrixPtr->resizeTuples({3});
    SIMPLNX_RESULT_REQUIRE_VALID(resolved);
    CHECK(RequireTupleCount(array.getNumberOfTuples()) == 3);
    CHECK(array.getStoreType() == IDataStore::StoreType::Empty);
    CHECK_FALSE(unit_test::GetRequiredData<Int32ArrayType>(data, source).getNumberOfTuples().has_value());
  }
  CHECK(data.getId(destination) != id);
  CHECK(data.getId(source) == id);
}
