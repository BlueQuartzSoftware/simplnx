#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/IFilter.hpp"

#include <array>

namespace nx::core
{

/**
 * @struct InterpolatePointCloudToRegularGridInputValues
 * @brief Stores interpolation paths and options.
 */
struct SIMPLNXCORE_EXPORT InterpolatePointCloudToRegularGridInputValues
{
  bool use_mask{};
  uint64 interpolation_technique{};
  DataPath vertex_geom_path;
  DataPath image_geom_path;
  std::vector<DataPath> interpolated_data_paths;
  std::vector<DataPath> copy_data_paths;
  std::vector<float32> kernel_size;
  std::vector<float32> sigmas;
  DataPath mask_data_path;

  bool find_length{};
  bool find_min{};
  bool find_max{};
  bool find_mean{};
  bool find_std_deviation{};
  bool find_summation{};

  std::string length_suffix;
  std::string min_suffix;
  std::string max_suffix;
  std::string mean_suffix;
  std::string std_deviation_suffix;
  std::string summation_suffix;
};

/**
 * @struct InterpolationKernelLayout
 * @brief Stores checked kernel radii, dimensions and element count without allocating weights.
 */
struct InterpolationKernelLayout
{
  std::array<int64, 3> radii = {0, 0, 0};
  SizeVec3Type dimensions = {1, 1, 1};
  usize element_count = 1;
};

/**
 * @class InterpolatePointCloudToRegularGrid
 * @brief Accumulates point values onto a regular ImageGeom using a uniform or
 * Gaussian kernel and optionally emits per-voxel statistics.
 *
 * Voxel-scale accumulator arrays use temporary record stores with bounded page
 * caches whenever output dispatch is out-of-core. This avoids multiplying the
 * resident footprint by the number of requested source arrays and statistics.
 * Selected numeric source arrays are still materialized as float64 vectors.
 * Boolean selected arrays are ignored.
 */
class SIMPLNXCORE_EXPORT InterpolatePointCloudToRegularGrid
{
public:
  /**
   * @brief Creates a point-cloud interpolation algorithm.
   * @param dataStructure Provides selected geometries and arrays.
   * @param mesgHandler Receives progress messages.
   * @param shouldCancel Stops later vertices or output pages when true.
   * @param inputValues Specifies validated paths and options. The caller must
   * keep this object alive for the algorithm lifetime.
   */
  InterpolatePointCloudToRegularGrid(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                     InterpolatePointCloudToRegularGridInputValues* inputValues);
  /**
   * @brief Destroys the non-owning interpolation algorithm.
   */
  ~InterpolatePointCloudToRegularGrid() noexcept = default;

  InterpolatePointCloudToRegularGrid(const InterpolatePointCloudToRegularGrid&) = delete;
  InterpolatePointCloudToRegularGrid(InterpolatePointCloudToRegularGrid&&) noexcept = delete;
  InterpolatePointCloudToRegularGrid& operator=(const InterpolatePointCloudToRegularGrid&) = delete;
  InterpolatePointCloudToRegularGrid& operator=(InterpolatePointCloudToRegularGrid&&) noexcept = delete;

  /**
   * @brief Interpolates selected point arrays to image cells.
   * @return Error from kernel layout, temporary storage, or output writes, or success after cancellation.
   * @pre Kernel Size has three finite nonnegative components; active Gaussian Sigmas have finite positive components and finite nonzero float32 squares.
   *
   * Cancellation can retain outputs written before the current output page.
   */
  Result<> operator()();

  /**
   * @brief Identifies a kernel radius that cannot convert to a cell count.
   */
  static constexpr int32 k_KernelRadiusRepresentation = -86165;
  /**
   * @brief Identifies a finite input image spacing that is zero or negative.
   */
  static constexpr int32 k_InvalidImageSpacing = -86224;
  /**
   * @brief Identifies a kernel width that exceeds the size type.
   */
  static constexpr int32 k_KernelWidthTooLarge = -86225;
  /**
   * @brief Identifies a kernel cell count that exceeds the vector's maximum element count.
   */
  static constexpr int32 k_KernelContainerTooLarge = -86226;
  /**
   * @brief Identifies overflow in the kernel element product.
   */
  static constexpr int32 k_KernelProductRepresentation = -86166;
  /**
   * @brief Identifies a kernel byte count that is too large.
   */
  static constexpr int32 k_KernelStorageRepresentation = -86167;

  /**
   * @brief Computes representable kernel extents from final image spacing.
   * @param image Provides physical cell spacing, possibly provisional during preflight.
   * @param inputValues Provides finite nonnegative physical kernel extents and the image path.
   * @pre kernelSize has three finite nonnegative components.
   * @return The layout, or an error for finite nonpositive spacing or an unrepresentable kernel.
   */
  static Result<InterpolationKernelLayout> ComputeKernelLayout(const ImageGeom& image, const InterpolatePointCloudToRegularGridInputValues& inputValues);

  /**
   * @brief Squares a signed kernel offset without signed integer overflow.
   * @param offset Gives a displacement in cells.
   * @return The squared displacement in the existing float32 numerator representation.
   */
  static float32 ComputeSquaredKernelOffset(int64 offset);

  const std::atomic_bool& getCancel();

  /**
   * @brief Selects equal kernel weights.
   */
  static constexpr uint64 k_Uniform = 0;
  /**
   * @brief Selects Gaussian kernel weights.
   */
  static constexpr uint64 k_Gaussian = 1;

private:
  DataStructure& m_DataStructure;
  const InterpolatePointCloudToRegularGridInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};

} // namespace nx::core
