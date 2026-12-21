#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyListStore.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataStoreFormatResolver.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CopyArrayInstanceAction.hpp"
#include "simplnx/Filter/Actions/CopyDataObjectExcludingAction.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Filter/Actions/MoveDataAction.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <array>
#include <catch2/catch.hpp>
#include <limits>

using namespace nx::core;

namespace
{
class RecordingResolver final : public IDataStoreFormatResolver
{
public:
  std::string resolveFormat(const DataStructure& /*data*/, const DataPath& path, DataType /*type*/, uint64 bytes) const override
  {
    requests.emplace_back(path, bytes);
    if(requests.size() == fail_at)
    {
      throw std::runtime_error("Simulated selection failure");
    }
    return Preferences::k_InMemoryFormat.str();
  }
  mutable std::vector<std::pair<DataPath, uint64>> requests;
  usize fail_at = 0;
};
} // namespace

TEST_CASE("simplnx::DeferredTuples: cloned actions preserve metadata and initialize only in execution", "[simplnx][DeferredTuples]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  const usize rows = GENERATE(usize{0}, usize{1}, usize{5});
  DataStructure data;
  auto resolver = std::make_shared<RecordingResolver>();
  data.setFormatResolver(resolver);
  const auto shape = TupleShapeType::ExecutionDependent();
  const DataPath matrixPath({"Features"});
  const DataPath numberPath({"Features", "Values"});
  const DataPath namePath({"Features", "Names"});
  const DataPath listPath({"Features", "Lists"});
  const CreateAttributeMatrixAction matrix(matrixPath, shape);
  const CreateArrayAction values(DataType::int32, shape, {2}, numberPath, "", "17");
  const CreateStringArrayAction names(shape, namePath, "sample");
  const CreateNeighborListAction lists(DataType::int32, shape, listPath);
  for(const auto* actionPtr : std::array<const IDataAction*, 4>{&matrix, &values, &names, &lists})
  {
    const auto result = actionPtr->clone()->apply(data, mode);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  auto& parent = data.getDataRefAs<AttributeMatrix>(matrixPath);
  auto& numbers = data.getDataRefAs<Int32ArrayType>(numberPath);
  auto& strings = data.getDataRefAs<StringArray>(namePath);
  auto& neighbors = data.getDataRefAs<NeighborList<int32>>(listPath);
  CHECK_FALSE(parent.getNumberOfTuples().has_value());
  CHECK_FALSE(data.getMemoryUsageEstimate().has_value());
  CHECK(numbers.getComponentShape() == ShapeType{2});
  CHECK(numbers.getStoreType() == IDataStore::StoreType::Empty);
  CHECK(strings.isPlaceholder());
  CHECK_THROWS(numbers.at(0));
  CHECK_THROWS(strings.at(0));
  CHECK_THROWS(neighbors.getStore()->at(0));
  CHECK(resolver->requests.empty());
  const DataStructure earlier(data);
  auto resized = parent.resizeTuples({rows});
  SIMPLNX_RESULT_REQUIRE_VALID(resized);
  CHECK(RequireTupleCount(parent.getNumberOfTuples()) == rows);
  for(const auto& path : {numberPath, namePath, listPath})
  {
    const auto& array = data.getDataRefAs<IArray>(path);
    CHECK(array.getTupleShape().compareShape(parent.getShape()) == ShapeComparison::Equal);
    CHECK_FALSE(earlier.getDataRefAs<IArray>(path).getNumberOfTuples().has_value());
  }
  CHECK_FALSE(earlier.getDataRefAs<AttributeMatrix>(matrixPath).getNumberOfTuples().has_value());
  if(mode == IDataAction::Mode::Preflight)
  {
    CHECK(numbers.getStoreType() == IDataStore::StoreType::Empty);
    CHECK(strings.isPlaceholder());
    CHECK(dynamic_cast<EmptyListStore<int32>*>(neighbors.getStore().get()) != nullptr);
    CHECK(resolver->requests.empty());
    return;
  }
  CHECK(numbers.getStoreType() == IDataStore::StoreType::InMemory);
  CHECK_FALSE(strings.isPlaceholder());
  REQUIRE(resolver->requests.size() == 2);
  CHECK(numbers.getSize() == rows * 2);
  for(usize i = 0; i < rows; ++i)
  {
    CHECK(numbers[2 * i] == 17);
    CHECK(numbers[2 * i + 1] == 17);
    CHECK(strings[i] == "sample");
    CHECK(neighbors.getStore()->getListSize(i) == 0);
  }
}

TEST_CASE("simplnx::DeferredTuples: automatic placement waits for the actual path and size", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  auto resolver = std::make_shared<RecordingResolver>();
  data.setFormatResolver(resolver);
  const bool explicitFormat = GENERATE(false, true);
  const DataPath path({"Result"});
  const CreateArrayAction action(DataType::int32, TupleShapeType::ExecutionDependent(), {2}, path, explicitFormat ? Preferences::k_InMemoryFormat.str() : "");
  const auto result = action.apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  auto& array = data.getDataRefAs<Int32ArrayType>(path);
  REQUIRE(resolver->requests.empty());
  CHECK(array.getIDataStoreRef().getPlannedStoreType() == (explicitFormat ? IDataStore::StoreType::InMemory : IDataStore::StoreType::Empty));
  REQUIRE(array.rename("Renamed"));
  REQUIRE(array.resizeTuples({3, 4}).valid());
  REQUIRE(resolver->requests.size() == (explicitFormat ? 0 : 1));
  if(!explicitFormat)
  {
    CHECK(resolver->requests.front().first == DataPath({"Renamed"}));
    CHECK(resolver->requests.front().second == usize{12} * 2 * sizeof(int32));
  }
  CHECK(array[0] == 0);
}

TEST_CASE("simplnx::DeferredTuples: failed second child leaves all outputs unresolved and retryable", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  auto resolver = std::make_shared<RecordingResolver>();
  resolver->fail_at = 2;
  data.setFormatResolver(resolver);
  const auto shape = TupleShapeType::ExecutionDependent();
  const DataPath path({"Group"});
  const CreateAttributeMatrixAction matrix(path, shape);
  const auto created = matrix.apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  auto& parent = data.getDataRefAs<AttributeMatrix>(path);
  for(const auto& name : {"A", "B"})
  {
    const CreateArrayAction action(DataType::int32, shape, {1}, path.createChildPath(name), "", "9");
    auto result = action.apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  const auto failed = parent.resizeTuples({4});
  SIMPLNX_RESULT_REQUIRE_INVALID(failed);
  REQUIRE_FALSE(failed.errors().empty());
  CHECK(failed.errors().front().message.find("Simulated selection failure") != std::string::npos);
  REQUIRE(resolver->requests.size() == 2);
  CHECK_FALSE(parent.getNumberOfTuples().has_value());
  for(const auto& name : {"A", "B"})
  {
    CHECK_FALSE(data.getDataRefAs<IArray>(path.createChildPath(name)).getNumberOfTuples().has_value());
  }
  const auto retry = parent.resizeTuples({4});
  SIMPLNX_RESULT_REQUIRE_VALID(retry);
  for(const auto& name : {"A", "B"})
  {
    CHECK(data.getDataRefAs<Int32ArrayType>(path.createChildPath(name))[3] == 9);
  }
}

TEST_CASE("simplnx::DeferredTuples: copies, moves and aliases keep independent storage plans", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  auto resolver = std::make_shared<RecordingResolver>();
  data.setFormatResolver(resolver);
  const DataPath source({"Source"});
  const DataPath target({"Target"});
  const DataPath output = source.createChildPath("Values");
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  REQUIRE(DataGroup::Create(data, "Source") != nullptr);
  auto* targetPtr = DataGroup::Create(data, "Target");
  REQUIRE(targetPtr != nullptr);
  const CreateArrayAction action(DataType::int32, TupleShapeType::ExecutionDependent(), {1}, output, "", "42");
  auto status = action.apply(data, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(status);
  const DataPath destination({"Copy"});
  auto& values = data.getDataRefAs<Int32ArrayType>(output);
  SECTION("Adding a second path does not change the path passed to the resolver")
  {
    REQUIRE(data.setAdditionalParent(values.getId(), targetPtr->getId()));
    REQUIRE(values.resizeTuples({3}).valid());
    CHECK(data.getData(target.createChildPath("Values")) == &values);
    if(mode == IDataAction::Mode::Execute)
    {
      REQUIRE(resolver->requests.size() == 1);
      CHECK(resolver->requests.front().first == output);
    }
  }
  SECTION("Moving an unresolved declaration follows the new parent")
  {
    const MoveDataAction move(output, target);
    status = move.apply(data, mode);
    SIMPLNX_RESULT_REQUIRE_VALID(status);
    const auto moved = target.createChildPath("Values");
    auto& newValues = data.getDataRefAs<Int32ArrayType>(moved);
    REQUIRE_FALSE(newValues.getNumberOfTuples().has_value());
    REQUIRE(newValues.resizeTuples({3}).valid());
    if(mode == IDataAction::Mode::Execute)
    {
      REQUIRE(resolver->requests.size() == 1);
      CHECK(resolver->requests.front().first == moved);
      CHECK(newValues[2] == 42);
    }
  }
  SECTION("Copying a declaration preserves the initializer and leaves the source unresolved")
  {
    const CopyDataObjectAction copy(output, destination, {destination});
    status = copy.apply(data, mode);
    SIMPLNX_RESULT_REQUIRE_VALID(status);
    auto& independent = data.getDataRefAs<Int32ArrayType>(destination);
    REQUIRE_FALSE(independent.getNumberOfTuples().has_value());
    REQUIRE(independent.resizeTuples({2}).valid());
    CHECK_FALSE(values.getNumberOfTuples().has_value());
    if(mode == IDataAction::Mode::Execute)
    {
      CHECK(independent[1] == 42);
      REQUIRE(resolver->requests.size() == 1);
      CHECK(resolver->requests.front().first == destination);
    }
  }
  SECTION("Copying the layout alone propagates the shape")
  {
    const CopyArrayInstanceAction layout(output, destination);
    status = layout.apply(data, mode);
    SIMPLNX_RESULT_REQUIRE_VALID(status);
    auto& independent = data.getDataRefAs<Int32ArrayType>(destination);
    CHECK_FALSE(independent.getNumberOfTuples().has_value());
    CHECK(independent.getComponentShape() == ShapeType{1});
    REQUIRE(independent.resizeTuples({2}).valid());
    CHECK_FALSE(values.getNumberOfTuples().has_value());
  }
  SECTION("A group copy can exclude a sibling")
  {
    const auto excluded = source.createChildPath("Excluded");
    REQUIRE(DataGroup::Create(data, "Excluded", data.getId(source)) != nullptr);
    const CopyDataObjectExcludingAction copy(source, destination, {destination, destination.createChildPath("Values")}, excluded);
    status = copy.apply(data, mode);
    SIMPLNX_RESULT_REQUIRE_VALID(status);
    CHECK_FALSE(data.containsData(destination.createChildPath("Excluded")));
    CHECK_FALSE(data.getDataRefAs<IArray>(destination.createChildPath("Values")).getNumberOfTuples().has_value());
  }
  if(mode == IDataAction::Mode::Preflight)
  {
    CHECK(resolver->requests.empty());
  }
}

TEST_CASE("simplnx::DeferredTuples: validate independent inputs and reject overflow before allocation", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  const auto shape = TupleShapeType::ExecutionDependent();
  const DataPath path({"Values"});
  const CreateArrayAction badValue(DataType::int32, shape, {1}, path, "", "not an integer");
  const auto bad = badValue.apply(data, mode);
  SIMPLNX_RESULT_REQUIRE_INVALID(bad);
  REQUIRE_FALSE(data.containsData(path));
  const auto resolver = std::make_shared<RecordingResolver>();
  data.setFormatResolver(resolver);
  const CreateArrayAction create(DataType::int32, shape, {2}, path);
  const auto created = create.apply(data, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  auto& array = data.getDataRefAs<Int32ArrayType>(path);
  CHECK(array.resizeTuples({std::numeric_limits<usize>::max(), 2}).invalid());
  CHECK(array.resizeTuples({std::numeric_limits<usize>::max()}).invalid());
  CHECK_FALSE(array.getNumberOfTuples().has_value());
  CHECK(resolver->requests.empty());
}

TEST_CASE("simplnx::DeferredTuples: store-only resize cannot complete a declared output", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  const DataPath path({"Values"});
  const auto pending = TupleShapeType::ExecutionDependent();
  const auto mode = IDataAction::Mode::Execute;
  const CreateArrayAction create(DataType::int32, pending, {1}, path, "", "3");
  REQUIRE(create.apply(data, mode).valid());
  auto& array = data.getDataRefAs<Int32ArrayType>(path);
  auto& metadata = array.getIDataStoreRef();
  CHECK(metadata.resizeTuples({4}).invalid());
  CHECK_FALSE(array.getNumberOfTuples().has_value());

  const CreateNeighborListAction makeLists(DataType::int32, pending, DataPath({"Neighbors"}));
  REQUIRE(makeLists.apply(data, mode).valid());
  auto& lists = data.getDataRefAs<NeighborList<int32>>(DataPath({"Neighbors"}));
  CHECK(lists.getIListStoreRef().resizeTuples({4}).invalid());
  CHECK_FALSE(lists.getNumberOfTuples().has_value());

  auto replacement = std::make_shared<DataStore<int32>>(ShapeType{2}, ShapeType{1}, 11);
  const auto installed = array.setDataStore(replacement);
  SIMPLNX_RESULT_REQUIRE_VALID(installed);
  REQUIRE(array.resizeTuples({5}).valid());
  CHECK(array.getDataStore() == replacement.get());
  CHECK(array[0] == 11);
  CHECK(array[4] == 11);
}

TEST_CASE("simplnx::DeferredTuples: a preview transition preserves aliases and earlier values", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  auto* firstPtr = DataGroup::Create(data, "A");
  auto* secondPtr = DataGroup::Create(data, "B");
  REQUIRE(firstPtr != nullptr);
  REQUIRE(secondPtr != nullptr);
  const DataPath first({"A", "Values"});
  const DataPath second({"B", "Values"});
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Values", {7}, {1}, firstPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  (*valuesPtr)[3] = 57;
  REQUIRE(data.setAdditionalParent(valuesPtr->getId(), secondPtr->getId()));
  DataStructure preview(data);
  OutputActions actions;
  actions.appendExecutionDependentPath(first);
  actions.appendExecutionDependentPath(second);
  const auto result = actions.applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  auto& array = preview.getDataRefAs<Int32ArrayType>(second);
  CHECK(preview.getData(first) == &array);
  CHECK_FALSE(array.getNumberOfTuples().has_value());
  REQUIRE(array.resizeTuples({3}).valid());
  CHECK(array.getStoreType() == IDataStore::StoreType::Empty);
  CHECK(RequireTupleCount(valuesPtr->getNumberOfTuples()) == 7);
  CHECK((*valuesPtr)[3] == 57);
}

TEST_CASE("simplnx::DeferredTuples: registering a new output is distinct from linking an independent array", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  const auto pending = TupleShapeType::ExecutionDependent();
  const DataPath path({"Values"});
  const CreateArrayAction action(DataType::int32, pending, {1}, path);
  REQUIRE(action.apply(data, IDataAction::Mode::Preflight).valid());
  auto* matrixPtr = AttributeMatrix::Create(data, "Matrix", pending);
  REQUIRE(matrixPtr != nullptr);
  CHECK_FALSE(data.setAdditionalParent(data.getDataRefAs<IArray>(path).getId(), matrixPtr->getId()));
  CHECK_FALSE(data.containsData(DataPath({"Matrix", "Values"})));
}

TEST_CASE("simplnx::DeferredTuples: shared children require compatible matrix resolutions", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  auto* firstPtr = AttributeMatrix::Create(data, "A", TupleShapeType({7}));
  auto* secondPtr = AttributeMatrix::Create(data, "B", TupleShapeType({7}));
  REQUIRE(firstPtr != nullptr);
  REQUIRE(secondPtr != nullptr);
  const DataPath first({"A", "Values"});
  const DataPath second({"B", "Values"});
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Values", {7}, {1}, firstPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(data.setAdditionalParent(valuesPtr->getId(), secondPtr->getId()));
  const DataStructure earlier(data);
  REQUIRE(data.markTupleShapesExecutionDependent({DataPath({"A"})}).invalid());
  CHECK(RequireTupleCount(valuesPtr->getNumberOfTuples()) == 7);
  REQUIRE(data.markTupleShapesExecutionDependent({DataPath({"A"}), DataPath({"B"})}).valid());
  REQUIRE(firstPtr->resizeTuples({3}).valid());
  REQUIRE(secondPtr->resizeTuples({4}).invalid());
  CHECK_FALSE(secondPtr->getNumberOfTuples().has_value());
  REQUIRE(secondPtr->resizeTuples({3}).valid());
  CHECK(data.getData(first) == data.getData(second));
  CHECK(RequireTupleCount(valuesPtr->getNumberOfTuples()) == 3);
  CHECK(RequireTupleCount(earlier.getDataRefAs<IArray>(first).getNumberOfTuples()) == 7);
}

TEST_CASE("simplnx::DeferredTuples: the destination action controls allocation of a copy", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  const DataPath input({"Input"});
  const DataPath output({"Output"});
  const auto sourceMode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  const auto targetMode = sourceMode == IDataAction::Mode::Preflight ? IDataAction::Mode::Execute : IDataAction::Mode::Preflight;
  const CreateArrayAction source(DataType::int32, TupleShapeType::ExecutionDependent(), {1}, input, "", "8");
  REQUIRE(source.apply(data, sourceMode).valid());
  const CopyDataObjectAction copy(input, output, {output});
  REQUIRE(copy.apply(data, targetMode).valid());
  auto& destination = data.getDataRefAs<Int32ArrayType>(output);
  REQUIRE(destination.resizeTuples({2}).valid());
  CHECK_FALSE(data.getDataRefAs<IArray>(input).getNumberOfTuples().has_value());
  if(targetMode == IDataAction::Mode::Preflight)
  {
    CHECK(destination.getStoreType() == IDataStore::StoreType::Empty);
  }
  else
  {
    REQUIRE(destination.getStoreType() != IDataStore::StoreType::Empty);
    CHECK(destination[1] == 8);
  }
}

TEST_CASE("simplnx::DeferredTuples: an unresolved root survives removal of an additional parent", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  const DataPath path({"Names"});
  const CreateStringArrayAction create(TupleShapeType::ExecutionDependent(), path);
  REQUIRE(create.apply(data, IDataAction::Mode::Execute).valid());
  auto* groupPtr = DataGroup::Create(data, "Temporary");
  REQUIRE(groupPtr != nullptr);
  const auto id = data.getDataRefAs<IArray>(path).getId();
  REQUIRE(data.setAdditionalParent(id, groupPtr->getId()));
  REQUIRE(data.removeData(DataPath({"Temporary"})));
  REQUIRE(data.containsData(path));
  const std::array<DataObject::IdType, 1> ids{id};
  const auto result = data.validateResolvedTupleShapes(ids);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE_FALSE(result.errors().empty());
  CHECK(result.errors().front().message.find("Names") != std::string::npos);
}

TEST_CASE("simplnx::DeferredTuples: unsupported explicit formats cannot select memory silently", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  const auto mode = GENERATE(IDataAction::Mode::Execute, IDataAction::Mode::Preflight);
  const auto pending = TupleShapeType::ExecutionDependent();
  const DataPath path({"Output"});
  const CreateArrayAction values(DataType::int32, pending, {1}, path, "MissingFormat");
  const CreateNeighborListAction lists(DataType::int32, pending, path, "MissingFormat");
  for(const auto* actionPtr : std::array<const IDataAction*, 2>{&values, &lists})
  {
    auto status = actionPtr->apply(data, mode);
    SIMPLNX_RESULT_REQUIRE_INVALID(status);
    CHECK_FALSE(data.containsData(path));
  }
}

TEST_CASE("simplnx::DeferredTuples: pending destinations retain every known placement constraint", "[simplnx][DeferredTuples]")
{
  DataStructure data;
  const DataPath matrixPath({"Table"});
  const auto pending = TupleShapeType::ExecutionDependent();
  auto* matrixPtr = AttributeMatrix::Create(data, "Table", pending);
  REQUIRE(matrixPtr != nullptr);
  auto* threePtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Three", {3}, {1});
  auto* fourPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Four", {4}, {1});
  REQUIRE(threePtr != nullptr);
  REQUIRE(fourPtr != nullptr);
  threePtr->fill(42);
  const DataPath source({"Three"});
  const auto target = matrixPath.createChildPath("Values");
  const CopyDataObjectAction copy(source, target, {target});
  const auto copied = copy.apply(data, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(copied);
  const auto& projected = unit_test::GetRequiredData<Int32ArrayType>(data, target);
  CHECK(projected.getStoreType() == IDataStore::StoreType::Empty);
  CHECK(RequireTupleCount(projected.getNumberOfTuples()) == 3);
  CHECK((*threePtr)[0] == 42);
  const MoveDataAction move(DataPath({"Four"}), matrixPath);
  const auto rejected = move.apply(data, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_INVALID(rejected);
  CHECK(data.getData(DataPath({"Four"})) == fourPtr);
  CHECK_FALSE(data.containsData(matrixPath.createChildPath("Four")));
  CHECK_FALSE(data.setAdditionalParent(threePtr->getId(), matrixPtr->getId()));
}
