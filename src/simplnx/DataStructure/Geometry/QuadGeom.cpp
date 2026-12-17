#include "QuadGeom.hpp"

#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"

#include <stdexcept>

using namespace nx::core;

QuadGeom::QuadGeom(DataStructure& dataStructure, std::string name)
: INodeGeometry2D(dataStructure, std::move(name))
{
  setUnitDimensionality(2);
}

QuadGeom::QuadGeom(DataStructure& dataStructure, std::string name, IdType importId)
: INodeGeometry2D(dataStructure, std::move(name), importId)
{
  setUnitDimensionality(2);
}

IGeometry::Type QuadGeom::getGeomType() const
{
  return IGeometry::Type::Quad;
}

DataObject::Type QuadGeom::getDataObjectType() const
{
  return DataObject::Type::QuadGeom;
}

BaseGroup::GroupType QuadGeom::getGroupType() const
{
  return GroupType::QuadGeom;
}

QuadGeom* QuadGeom::Create(DataStructure& dataStructure, std::string name, const std::optional<IdType>& parentId)
{
  auto data = std::shared_ptr<QuadGeom>(new QuadGeom(dataStructure, std::move(name)));
  if(!AttemptToAddObject(dataStructure, data, parentId))
  {
    return nullptr;
  }
  return data.get();
}

QuadGeom* QuadGeom::Import(DataStructure& dataStructure, std::string name, IdType importId, const std::optional<IdType>& parentId)
{
  auto data = std::shared_ptr<QuadGeom>(new QuadGeom(dataStructure, std::move(name), importId));
  if(!AttemptToAddObject(dataStructure, data, parentId))
  {
    return nullptr;
  }
  return data.get();
}

std::string QuadGeom::getTypeName() const
{
  return k_TypeName;
}

DataObject* QuadGeom::shallowCopy()
{
  return new QuadGeom(*this);
}

std::shared_ptr<DataObject> QuadGeom::deepCopy(const DataPath& copyPath, CopyMode mode)
{
  auto& dataStruct = getDataStructureRef();
  // Construct without an identifier because insertion creates it.
  auto copy = std::shared_ptr<QuadGeom>(new QuadGeom(dataStruct, copyPath.getTargetName()));
  if(!dataStruct.containsData(copyPath) && dataStruct.insert(copy, copyPath.getParent()))
  {
    getDataMap().deepCopy(copyPath, mode);

    INodeGeometry2D::copyMembersInto(*copy, copyPath, mode);
    copy->setFaceListId(deepCopyOwnedChild(copyPath, getFaces(), mode));
    copy->setElementContainingVertId(adoptCopiedChild<ElementDynamicListType>(copyPath, k_EltsContainingVert));
    copy->setElementNeighborsId(adoptCopiedChild<ElementDynamicListType>(copyPath, k_EltNeighbors));
    copy->setElementCentroidsId(adoptCopiedChild<Float32ArrayType>(copyPath, k_EltCentroids));

    return copy;
  }
  return nullptr;
}

usize QuadGeom::getNumberOfCells() const
{
  return getNumberOfFaces();
}

usize QuadGeom::getNumberOfVerticesPerEdge() const
{
  return k_NumEdgeVerts;
}

usize QuadGeom::getNumberOfVerticesPerFace() const
{
  return k_NumFaceVerts;
}

Result<> QuadGeom::findElementSizes(bool recalculate)
{
  auto* quadSizesPtr = getDataStructureRef().getDataAsUnsafe<Float32ArrayType>(getElementSizesId());
  if(quadSizesPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(quadSizesPtr == nullptr)
  {
    auto dataStore = std::make_unique<DataStore<float32>>(getNumberOfCells(), 0.0f);
    quadSizesPtr = DataArray<float32>::Create(*getDataStructure(), k_VoxelSizes, std::move(dataStore), getId());

    if(quadSizesPtr == nullptr)
    {
      setElementSizesId({});
      return MakeErrorResult(-2630, "QuadGeom Error: Unable to find or create a valid element sizes array or data store.");
    }
  }

  geometry_helpers::topology::Find2DElementAreas(getFaces(), getVertices(), quadSizesPtr);
  setElementSizesId(quadSizesPtr->getId());

  return {};
}

Result<> QuadGeom::findElementsContainingVert(bool recalculate)
{
  auto* quadsContainingVertPtr = getDataStructureRef().getDataAsUnsafe<ElementDynamicListType>(getElementContainingVertId());
  if(quadsContainingVertPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(quadsContainingVertPtr == nullptr)
  {
    quadsContainingVertPtr = DynamicListArray<uint16, MeshIndexType>::Create(*getDataStructure(), k_EltsContainingVert, getId());

    if(quadsContainingVertPtr == nullptr)
    {
      setElementContainingVertId({});
      return MakeErrorResult(-2631, "QuadGeom Error: Unable to find or create a valid dynamic list array.");
    }
  }

  auto findResult = geometry_helpers::connectivity::FindElementsContainingVert<uint16, MeshIndexType>(getFaces(), quadsContainingVertPtr, getNumberOfVertices());
  if(findResult.invalid())
  {
    setElementContainingVertId({});
    return findResult;
  }
  setElementContainingVertId(quadsContainingVertPtr->getId());

  return {};
}

Result<> QuadGeom::findElementNeighbors(bool recalculate)
{
  auto* quadNeighborsPtr = getDataStructureRef().getDataAsUnsafe<ElementDynamicListType>(getElementNeighborsId());
  if(quadNeighborsPtr != nullptr && !recalculate)
  {
    return {};
  }

  Result<> result = findElementsContainingVert(recalculate);
  if(result.invalid())
  {
    setElementNeighborsId({});
    return result;
  }

  if(quadNeighborsPtr == nullptr)
  {
    quadNeighborsPtr = DynamicListArray<uint16, MeshIndexType>::Create(*getDataStructure(), k_EltNeighbors, getId());
    if(quadNeighborsPtr == nullptr)
    {
      setElementNeighborsId({});
      return MakeErrorResult(-2632, "QuadGeom Error: Unable to find or create a dynamic list array.");
    }
  }

  setElementNeighborsId(quadNeighborsPtr->getId());

  auto findResult = geometry_helpers::connectivity::FindElementNeighbors<uint16, MeshIndexType>(getFaces(), getElementsContainingVert(), quadNeighborsPtr, Type::Quad);
  if(findResult.invalid())
  {
    setElementNeighborsId({});
    return findResult;
  }

  return {};
}

Result<> QuadGeom::findElementCentroids(bool recalculate)
{
  auto* quadCentroidsPtr = getDataStructureRef().getDataAsUnsafe<Float32ArrayType>(getElementCentroidsId());
  if(quadCentroidsPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(quadCentroidsPtr == nullptr)
  {
    auto dataStore = std::make_unique<DataStore<float32>>(std::vector<usize>{getNumberOfCells()}, std::vector<usize>{3}, 0.0f);
    quadCentroidsPtr = DataArray<float32>::Create(*getDataStructure(), k_EltCentroids, std::move(dataStore), getId());
    if(quadCentroidsPtr == nullptr)
    {
      setElementCentroidsId({});
      return MakeErrorResult(-2633, "QuadGeom Error: Unable to find or create a valid element centroids array or data store.");
    }
  }

  geometry_helpers::topology::FindElementCentroids(getFaces(), getVertices(), quadCentroidsPtr);
  setElementCentroidsId(quadCentroidsPtr->getId());

  return {};
}

Vec3<float64> QuadGeom::getParametricCenter() const
{
  return {0.5, 0.5, 0.0};
}

void QuadGeom::getShapeFunctions(const Vec3<float64>& pCoords, float64* shape) const
{
  float64 rm = 1.0 - pCoords[0];
  float64 sm = 1.0 - pCoords[1];

  shape[0] = -sm;
  shape[1] = sm;
  shape[2] = pCoords[1];
  shape[3] = -pCoords[1];
  shape[4] = -rm;
  shape[5] = -pCoords[0];
  shape[6] = pCoords[0];
  shape[7] = rm;
}

Result<> QuadGeom::findEdges(bool recalculate)
{
  auto* edgeListPtr = getDataStructureRef().getDataAsUnsafe<DataArray<MeshIndexType>>(getEdgeListDataArrayId());
  if(edgeListPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(edgeListPtr == nullptr)
  {
    edgeListPtr = createSharedEdgeList(0);
    if(edgeListPtr == nullptr)
    {
      setEdgeListId({});
      return MakeErrorResult(-2634, "QuadGeom Error: Unable to find or create a valid shared edges array or data store.");
    }
  }

  auto findResult = geometry_helpers::connectivity::Find2DElementEdges(getFaces(), edgeListPtr);
  if(findResult.invalid())
  {
    setEdgeListId({});
    return findResult;
  }
  setEdgeListId(edgeListPtr->getId());

  return {};
}

Result<> QuadGeom::findUnsharedEdges(bool recalculate)
{
  auto* unsharedEdgeListPtr = getDataStructureRef().getDataAsUnsafe<DataArray<MeshIndexType>>(getUnsharedEdgesId());
  if(unsharedEdgeListPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(unsharedEdgeListPtr == nullptr)
  {
    auto dataStore = std::make_unique<DataStore<MeshIndexType>>(std::vector<usize>{0}, std::vector<usize>{2}, 0);
    unsharedEdgeListPtr = DataArray<MeshIndexType>::Create(*getDataStructure(), k_UnsharedEdgesListName, std::move(dataStore), getId());

    if(unsharedEdgeListPtr == nullptr)
    {
      setUnsharedEdgesId({});
      return MakeErrorResult(-2635, "QuadGeom Error: Unable to find or create a valid unshared edges array or data store.");
    }
  }

  auto findResult = geometry_helpers::connectivity::Find2DUnsharedEdges<MeshIndexType>(getFaces(), unsharedEdgeListPtr);
  if(findResult.invalid())
  {
    setUnsharedEdgesId({});
    return findResult;
  }
  setUnsharedEdgesId(unsharedEdgeListPtr->getId());

  return {};
}
