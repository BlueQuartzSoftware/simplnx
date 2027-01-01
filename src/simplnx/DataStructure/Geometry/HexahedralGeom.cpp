#include "HexahedralGeom.hpp"

#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"

#include <stdexcept>

using namespace nx::core;

HexahedralGeom::HexahedralGeom(DataStructure& dataStructure, std::string name)
: INodeGeometry3D(dataStructure, std::move(name))
{
}

HexahedralGeom::HexahedralGeom(DataStructure& dataStructure, std::string name, IdType importId)
: INodeGeometry3D(dataStructure, std::move(name), importId)
{
}

DataObject::Type HexahedralGeom::getDataObjectType() const
{
  return DataObject::Type::HexahedralGeom;
}

usize HexahedralGeom::getNumberOfVerticesPerEdge() const
{
  return k_NumEdgeVerts;
}

HexahedralGeom* HexahedralGeom::Create(DataStructure& dataStructure, std::string name, const std::optional<IdType>& parentId)
{
  auto data = std::shared_ptr<HexahedralGeom>(new HexahedralGeom(dataStructure, std::move(name)));
  if(!AttemptToAddObject(dataStructure, data, parentId))
  {
    return nullptr;
  }
  return data.get();
}

HexahedralGeom* HexahedralGeom::Import(DataStructure& dataStructure, std::string name, IdType importId, const std::optional<IdType>& parentId)
{
  auto data = std::shared_ptr<HexahedralGeom>(new HexahedralGeom(dataStructure, std::move(name), importId));
  if(!AttemptToAddObject(dataStructure, data, parentId))
  {
    return nullptr;
  }
  return data.get();
}

IGeometry::Type HexahedralGeom::getGeomType() const
{
  return IGeometry::Type::Hexahedral;
}

BaseGroup::GroupType HexahedralGeom::getGroupType() const
{
  return GroupType::HexahedralGeom;
}

std::string HexahedralGeom::getTypeName() const
{
  return k_TypeName;
}

DataObject* HexahedralGeom::shallowCopy()
{
  return new HexahedralGeom(*this);
}

std::shared_ptr<DataObject> HexahedralGeom::deepCopy(const DataPath& copyPath, CopyMode mode)
{
  auto& dataStruct = getDataStructureRef();
  // Construct without an identifier because insertion creates it.
  auto copy = std::shared_ptr<HexahedralGeom>(new HexahedralGeom(dataStruct, copyPath.getTargetName()));
  if(!dataStruct.containsData(copyPath) && dataStruct.insert(copy, copyPath.getParent()))
  {
    getDataMap().deepCopy(copyPath, mode);

    INodeGeometry3D::copyMembersInto(*copy, copyPath, mode);
    copy->setPolyhedronListId(deepCopyOwnedChild(copyPath, getPolyhedra(), mode));
    copy->setElementContainingVertId(adoptCopiedChild<ElementDynamicListType>(copyPath, k_EltsContainingVert));
    copy->setElementNeighborsId(adoptCopiedChild<ElementDynamicListType>(copyPath, k_EltNeighbors));
    copy->setElementCentroidsId(adoptCopiedChild<Float32ArrayType>(copyPath, k_EltCentroids));

    return copy;
  }
  return nullptr;
}

usize HexahedralGeom::getNumberOfVerticesPerFace() const
{
  return k_NumFaceVerts;
}

usize HexahedralGeom::getNumberOfVerticesPerCell() const
{
  return k_NumVerts;
}

usize HexahedralGeom::getNumberOfCells() const
{
  const auto& elements = getPolyhedraRef();
  return RequireTupleCount(elements.getNumberOfTuples());
}

Result<> HexahedralGeom::findElementSizes(bool recalculate)
{
  auto* hexSizesPtr = getDataStructureRef().getDataAsUnsafe<Float32ArrayType>(getElementSizesId());
  if(hexSizesPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(hexSizesPtr == nullptr)
  {
    auto dataStore = std::make_unique<DataStore<float32>>(std::vector<usize>{getNumberOfCells()}, std::vector<usize>{1}, 0.0f);
    hexSizesPtr = DataArray<float32>::Create(*getDataStructure(), k_VoxelSizes, std::move(dataStore), getId());
    if(hexSizesPtr == nullptr)
    {
      setElementSizesId({});
      return MakeErrorResult(-2530, "HexahedralGeom Error: Unable to find or create a valid element sizes array or data store.");
    }
  }

  setElementSizesId(hexSizesPtr->getId());
  geometry_helpers::topology::FindHexVolumes<uint64>(getPolyhedra(), getVertices(), hexSizesPtr);

  return {};
}

Result<> HexahedralGeom::findElementsContainingVert(bool recalculate)
{
  auto* hexasControllingVertPtr = getDataStructureRef().getDataAsUnsafe<ElementDynamicListType>(getElementContainingVertId());
  if(hexasControllingVertPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(hexasControllingVertPtr == nullptr)
  {
    hexasControllingVertPtr = DynamicListArray<uint16, MeshIndexType>::Create(*getDataStructure(), k_EltsContainingVert, getId());
    if(hexasControllingVertPtr == nullptr)
    {
      setElementContainingVertId({});
      return MakeErrorResult(-2531, "HexahedralGeom Error: Unable to find or create a valid dynamic list array.");
    }
  }

  setElementContainingVertId(hexasControllingVertPtr->getId());
  auto findResult = geometry_helpers::connectivity::FindElementsContainingVert<uint16, MeshIndexType>(getPolyhedra(), hexasControllingVertPtr, getNumberOfVertices());
  if(findResult.invalid())
  {
    setElementContainingVertId({});
    return findResult;
  }

  return {};
}

Result<> HexahedralGeom::findElementNeighbors(bool recalculate)
{
  auto* hexNeighborsPtr = getDataStructureRef().getDataAsUnsafe<ElementDynamicListType>(getElementNeighborsId());
  if(hexNeighborsPtr != nullptr && !recalculate)
  {
    return {};
  }

  Result<> result = findElementsContainingVert(recalculate);
  if(result.invalid())
  {
    setElementNeighborsId({});
    return result;
  }
  if(hexNeighborsPtr == nullptr)
  {
    hexNeighborsPtr = DynamicListArray<uint16, MeshIndexType>::Create(*getDataStructure(), k_EltNeighbors, getId());
    if(hexNeighborsPtr == nullptr)
    {
      setElementNeighborsId({});
      return MakeErrorResult(-2532, "HexahedralGeom Error: Unable to find or create a dynamic list array.");
    }
  }

  setElementNeighborsId(hexNeighborsPtr->getId());

  auto findResult = geometry_helpers::connectivity::FindElementNeighbors<uint16, MeshIndexType>(getPolyhedra(), getElementsContainingVert(), hexNeighborsPtr, Type::Hexahedral);
  if(findResult.invalid())
  {
    setElementNeighborsId({});
    return findResult;
  }

  return {};
}

Result<> HexahedralGeom::findElementCentroids(bool recalculate)
{
  auto* hexCentroidsPtr = getDataStructureRef().getDataAsUnsafe<Float32ArrayType>(getElementCentroidsId());
  if(hexCentroidsPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(hexCentroidsPtr == nullptr)
  {
    auto dataStore = std::make_unique<DataStore<float32>>(std::vector<usize>{getNumberOfCells()}, std::vector<usize>{3}, 0.0f);
    hexCentroidsPtr = DataArray<float32>::Create(*getDataStructure(), k_EltCentroids, std::move(dataStore), getId());
    if(hexCentroidsPtr == nullptr)
    {
      setElementCentroidsId({});
      return MakeErrorResult(-2533, "HexahedralGeom Error: Unable to find or create a valid element centroids array or data store.");
    }
  }

  setElementCentroidsId(hexCentroidsPtr->getId());
  geometry_helpers::topology::FindElementCentroids<uint64>(getPolyhedra(), getVertices(), hexCentroidsPtr);

  return {};
}

Vec3<float64> HexahedralGeom::getParametricCenter() const
{
  return {0.5, 0.5, 0.5};
}

void HexahedralGeom::getShapeFunctions(const Vec3<float64>& pCoords, float64* shape) const
{
  float64 rm = 1.0 - pCoords[0];
  float64 sm = 1.0 - pCoords[1];
  float64 tm = 1.0 - pCoords[2];

  // r-derivatives
  shape[0] = -sm * tm;
  shape[1] = sm * tm;
  shape[2] = pCoords[1] * tm;
  shape[3] = -pCoords[1] * tm;
  shape[4] = -sm * pCoords[2];
  shape[5] = sm * pCoords[2];
  shape[6] = pCoords[1] * pCoords[2];
  shape[7] = -pCoords[1] * pCoords[2];

  // s-derivatives
  shape[8] = -rm * tm;
  shape[9] = -pCoords[0] * tm;
  shape[10] = pCoords[0] * tm;
  shape[11] = rm * tm;
  shape[12] = -rm * pCoords[2];
  shape[13] = -pCoords[0] * pCoords[2];
  shape[14] = pCoords[0] * pCoords[2];
  shape[15] = rm * pCoords[2];

  // t-derivatives
  shape[16] = -rm * sm;
  shape[17] = -pCoords[0] * sm;
  shape[18] = -pCoords[0] * pCoords[1];
  shape[19] = -rm * pCoords[1];
  shape[20] = rm * sm;
  shape[21] = pCoords[0] * sm;
  shape[22] = pCoords[0] * pCoords[1];
  shape[23] = rm * pCoords[1];
}

Result<> HexahedralGeom::findEdges(bool recalculate)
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
      return MakeErrorResult(-2534, "HexahedralGeom Error: Unable to find or create a valid shared edges array or data store.");
    }
  }

  auto findResult = geometry_helpers::connectivity::FindHexEdges<uint64>(getPolyhedra(), edgeListPtr);
  if(findResult.invalid())
  {
    setEdgeListId({});
    return findResult;
  }
  setEdgeListId(edgeListPtr->getId());

  return {};
}

Result<> HexahedralGeom::findFaces(bool recalculate)
{
  auto* quadListPtr = getDataStructureRef().getDataAsUnsafe<DataArray<MeshIndexType>>(getFaceListDataArrayId());
  if(quadListPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(quadListPtr == nullptr)
  {
    quadListPtr = createSharedQuadList(0);
    if(quadListPtr == nullptr)
    {
      setFaceListId({});
      return MakeErrorResult(-2535, "HexahedralGeom Error: Unable to find or create a valid shared faces array or data store.");
    }
  }

  auto findResult = geometry_helpers::connectivity::FindHexFaces<uint64>(getPolyhedra(), quadListPtr);
  if(findResult.invalid())
  {
    setFaceListId({});
    return findResult;
  }
  setFaceListId(quadListPtr->getId());

  return {};
}

Result<> HexahedralGeom::findUnsharedEdges(bool recalculate)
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
      return MakeErrorResult(-2536, "HexahedralGeom Error: Unable to find or create a valid unshared edges array or data store.");
    }
  }

  auto findResult = geometry_helpers::connectivity::FindUnsharedHexEdges<uint64>(getPolyhedra(), unsharedEdgeListPtr);
  if(findResult.invalid())
  {
    setUnsharedEdgesId({});
    return findResult;
  }
  setUnsharedEdgesId(unsharedEdgeListPtr->getId());

  return {};
}

Result<> HexahedralGeom::findUnsharedFaces(bool recalculate)
{
  auto* unsharedQuadListPtr = getDataStructureRef().getDataAsUnsafe<DataArray<MeshIndexType>>(getUnsharedFacesId());
  if(unsharedQuadListPtr != nullptr && !recalculate)
  {
    return {};
  }

  if(unsharedQuadListPtr == nullptr)
  {
    auto dataStore = std::make_unique<DataStore<MeshIndexType>>(std::vector<usize>{0}, std::vector<usize>{4}, 0);
    unsharedQuadListPtr = DataArray<MeshIndexType>::Create(*getDataStructure(), k_UnsharedFacesListName, std::move(dataStore), getId());
    if(unsharedQuadListPtr == nullptr)
    {
      setUnsharedFacedId({});
      return MakeErrorResult(-2537, "HexahedralGeom Error: Unable to find or create a valid unshared faces array or data store.");
    }
  }

  auto findResult = geometry_helpers::connectivity::FindUnsharedHexFaces<uint64>(getPolyhedra(), unsharedQuadListPtr);
  if(findResult.invalid())
  {
    setUnsharedFacedId({});
    return findResult;
  }
  setUnsharedFacedId(unsharedQuadListPtr->getId());

  return {};
}
