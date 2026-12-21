#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/TetrahedralGeom.hpp"
#include "simplnx/DataStructure/IArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateDataGroupAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Actions/EmptyAction.hpp"
#include "simplnx/Filter/Actions/RenameDataAction.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <functional>
#include <stdexcept>

using namespace nx::core;

namespace
{
const DataPath k_Output({"Output"});

std::unique_ptr<CreateArrayAction> PendingArray(const DataPath& path)
{
  return std::make_unique<CreateArrayAction>(DataType::int32, TupleShapeType::ExecutionDependent(), ShapeType{1}, path);
}

class TupleShapeFilter : public IFilter
{
public:
  using ExecuteType = std::function<Result<>(DataStructure&)>;
  explicit TupleShapeFilter(OutputActions actions, ExecuteType execute = {})
  : m_Actions(std::move(actions))
  , m_Execute(std::move(execute))
  {
  }

  ~TupleShapeFilter() noexcept override = default;
  TupleShapeFilter(const TupleShapeFilter&) = delete;
  TupleShapeFilter(TupleShapeFilter&&) = delete;
  TupleShapeFilter& operator=(const TupleShapeFilter&) = delete;
  TupleShapeFilter& operator=(TupleShapeFilter&&) = delete;

  std::string name() const override
  {
    return "TupleShapeFilter";
  }
  std::string className() const override
  {
    return name();
  }
  std::string humanName() const override
  {
    return "Tuple Shape Filter";
  }
  Uuid uuid() const override
  {
    static constexpr auto k_Id = Uuid::FromString("118396f4-a04d-450f-a1d2-88618b7a3b92");
    if(!k_Id.has_value())
    {
      throw std::logic_error("Invalid tuple shape test filter UUID");
    }
    return *k_Id;
  }
  VersionType parametersVersion() const override
  {
    return 1;
  }
  Parameters parameters() const override
  {
    return {};
  }
  UniquePointerType clone() const override
  {
    return std::make_unique<TupleShapeFilter>(m_Actions, m_Execute);
  }

protected:
  PreflightResult preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& /*filterArgs*/, const MessageHandler& /*messageHandler*/, const std::atomic_bool& /*shouldCancel*/,
                                const ExecutionContext& /*executionContext*/) const override
  {
    return {.output_actions = {m_Actions}};
  }
  Result<> executeImpl(DataStructure& dataStructure, const Arguments& /*filterArgs*/, const PipelineFilter* /*pipelineNode*/, const MessageHandler& /*messageHandler*/,
                       const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const override
  {
    return m_Execute ? m_Execute(dataStructure) : Result<>{};
  }

private:
  OutputActions m_Actions;
  ExecuteType m_Execute;
};

class DeferredResultAction : public EmptyAction
{
public:
  explicit DeferredResultAction(std::atomic_bool& cancel, bool fail)
  : m_Cancel(cancel)
  , m_Fail(fail)
  {
  }
  ~DeferredResultAction() noexcept override = default;
  DeferredResultAction(const DeferredResultAction&) = delete;
  DeferredResultAction(DeferredResultAction&&) = delete;
  DeferredResultAction& operator=(const DeferredResultAction&) = delete;
  DeferredResultAction& operator=(DeferredResultAction&&) = delete;

  Result<> apply(DataStructure& /*dataStructure*/, Mode /*mode*/) const override
  {
    m_Cancel = true;
    return m_Fail ? Result<>{nonstd::make_unexpected(ErrorCollectionType{})} : Result<>{};
  }

  UniquePointerType clone() const override
  {
    return std::make_unique<DeferredResultAction>(m_Cancel, m_Fail);
  }

private:
  std::atomic_bool& m_Cancel;
  bool m_Fail;
};
} // namespace

TEST_CASE("TupleShapePipeline keeps previews unresolved and stops before downstream execution", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  Pipeline pipeline;
  OutputActions actions;
  actions.appendAction(PendingArray(k_Output));
  REQUIRE(pipeline.push_back(std::make_unique<TupleShapeFilter>(actions)));
  bool downstreamRan = false;
  REQUIRE(pipeline.push_back(std::make_unique<TupleShapeFilter>(OutputActions{}, [&](DataStructure&) {
    downstreamRan = true;
    return Result<>{};
  })));

  DataStructure preview;
  REQUIRE(pipeline.preflight(preview, false));
  CHECK_FALSE(preview.getDataRefAs<IArray>(k_Output).getNumberOfTuples().has_value());
  DataStructure live;
  REQUIRE_FALSE(pipeline.execute(live, false));
  CHECK_FALSE(downstreamRan);
  const auto* producerPtr = dynamic_cast<const PipelineFilter*>(pipeline.at(0));
  REQUIRE(producerPtr != nullptr);
  const auto errors = producerPtr->getErrors();
  REQUIRE(errors.size() == 1);
  CHECK(errors.front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(errors.front().message.find(k_Output.toString()) != std::string::npos);
}

TEST_CASE("TupleShapePipeline tracks surviving outputs across deferred actions", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  OutputActions actions;
  DataPath expectedPath = k_Output;
  SECTION("Childless matrix")
  {
    actions.appendAction(std::make_unique<CreateAttributeMatrixAction>(k_Output, TupleShapeType::ExecutionDependent()));
  }
  SECTION("New child of a previously existing pending matrix")
  {
    REQUIRE(AttributeMatrix::Create(data, k_Output.getTargetName(), TupleShapeType::ExecutionDependent()) != nullptr);
    expectedPath = k_Output.createChildPath("Child");
    actions.appendAction(PendingArray(expectedPath));
  }
  SECTION("Child of a renamed group")
  {
    actions.appendAction(std::make_unique<CreateDataGroupAction>(k_Output));
    actions.appendAction(PendingArray(k_Output.createChildPath("Values")));
    actions.appendDeferredAction(std::make_unique<RenameDataAction>(k_Output, "Final"));
    expectedPath = DataPath({"Final", "Values"});
  }
  SECTION("A deferred creation is itself renamed")
  {
    actions.appendDeferredAction(PendingArray(k_Output));
    actions.appendDeferredAction(std::make_unique<RenameDataAction>(k_Output, "Final"));
    expectedPath = DataPath({"Final"});
  }
  SECTION("Deleting a temporary and reusing its path leaves no promised count")
  {
    const DataPath unrelated({"Unrelated"});
    const auto setup = PendingArray(unrelated)->apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(setup);
    actions.appendAction(PendingArray(k_Output));
    actions.appendDeferredAction(std::make_unique<DeleteDataAction>(k_Output));
    actions.appendDeferredAction(std::make_unique<RenameDataAction>(unrelated, k_Output.getTargetName()));
    std::shared_ptr<DataObject> deleted;
    const TupleShapeFilter filter(actions, [&](DataStructure& live) {
      deleted = live.getSharedData(k_Output);
      return Result<>{};
    });
    const auto result = filter.execute(data, {}).result;
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(deleted != nullptr);
    CHECK(deleted.get() != data.getData(k_Output));
    CHECK_FALSE(data.getDataRefAs<IArray>(k_Output).getNumberOfTuples().has_value());
    return;
  }

  const auto result = TupleShapeFilter(actions).execute(data, {}).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(result.errors().front().message.find(expectedPath.toString()) != std::string::npos);
}

TEST_CASE("TupleShapePipeline accepts empty outputs and ignores unrelated pending arrays", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  const DataPath unrelated({"Unrelated"});
  const DataPath table({"Table"});
  const auto sibling = table.createChildPath("Sibling");
  OutputActions existing;
  existing.appendAction(PendingArray(unrelated));
  existing.appendAction(std::make_unique<CreateAttributeMatrixAction>(table, TupleShapeType::ExecutionDependent()));
  existing.appendAction(PendingArray(sibling));
  const auto setup = existing.applyAll(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(setup);
  OutputActions actions;
  actions.appendDataObjectModificationNotification(unrelated, DataObjectModification::ModifiedType::Modified);
  actions.appendAction(PendingArray(k_Output));
  const TupleShapeFilter filter(actions, [](DataStructure& live) { return live.getDataRefAs<IArray>(k_Output).resizeTuples({0}); });
  const auto result = filter.execute(data, {}).result;
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(RequireTupleCount(data.getDataRefAs<IArray>(k_Output).getNumberOfTuples()) == 0);
  CHECK_FALSE(data.getDataRefAs<IArray>(unrelated).getNumberOfTuples().has_value());
  CHECK_FALSE(data.getDataRefAs<IArray>(sibling).getNumberOfTuples().has_value());
}

TEST_CASE("TupleShapePipeline reports known matrix mismatches before pending outputs", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  const DataPath table({"Table"});
  const auto child = table.createChildPath("Child");
  OutputActions actions;
  actions.appendAction(PendingArray(k_Output));
  actions.appendAction(std::make_unique<CreateAttributeMatrixAction>(table, TupleShapeType({7})));
  actions.appendAction(std::make_unique<CreateArrayAction>(DataType::int32, TupleShapeType({7}), ShapeType{1}, child));
  const TupleShapeFilter filter(actions, [&](DataStructure& live) { return live.getDataRefAs<IArray>(child).resizeTuples({3}); });
  const auto result = filter.execute(data, {}).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == -4701);
}

TEST_CASE("TupleShapePipeline defers only unresolved geometry comparisons", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  const auto pending = TupleShapeType::ExecutionDependent();
  auto* gridPtr = ImageGeom::Create(data, "Image");
  REQUIRE(gridPtr != nullptr);
  gridPtr->setUnits(IGeometry::LengthUnit::Unspecified);
  gridPtr->setDimensions({2, 3, 4});
  auto* cellsPtr = AttributeMatrix::Create(data, "Cells", pending, gridPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  gridPtr->setCellData(*cellsPtr);

  const DataPath mesh({"Mesh"});
  auto* meshPtr = TetrahedralGeom::Create(data, mesh.getTargetName());
  REQUIRE(meshPtr != nullptr);
  meshPtr->setUnits(IGeometry::LengthUnit::Unspecified);
  const bool pendingLists = GENERATE(false, true);
  const auto addPair = [&](const std::string& name, DataType type, usize components, usize count) {
    const auto path = mesh.createChildPath(name);
    const CreateArrayAction list(type, pendingLists ? pending : TupleShapeType({count}), {components}, path);
    const auto created = list.apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    const auto* matrixPtr = AttributeMatrix::Create(data, name + " Data", pendingLists ? TupleShapeType({count}) : pending, meshPtr->getId());
    REQUIRE(matrixPtr != nullptr);
    return std::pair{data.getDataRefAs<IArray>(path).getId(), matrixPtr->getId()};
  };
  const auto [vertices, vertexData] = addPair("Vertices", DataType::float32, 3, 4);
  const auto [edges, edgeData] = addPair("Edges", DataType::uint64, 2, 6);
  const auto [faces, faceData] = addPair("Faces", DataType::uint64, 3, 4);
  const auto [cells, cellData] = addPair("Tetrahedra", DataType::uint64, 4, 1);
  meshPtr->setVertexListId(vertices);
  meshPtr->setVertexDataId(vertexData);
  meshPtr->setEdgeListId(edges);
  meshPtr->setEdgeDataId(edgeData);
  meshPtr->setFaceListId(faces);
  meshPtr->setFaceDataId(faceData);
  meshPtr->setPolyhedronListId(cells);
  meshPtr->setPolyhedraDataId(cellData);

  const TupleShapeFilter filter(OutputActions{});
  const auto unrelated = filter.execute(data, {}).result;
  SIMPLNX_RESULT_REQUIRE_VALID(unrelated);
  const auto resized = pendingLists ? data.getDataRefAs<IArray>(vertices).resizeTuples({3}) : data.getDataRefAs<AttributeMatrix>(vertexData).resizeTuples({3});
  SIMPLNX_RESULT_REQUIRE_VALID(resized);
  const auto mismatch = filter.execute(data, {}).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(mismatch);
  REQUIRE(mismatch.errors().size() == 1);
  CHECK(mismatch.errors().front().code == -4500);
}

TEST_CASE("TupleShapePipeline preserves earlier errors and cancellation", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  OutputActions actions;
  actions.appendAction(PendingArray(k_Output));
  const bool fail = GENERATE(false, true);
  std::atomic_bool cancelled = false;
  const TupleShapeFilter filter(actions, [&](DataStructure&) {
    cancelled = true;
    auto result = fail ? MakeErrorResult(-2, "Execution failed") : Result<>{};
    result.warnings().push_back({1, "Execution warning"});
    return result;
  });
  const auto result = filter.execute(data, {}, nullptr, {}, cancelled).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == (fail ? -2 : -1));
  if(fail)
  {
    REQUIRE(result.warnings().size() == 1);
    CHECK(result.warnings().front().message == "Execution warning");
  }
  else
  {
    CHECK(result.warnings().empty());
  }
}

TEST_CASE("TupleShapePipeline respects cancellation and invalid empty results from deferred actions", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  std::atomic_bool cancelled = false;
  const bool fail = GENERATE(false, true);
  OutputActions actions;
  actions.appendAction(PendingArray(k_Output));
  actions.appendDeferredAction(std::make_unique<DeferredResultAction>(cancelled, fail));
  const auto result = TupleShapeFilter(actions).execute(data, {}, nullptr, {}, cancelled).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(cancelled.load());
  if(fail)
  {
    CHECK(result.errors().empty());
  }
  else
  {
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors().front().code == -1);
  }
}

TEST_CASE("TupleShapePipeline merges post-filter declarations and checks unresolved matrix children", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  const auto child = k_Output.createChildPath("Child");
  const DataPath pending({"Pending"});
  OutputActions setup;
  setup.appendAction(std::make_unique<CreateAttributeMatrixAction>(k_Output, TupleShapeType({7})));
  setup.appendAction(std::make_unique<CreateArrayAction>(DataType::int32, TupleShapeType({7}), ShapeType{1}, child));
  setup.appendAction(PendingArray(pending));
  const auto created = setup.applyAll(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const DataPath other({"Other"});
  REQUIRE(AttributeMatrix::Create(data, other.getTargetName(), TupleShapeType({7})) != nullptr);

  OutputActions first;
  first.appendExecutionDependentPath(other);
  OutputActions second;
  second.appendExecutionDependentPath(k_Output);
  const auto merged = MergeOutputActions(first, second);
  CHECK(merged.execution_dependent_paths == std::vector<DataPath>{other, k_Output});
  const TupleShapeFilter filter(merged,
                                [&](DataStructure& live) { return live.getDataRefAs<Int32ArrayType>(child).setDataStore(live.getDataRefAs<Int32ArrayType>(pending).getDataStorePtr().lock()); });
  const auto result = filter.execute(data, {}).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(result.errors().front().message.find(child.toString()) != std::string::npos);
}

TEST_CASE("TupleShapePipeline isolates a post-filter preview from previous snapshots and live data", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  const auto child = k_Output.createChildPath("Values");
  OutputActions create;
  create.appendAction(std::make_unique<CreateAttributeMatrixAction>(k_Output, TupleShapeType({7})));
  create.appendAction(std::make_unique<CreateArrayAction>(DataType::int32, TupleShapeType({7}), ShapeType{1}, child, "", "11"));
  OutputActions compact;
  compact.appendExecutionDependentPath(k_Output);
  Pipeline pipeline;
  REQUIRE(pipeline.push_back(std::make_unique<TupleShapeFilter>(create)));
  bool sawOriginal = false;
  REQUIRE(pipeline.push_back(std::make_unique<TupleShapeFilter>(compact, [&](DataStructure& data) {
    const auto& array = data.getDataRefAs<Int32ArrayType>(child);
    sawOriginal = RequireTupleCount(array.getNumberOfTuples()) == 7 && array[6] == 11;
    return data.getDataRefAs<AttributeMatrix>(k_Output).resizeTuples({3});
  })));
  DataStructure preview;
  REQUIRE(pipeline.preflight(preview, false));
  const auto& earlier = pipeline.at(0)->getPreflightStructure();
  const auto& later = pipeline.at(1)->getPreflightStructure();
  CHECK(RequireTupleCount(earlier.getDataRefAs<AttributeMatrix>(k_Output).getNumberOfTuples()) == 7);
  CHECK(RequireTupleCount(earlier.getDataRefAs<IArray>(child).getNumberOfTuples()) == 7);
  CHECK_FALSE(later.getDataRefAs<AttributeMatrix>(k_Output).getNumberOfTuples().has_value());
  CHECK_FALSE(later.getDataRefAs<IArray>(child).getNumberOfTuples().has_value());
  CHECK_FALSE(preview.getMemoryUsageEstimate().has_value());
  const auto resized = preview.getDataRefAs<AttributeMatrix>(k_Output).resizeTuples({3});
  SIMPLNX_RESULT_REQUIRE_VALID(resized);
  CHECK(preview.getDataRefAs<IDataArray>(child).getStoreType() == IDataStore::StoreType::Empty);
  CHECK_FALSE(later.getDataRefAs<IArray>(child).getNumberOfTuples().has_value());
  DataStructure live;
  REQUIRE(pipeline.execute(live, false));
  CHECK(sawOriginal);
  CHECK(RequireTupleCount(live.getDataRefAs<AttributeMatrix>(k_Output).getNumberOfTuples()) == 3);
  CHECK(live.getDataRefAs<Int32ArrayType>(child)[2] == 11);
  CHECK(RequireTupleCount(earlier.getDataRefAs<IArray>(child).getNumberOfTuples()) == 7);
}

TEST_CASE("TupleShapePipeline rejects an invalid post-filter output path in both modes", "[simplnx][TupleShapePipeline]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  const bool group = GENERATE(true, false);
  if(group)
  {
    REQUIRE(DataGroup::Create(data, k_Output.getTargetName()) != nullptr);
  }
  OutputActions actions;
  actions.appendExecutionDependentPath(k_Output);
  const auto preview = actions.applyAll(data, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_INVALID(preview);
  const auto result = TupleShapeFilter(actions).execute(data, {}).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE_FALSE(result.errors().empty());
  CHECK(result.errors().front().code == TupleShapeType::k_InvalidArray);
}
