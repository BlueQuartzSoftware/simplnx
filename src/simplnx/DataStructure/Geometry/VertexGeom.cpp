#include "VertexGeom.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"

#include <stdexcept>

using namespace nx::core;

VertexGeom::VertexGeom(DataStructure& dataStructure, std::string name)
: INodeGeometry0D(dataStructure, std::move(name))
{
  setUnitDimensionality(0);
}

VertexGeom::VertexGeom(DataStructure& dataStructure, std::string name, IdType importId)
: INodeGeometry0D(dataStructure, std::move(name), importId)
{
  setUnitDimensionality(0);
}

VertexGeom::VertexGeom(const VertexGeom&) = default;

VertexGeom::VertexGeom(VertexGeom&&) noexcept = default;

VertexGeom::~VertexGeom() noexcept = default;

DataObject::Type VertexGeom::getDataObjectType() const
{
  return DataObject::Type::VertexGeom;
}

BaseGroup::GroupType VertexGeom::getGroupType() const
{
  return GroupType::VertexGeom;
}

VertexGeom* VertexGeom::Create(DataStructure& dataStructure, std::string name, const std::optional<IdType>& parentId)
{
  auto data = std::shared_ptr<VertexGeom>(new VertexGeom(dataStructure, std::move(name)));
  if(!AttemptToAddObject(dataStructure, data, parentId))
  {
    return nullptr;
  }
  return data.get();
}

VertexGeom* VertexGeom::Import(DataStructure& dataStructure, std::string name, IdType importId, const std::optional<IdType>& parentId)
{
  auto data = std::shared_ptr<VertexGeom>(new VertexGeom(dataStructure, std::move(name), importId));
  if(!AttemptToAddObject(dataStructure, data, parentId))
  {
    return nullptr;
  }
  return data.get();
}

IGeometry::Type VertexGeom::getGeomType() const
{
  return IGeometry::Type::Vertex;
}

std::string VertexGeom::getTypeName() const
{
  return k_TypeName;
}

DataObject* VertexGeom::shallowCopy()
{
  return new VertexGeom(*this);
}

std::shared_ptr<DataObject> VertexGeom::deepCopy(const DataPath& copyPath, CopyMode mode)
{
  auto& dataStruct = getDataStructureRef();
  // Don't construct with identifier since it will get created when inserting into data structure
  auto copy = std::shared_ptr<VertexGeom>(new VertexGeom(dataStruct, copyPath.getTargetName()));
  if(!dataStruct.containsData(copyPath) && dataStruct.insert(copy, copyPath.getParent()))
  {
    getDataMap().deepCopy(copyPath, mode);

    INodeGeometry0D::copyMembersInto(*copy, copyPath, mode);

    return copy;
  }
  return nullptr;
}

Result<> VertexGeom::findElementSizes(bool recalculate)
{
  auto* vertexSizesPtr = getDataStructureRef().getDataAsUnsafe<Float32ArrayType>(getElementSizesId());
  if(vertexSizesPtr != nullptr && !recalculate)
  {
    return {};
  }

  // Vertices are 0-dimensional (they have no getSize),
  // so simply splat 0 over the sizes array
  if(vertexSizesPtr == nullptr)
  {
    auto dataStore = std::make_unique<DataStore<float32>>(std::vector<usize>{getNumberOfCells()}, std::vector<usize>{1}, 0.0f);
    vertexSizesPtr = DataArray<float32>::Create(getDataStructureRef(), k_VoxelSizes, std::move(dataStore), getId());
    if(vertexSizesPtr == nullptr)
    {
      setElementSizesId({});
      // Used to be error code `-1`
      return MakeErrorResult(-2730, "VertexGeom Error: Unable to find or create a valid element sizes array or data store.");
    }
  }

  setElementSizesId(vertexSizesPtr->getId());

  // Used to be error code `1`
  return {};
}

Vec3<float64> VertexGeom::getParametricCenter() const
{
  return {0.0, 0.0, 0.0};
}

void VertexGeom::getShapeFunctions([[maybe_unused]] const Vec3<float64>& pCoords, float64* shape) const
{
  shape[0] = 0.0;
  shape[1] = 0.0;
  shape[2] = 0.0;
}
