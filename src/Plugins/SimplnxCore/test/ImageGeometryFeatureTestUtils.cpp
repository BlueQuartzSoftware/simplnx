#include "ImageGeometryFeatureTestUtils.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/DataStructure/IO/Generic/InMemoryFormatResolver.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CopyDataObjectAction.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <algorithm>

namespace nx::core::image_geometry_feature_test
{
void CheckFeatureTablePreview(const DataStructure& input, const OutputActions& actions, const DataPath& destination, bool renumber)
{
  DataStructure preview(input);
  const auto applied = actions.applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto& table = unit_test::GetRequiredData<AttributeMatrix>(preview, destination.createChildPath("Cell Feature Data"));
  CHECK(table.getSize() == 0);
  if(renumber)
  {
    CHECK_FALSE(table.getNumberOfTuples().has_value());
  }
  else
  {
    CHECK(RequireTupleCount(table.getNumberOfTuples()) == 5);
  }
  const auto& source = unit_test::GetRequiredData<AttributeMatrix>(input, DataPath({"Image", "Cell Feature Data"}));
  CHECK(RequireTupleCount(source.getNumberOfTuples()) == 5);
  CHECK(source.getSize() == 3);
  CHECK(unit_test::GetRequiredData<IArray>(preview, destination.createChildPath("Cell Data").createChildPath("FeatureIds")).getNumberOfTuples().has_value());
}

void AddFourFeatureData(DataStructure& dataStructure, const ImageGeom& imageGeom, int32 cellsPerFeature)
{
  auto* featureDataPtr = AttributeMatrix::Create(dataStructure, "Cell Feature Data", TupleShapeType({5}), imageGeom.getId());
  REQUIRE(featureDataPtr != nullptr);
  auto* numElementsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "NumElements", {5}, {1}, featureDataPtr->getId());
  REQUIRE(numElementsPtr != nullptr);
  numElementsPtr->fill(cellsPerFeature);
  (*numElementsPtr)[0] = 0;
  auto* neighborsPtr = NeighborList<int32>::Create(dataStructure, "NeighborList", ShapeType{5}, featureDataPtr->getId());
  REQUIRE(neighborsPtr != nullptr);
  neighborsPtr->setLists({{}, {2}, {1, 3}, {2, 4}, {3}});
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Names", ShapeType{5}, {"Background", "One", "Two", "Three", "Four"}, featureDataPtr->getId()) != nullptr);

  auto* ensembleDataPtr = AttributeMatrix::Create(dataStructure, "Cell Ensemble Data", TupleShapeType({2}), imageGeom.getId());
  REQUIRE(ensembleDataPtr != nullptr);
  auto* crystalStructuresPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", {2}, {1}, ensembleDataPtr->getId());
  REQUIRE(crystalStructuresPtr != nullptr);
  (*crystalStructuresPtr)[0] = 999;
  (*crystalStructuresPtr)[1] = 1;
}

DataStructure CreateFourColumnImage()
{
  DataStructure dataStructure;
  dataStructure.setFormatResolver(std::make_shared<InMemoryFormatResolver>());
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({4, 4, 1});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());

  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({1, 4, 4}), imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);
  auto* featureIdsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "FeatureIds", cellDataPtr->getShape().requireDimensions(), {1}, cellDataPtr->getId());
  REQUIRE(featureIdsPtr != nullptr);
  for(usize y = 0; y < 4; ++y)
  {
    for(usize x = 0; x < 4; ++x)
    {
      (*featureIdsPtr)[y * 4 + x] = static_cast<int32>(x + 1);
    }
  }

  AddFourFeatureData(dataStructure, *imageGeomPtr, 4);
  return dataStructure;
}

FeatureAliasSnapshot AddNestedFeatureAlias(DataStructure& ds, const DataPath& sourcePath)
{
  const auto featurePath = sourcePath.createChildPath("Cell Feature Data");
  const auto* featuresPtr = ds.getDataAs<AttributeMatrix>(featurePath);
  REQUIRE(featuresPtr != nullptr);
  const auto featureId = featuresPtr->getId();
  const auto shape = featuresPtr->getShape().requireDimensions();
  const auto countsPath = featurePath.createChildPath("NumElements");
  const auto* countsPtr = ds.getDataAs<Int32ArrayType>(countsPath);
  REQUIRE(countsPtr != nullptr);
  std::vector<int32> originalCounts(countsPtr->getSize());
  for(usize i = 0; i < originalCounts.size(); ++i)
  {
    originalCounts[i] = (*countsPtr)[i];
  }
  const auto* sourcePtr = ds.getData(sourcePath);
  REQUIRE(sourcePtr != nullptr);
  auto* nestedPtr = DataGroup::Create(ds, "Misc", sourcePtr->getId());
  REQUIRE(nestedPtr != nullptr);
  auto* keepPtr = unit_test::CreateTestDataArray<int32>(ds, "Keep", {1}, {1}, nestedPtr->getId());
  REQUIRE(keepPtr != nullptr);
  (*keepPtr)[0] = 123;
  REQUIRE(ds.setAdditionalParent(featureId, nestedPtr->getId()));
  auto* outsidePtr = DataGroup::Create(ds, "Outside");
  REQUIRE(outsidePtr != nullptr);
  REQUIRE(ds.setAdditionalParent(nestedPtr->getId(), outsidePtr->getId()));
  return {.feature_id = featureId, .shape = shape, .parents = featuresPtr->getParentIds(), .counts = std::move(originalCounts)};
}

void CheckNestedFeatureCopyAction(const OutputActions& actions, const DataPath& sourcePath, const DataPath& outputPath, bool clear)
{
  bool foundNestedCopy = false;
  const auto nestedOutputPath = outputPath.createChildPath("Misc").createChildPath("Cell Feature Data");
  for(const auto& action : actions.actions)
  {
    const auto* copyPtr = dynamic_cast<const CopyDataObjectAction*>(action.get());
    if(copyPtr != nullptr && copyPtr->path() == sourcePath.createChildPath("Misc"))
    {
      foundNestedCopy = true;
      bool declaresFeature = false;
      for(const auto& created : copyPtr->getAllCreatedPaths())
      {
        if(created.rebase(nestedOutputPath, DataPath{}).has_value())
        {
          declaresFeature = true;
        }
      }
      CHECK(declaresFeature == !clear);
    }
  }
  REQUIRE(foundNestedCopy);
}

void CheckNestedFeatureAlias(const DataStructure& ds, const DataPath& sourcePath, const DataPath& outputPath, bool clear, const FeatureAliasSnapshot& original)
{
  const auto featurePath = sourcePath.createChildPath("Cell Feature Data");
  const auto nestedOutputPath = outputPath.createChildPath("Misc").createChildPath("Cell Feature Data");
  const auto* keepPtr = ds.getDataAs<Int32ArrayType>(outputPath.createChildPath("Misc").createChildPath("Keep"));
  REQUIRE(keepPtr != nullptr);
  REQUIRE(keepPtr->getSize() > 0);
  CHECK((*keepPtr)[0] == 123);

  const auto* outputFeaturesPtr = ds.getDataAs<AttributeMatrix>(outputPath.createChildPath("Cell Feature Data"));
  REQUIRE(outputFeaturesPtr != nullptr);
  CHECK(outputFeaturesPtr->getSize() == (clear ? 0 : 3));
  CHECK((ds.getData(nestedOutputPath) == nullptr) == clear);

  const auto* sourcePtr = ds.getDataAs<AttributeMatrix>(featurePath);
  REQUIRE(sourcePtr != nullptr);
  CHECK(sourcePtr->getId() == original.feature_id);
  CHECK(sourcePtr->getParentIds() == original.parents);
  CHECK(sourcePtr->getShape().requireDimensions() == original.shape);
  CHECK(sourcePtr->getSize() == 3);
  const auto* outsideAliasPtr = ds.getData(DataPath({"Outside", "Misc", "Cell Feature Data"}));
  REQUIRE(outsideAliasPtr != nullptr);
  CHECK(outsideAliasPtr->getId() == original.feature_id);

  const auto* countsPtr = ds.getDataAs<Int32ArrayType>(featurePath.createChildPath("NumElements"));
  REQUIRE(countsPtr != nullptr);
  REQUIRE(countsPtr->getSize() == original.counts.size());
  for(usize i = 0; i < original.counts.size(); ++i)
  {
    CHECK((*countsPtr)[i] == original.counts[i]);
  }
  if(!clear)
  {
    const auto* copiedCountsPtr = ds.getDataAs<Int32ArrayType>(nestedOutputPath.createChildPath("NumElements"));
    REQUIRE(copiedCountsPtr != nullptr);
    REQUIRE(copiedCountsPtr->getSize() == original.counts.size());
    for(usize i = 0; i < original.counts.size(); ++i)
    {
      CHECK((*copiedCountsPtr)[i] == original.counts[i]);
    }
  }
}

VertexGeom& ShareFeatureMatrixWithVertexGeometry(DataStructure& ds, const AttributeMatrix& features)
{
  auto* otherPtr = VertexGeom::Create(ds, "OtherGeometry");
  REQUIRE(otherPtr != nullptr);
  auto* verticesPtr = unit_test::CreateTestDataArray<float32>(ds, "Vertices", {RequireTupleCount(features.getNumberOfTuples())}, {3}, otherPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  otherPtr->setVertices(*verticesPtr);
  REQUIRE(ds.setAdditionalParent(features.getId(), otherPtr->getId()));
  otherPtr->setVertexAttributeMatrix(features);
  return *otherPtr;
}

void CreateImageWithGeometryNameInChildren(DataStructure& ds)
{
  auto* geomPtr = ImageGeom::Create(ds, "Geom");
  REQUIRE(geomPtr != nullptr);
  geomPtr->setDimensions({2, 2, 2});
  REQUIRE(geomPtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  REQUIRE(geomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  auto* elementAmPtr = AttributeMatrix::Create(ds, "Cell Data", TupleShapeType({2, 2, 2}), geomPtr->getId());
  REQUIRE(elementAmPtr != nullptr);
  geomPtr->setCellData(*elementAmPtr);
  auto* dataPtr = Int32ArrayType::Create(
      ds, "Data", data_store_utilities::CreateDataStore<int32>(ds, elementAmPtr->getDataPaths().front().createChildPath("Data"), elementAmPtr->getShape().requireDimensions(), {1}),
      elementAmPtr->getId());
  REQUIRE(dataPtr != nullptr);
  dataPtr->fill(7);
  auto* featureAmPtr = AttributeMatrix::Create(ds, "Geom Feature Data", TupleShapeType({2}), geomPtr->getId());
  REQUIRE(featureAmPtr != nullptr);
  auto* valuesPtr =
      Int32ArrayType::Create(ds, "Geom Values", data_store_utilities::CreateDataStore<int32>(ds, featureAmPtr->getDataPaths().front().createChildPath("Geom Values"), {2}, {1}), featureAmPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  valuesPtr->fill(42);
}

void CheckChildNamesInCopyAction(const OutputActions& actions, const DataPath& srcGeomPath, const DataPath& destGeomPath)
{
  const DataPath copiedAmPath = destGeomPath.createChildPath("Geom Feature Data");
  const DataPath copiedValuesPath = copiedAmPath.createChildPath("Geom Values");
  const DataPath renamedAmPath = destGeomPath.createChildPath("Geom Out Feature Data");
  const CopyDataObjectAction* copyActionPtr = nullptr;
  for(const auto& action : actions.actions)
  {
    const auto* candidatePtr = dynamic_cast<const CopyDataObjectAction*>(action.get());
    if(candidatePtr != nullptr && candidatePtr->path() == srcGeomPath.createChildPath("Geom Feature Data"))
    {
      copyActionPtr = candidatePtr;
      break;
    }
  }
  REQUIRE(copyActionPtr != nullptr);
  const auto createdPaths = copyActionPtr->getAllCreatedPaths();
  REQUIRE(std::ranges::find(createdPaths, copiedValuesPath) != createdPaths.end());
  REQUIRE(std::ranges::find(createdPaths, renamedAmPath.createChildPath("Geom Out Values")) == createdPaths.end());
}

void CheckCopiedChildNames(const DataStructure& ds, const DataPath& destGeomPath)
{
  const DataPath copiedAmPath = destGeomPath.createChildPath("Geom Feature Data");
  const DataPath copiedValuesPath = copiedAmPath.createChildPath("Geom Values");
  const DataPath renamedAmPath = destGeomPath.createChildPath("Geom Out Feature Data");
  REQUIRE(ds.getDataAs<AttributeMatrix>(copiedAmPath) != nullptr);
  REQUIRE(ds.getDataAs<Int32ArrayType>(copiedValuesPath) != nullptr);
  REQUIRE_FALSE(ds.containsData(renamedAmPath));
  REQUIRE(ds.getDataAs<Int32ArrayType>(destGeomPath.createChildPath("Cell Data").createChildPath("Data")) != nullptr);
}
} // namespace nx::core::image_geometry_feature_test
