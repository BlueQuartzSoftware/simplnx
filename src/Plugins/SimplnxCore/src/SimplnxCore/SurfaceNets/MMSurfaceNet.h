// MMSurfaceNet.h
//
// Application Programming Interface (API)
//
// Sarah Frisken, Brigham and Women's Hospital, Boston MA USA
//
// MMSurfaceNet
// A free, open-source C++ implementation of 3D SurfaceNets that supports multiple
// materials (up to 62235) represented as indexed labels (0 to 65534)
//
// Disclaimer
// The Software is provided "AS IS" and neither Brigham nor any
// contributor to the software(each a "Contributor") shall have any
// obligation to provide maintenance, support, updates, enhancements
// or modifications thereto. BRIGHAM AND ALL CONTRIBUTORS SPECIFICALLY
// DISCLAIM ALL EXPRESS AND IMPLIED WARRANTIES OF ANY KIND INCLUDING,
// BUT NOT LIMITED TO, ANY WARRANTIES OF MERCHANTABILITY, FITNESS FOR
// A PARTICULAR PURPOSE AND NON-INFRINGEMENT. IN NO EVENT SHALL
// BRIGHAM OR ANY CONTRIBUTOR BE LIABLE TO ANY PARTY FOR DIRECT,
// INDIRECT, SPECIAL, INCIDENTAL, EXEMPLARY OR CONSEQUENTIAL DAMAGES
// HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY ARISING IN ANY WAY
// RELATED TO THE SOFTWARE, EVEN IF BRIGHAM OR ANY CONTRIBUTOR HAS
// BEEN ADVISED OF THE POSSIBILITY OF SUCH DAMAGES.TO THE MAXIMUM
// EXTENT NOT PROHIBITED BY LAW OR REGULATION, YOU FURTHER ASSUME ALL
// LIABILITY FOR YOUR USE, REPRODUCTION, MAKING OF DERIVATIVE WORKS,
// DISPLAY, LICENSE OR DISTRIBUTION OF THE SOFTWARE AND AGREE TO
// INDEMNIFY AND HOLD HARMLESS BRIGHAM AND ALL CONTRIBUTORS FROM AND
// AGAINST ANY AND ALL CLAIMS, SUITS, ACTIONS, DEMANDS AND JUDGMENTS
// ARISING THEREFROM.
//
// Additional Information
// This implementation is described in:
//    S. Frisken, "SurfaceNets for Multi-Label Segmentations with
//    Preservation of Sharp Boundaries", Journal of Comptuer Graphics
//    Techniques, 2021.
//
// SurfaceNets was originally presented in:
//    S. Gibson (a.k.a. Sarah Frisken), Constrained Elastic SurfaceNets: Generating
//    Smooth Surfaces from Binary Segmented Data, Proc. Medical Image Computation
//    and Computer Assisted Interventions, Oct. 1998, pp. 888-898.
//
//    R. Perry and S. Frisken, Kizamu: A System for Sculpting Digital Characters,
//    Proc. SIGGRAPH 2001, pp. 47-56, 2001.
//
// SurfaceNets was patented by Mitsubishi Electric July 4, 2000, US 6,084,593. This
// patent has since expired.

#ifndef MM_SURFACE_NET_H
#define MM_SURFACE_NET_H

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"

#include <limits>
#include <memory>

using namespace nx::core;

class MMCellMap;

class MMSurfaceNet
{
public:
  /** @brief Borrows the vertex array so classification can resolve its size before accessing its store. */
  MMSurfaceNet(TriangleGeom::SharedVertexListType& vertices, Int32ArrayType* labels, size_t arraySize[3], float voxelSize[3]);
  ~MMSurfaceNet();

  MMSurfaceNet(const MMSurfaceNet&) = default;
  MMSurfaceNet(MMSurfaceNet&&) noexcept = default;
  MMSurfaceNet& operator=(const MMSurfaceNet&) = default;
  MMSurfaceNet& operator=(MMSurfaceNet&&) noexcept = default;

  // I am unsure of the ownership model of the underlying code, so I am making this
  // a shared_ptr<> instead of a unique_ptr<>
  using MmCellMapPtrType = std::shared_ptr<MMCellMap>;

  // Surface smoothing (relaxation)
  struct RelaxAttrs
  {
    int num_relax_iterations;        // More iterations --> smoother and slower
    float relax_factor;              // Range (0.0, 1.0); larger --> faster but less stable
    float max_dist_from_cell_center; // Maximun displacement of relaxed surface in voxel units
  };
  void relax(const RelaxAttrs& relaxAttrs) const;

  // Label used internally. Not available as a material index.
  enum ReservedLabel
  {
    Padding = std::numeric_limits<int32_t>::max()
  };

  MmCellMapPtrType getCellMap() const
  {
    return m_CellMap;
  }

  /**
   * @brief Moves the cell-map initialization result to the caller.
   * @return The vertex-store resize or allocation error.
   *
   * Construction cannot return a Result, so the filter retrieves the initialization status explicitly.
   */
  Result<> takeInitializationResult()
  {
    return std::move(m_InitializationResult);
  }

private:
  // friend class MMGeometryGL;
  // friend class MMGeometryOBJ;

  MmCellMapPtrType m_CellMap = nullptr;
  Result<> m_InitializationResult;
};

#endif
