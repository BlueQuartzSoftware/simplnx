// MMSurfaceNet.cpp
//
// Implementation of the MMSurfaceNet Application Programming Interface (API)
//
// Sarah Frisken, Brigham and Women's Hospital, Boston MA USA

#include "MMCellMap.h"
// #include "MMGeometryGL.h"
// #include "MMGeometryOBJ.h"
#include "MMSurfaceNet.h"

#include <algorithm>
#include <cstdlib>
#include <string>

#include <ctime>

MMSurfaceNet::MMSurfaceNet(TriangleGeom::SharedVertexListType::StoreType& verticesStore, Int32ArrayType* labels, size_t arraySize[3], float voxelSize[3])
{
  m_CellMap = std::make_shared<MMCellMap>(verticesStore, labels, arraySize, voxelSize);
  if(!m_CellMap->valid())
  {
    return;
  }
  m_InitializationResult = m_CellMap->init();
}

MMSurfaceNet::~MMSurfaceNet() = default;

// Surface smoothing (relaxation)
void MMSurfaceNet::relax(const RelaxAttrs& relaxAttrs) const
{
  if(!m_CellMap)
  {
    return;
  }
  m_CellMap->relax(relaxAttrs);
}
