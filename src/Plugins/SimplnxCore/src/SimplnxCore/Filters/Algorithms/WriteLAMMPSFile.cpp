#include "WriteLAMMPSFile.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <string_view>

using namespace nx::core;

namespace
{
constexpr int32 k_EmptyVertexGeometry = -77461;
constexpr int32 k_InvalidBoxExtent = -77462;
constexpr int32 k_InvalidAtomType = -77463;
} // namespace

// -----------------------------------------------------------------------------
WriteLAMMPSFile::WriteLAMMPSFile(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, WriteLAMMPSFileInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& WriteLAMMPSFile::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> WriteLAMMPSFile::operator()()
{
  const auto& vertexGeom = m_DataStructure.getDataAs<VertexGeom>(m_InputValues->vertex_geom_path);
  const AbstractDataStore<VertexGeom::SharedVertexListType::value_type>& verts = vertexGeom->getVertices()->getDataStoreRef();

  auto numVertsResult = ResolveTupleCount(verts.getNumberOfTuples(), "vertices");
  if(numVertsResult.invalid())
  {
    return ConvertResult(std::move(numVertsResult));
  }
  const usize numVerts = numVertsResult.value();
  // An upstream filter can report zero vertices in preflight and populate them during execution.
  if(numVerts == 0)
  {
    return MakeErrorResult(k_EmptyVertexGeometry,
                           fmt::format("Vertex Geometry '{}' has no atoms to define a simulation box. Select a geometry with at least one vertex.", m_InputValues->vertex_geom_path.toString()));
  }

  // Make sure any directory path is also available as the user may have just typed
  // in a path without actually creating the full path
  Result<> createDirectoriesResult = nx::core::CreateOutputDirectories(m_InputValues->output_file.parent_path());
  if(createDirectoriesResult.invalid())
  {
    return createDirectoriesResult;
  }

  std::ofstream file = std::ofstream(m_InputValues->output_file, std::ios_base::out | std::ios_base::binary);
  if(!file.is_open())
  {
    return MakeErrorResult(-77450, fmt::format("Error creating and opening output file at path: {}", m_InputValues->output_file.string()));
  }

  const Int32AbstractDataStoreType& atomLabels = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->atom_labels_path)->getDataStoreRef();

  m_MessageHandler.sendInfoMessage("Finding Max Atom Label...");
  int32 atomTypes = 0;
  auto atomLabelsTuplesResult = ResolveTupleCount(atomLabels.getNumberOfTuples(), "atom labels");
  if(atomLabelsTuplesResult.invalid())
  {
    return ConvertResult(std::move(atomLabelsTuplesResult));
  }
  const usize atomLabelsTuples = atomLabelsTuplesResult.value();
  for(usize i = 0; i < atomLabelsTuples; i++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    const int32 atomLabel = atomLabels.getValue(i);
    if(atomLabel < 1)
    {
      return MakeErrorResult(k_InvalidAtomType, fmt::format("Atom {} has type {} in '{}'. Assign a positive atom type to each vertex.", i + 1, atomLabel, m_InputValues->atom_labels_path.toString()));
    }
    atomTypes = std::max(atomLabel, atomTypes);
  }

  m_MessageHandler.sendInfoMessage("Finding Min/Max Vertices...");
  std::array<float32, 3> minima = {verts.getValue(0), verts.getValue(1), verts.getValue(2)};
  auto maxima = minima;
  for(usize i = 1; i < numVerts; i++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    for(usize axis = 0; axis < minima.size(); axis++)
    {
      const float32 coordinate = verts.getValue((i * 3) + axis);
      minima[axis] = std::min(coordinate, minima[axis]);
      maxima[axis] = std::max(coordinate, maxima[axis]);
    }
  }

  constexpr std::array<char, 3> k_AxisNames = {'X', 'Y', 'Z'};
  for(usize axis = 0; axis < minima.size(); axis++)
  {
    if(!(minima[axis] < maxima[axis]))
    {
      return MakeErrorResult(k_InvalidBoxExtent, fmt::format("Vertex Geometry '{}' has no positive box width on the {} axis. Select a geometry whose atoms span a positive distance on every axis.",
                                                             m_InputValues->vertex_geom_path.toString(), k_AxisNames[axis]));
    }
  }

  m_MessageHandler.sendInfoMessage("Writing File Metadata...");
  file << "LAMMPS data file\n";
  file << "\n";
  file << fmt::format("{} atoms\n", static_cast<long long int>(numVerts));
  file << "\n";
  file << fmt::format("{} atom types\n", static_cast<long long int>(atomTypes));
  file << "\n";
  // Fixed upper faces are exclusive in LAMMPS, which reads coordinates as doubles.
  constexpr std::array<std::string_view, 3> k_BoundNames = {"xlo xhi", "ylo yhi", "zlo zhi"};
  for(usize axis = 0; axis < minima.size(); axis++)
  {
    const float64 upper = std::nextafter(static_cast<float64>(maxima[axis]), std::numeric_limits<float64>::infinity());
    file << fmt::format("{} {} {}\n", static_cast<float64>(minima[axis]), upper, k_BoundNames[axis]);
  }
  file << "\n";
  file << "Atoms\n";
  file << "\n";

  m_MessageHandler.sendInfoMessage("Exporting Data...");
  ThrottledMessageHandler progressThrottle(m_MessageHandler);
  // Write the Atom positions (Vertices)
  const int dummy = 0;
  usize increment = std::max<usize>(numVerts / 1000, 1);
  for(usize i = 0; i < numVerts; i++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    if(i % increment == 0)
    {
      progressThrottle.updatePercent("Exporting Data", i, numVerts);
    }
    // Write the positions to the output file
    file << fmt::format("{} {:d} {} {} {} {:d} {:d} {:d}\n", i + 1LL, atomLabels.getValue(i), static_cast<float64>(verts.getValue((i * 3) + 0)), static_cast<float64>(verts.getValue((i * 3) + 1)),
                        static_cast<float64>(verts.getValue((i * 3) + 2)), dummy, dummy, dummy);
  }

  // newline at end of file
  file << "\n";

  file.flush();
  file.close();

  return {};
}
