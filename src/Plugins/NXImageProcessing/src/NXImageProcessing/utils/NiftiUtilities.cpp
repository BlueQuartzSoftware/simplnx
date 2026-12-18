#include "NiftiUtilities.hpp"

#include "simplnx/Common/Bit.hpp"

#include <fmt/format.h>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>

namespace nx::core::nifti
{
static_assert(sizeof(nifti_1_header) == k_HeaderSize, "nifti_1_header must be exactly 348 bytes");
static_assert(sizeof(int) == 4, "NIfTI-1 assumes sizeof(int) == 4");
static_assert(sizeof(short) == 2, "NIfTI-1 assumes sizeof(short) == 2");
static_assert(sizeof(float) == 4, "NIfTI-1 assumes sizeof(float) == 4");

namespace
{
template <class T>
void SwapInPlace(T& value)
{
  value = nx::core::Byteswap(value);
}

void ByteSwapHeader(nifti_1_header& hdr)
{
  SwapInPlace(hdr.sizeof_hdr);
  SwapInPlace(hdr.extents);
  SwapInPlace(hdr.session_error);
  for(auto& v : hdr.dim)
  {
    SwapInPlace(v);
  }
  SwapInPlace(hdr.intent_p1);
  SwapInPlace(hdr.intent_p2);
  SwapInPlace(hdr.intent_p3);
  SwapInPlace(hdr.intent_code);
  SwapInPlace(hdr.datatype);
  SwapInPlace(hdr.bitpix);
  SwapInPlace(hdr.slice_start);
  for(auto& v : hdr.pixdim)
  {
    SwapInPlace(v);
  }
  SwapInPlace(hdr.vox_offset);
  SwapInPlace(hdr.scl_slope);
  SwapInPlace(hdr.scl_inter);
  SwapInPlace(hdr.slice_end);
  SwapInPlace(hdr.cal_max);
  SwapInPlace(hdr.cal_min);
  SwapInPlace(hdr.slice_duration);
  SwapInPlace(hdr.toffset);
  SwapInPlace(hdr.glmax);
  SwapInPlace(hdr.glmin);
  SwapInPlace(hdr.qform_code);
  SwapInPlace(hdr.sform_code);
  SwapInPlace(hdr.quatern_b);
  SwapInPlace(hdr.quatern_c);
  SwapInPlace(hdr.quatern_d);
  SwapInPlace(hdr.qoffset_x);
  SwapInPlace(hdr.qoffset_y);
  SwapInPlace(hdr.qoffset_z);
  for(auto& v : hdr.srow_x)
  {
    SwapInPlace(v);
  }
  for(auto& v : hdr.srow_y)
  {
    SwapInPlace(v);
  }
  for(auto& v : hdr.srow_z)
  {
    SwapInPlace(v);
  }
}
} // namespace

std::optional<NiftiTypeInfo> NiftiDatatypeToSimplnx(int16 niftiDatatype)
{
  switch(niftiDatatype)
  {
  case NIFTI_TYPE_UINT8:
    return NiftiTypeInfo{.data_type = DataType::uint8, .component_count = 1, .bitpix = 8};
  case NIFTI_TYPE_INT8:
    return NiftiTypeInfo{.data_type = DataType::int8, .component_count = 1, .bitpix = 8};
  case NIFTI_TYPE_UINT16:
    return NiftiTypeInfo{.data_type = DataType::uint16, .component_count = 1, .bitpix = 16};
  case NIFTI_TYPE_INT16:
    return NiftiTypeInfo{.data_type = DataType::int16, .component_count = 1, .bitpix = 16};
  case NIFTI_TYPE_UINT32:
    return NiftiTypeInfo{.data_type = DataType::uint32, .component_count = 1, .bitpix = 32};
  case NIFTI_TYPE_INT32:
    return NiftiTypeInfo{.data_type = DataType::int32, .component_count = 1, .bitpix = 32};
  case NIFTI_TYPE_UINT64:
    return NiftiTypeInfo{.data_type = DataType::uint64, .component_count = 1, .bitpix = 64};
  case NIFTI_TYPE_INT64:
    return NiftiTypeInfo{.data_type = DataType::int64, .component_count = 1, .bitpix = 64};
  case NIFTI_TYPE_FLOAT32:
    return NiftiTypeInfo{.data_type = DataType::float32, .component_count = 1, .bitpix = 32};
  case NIFTI_TYPE_FLOAT64:
    return NiftiTypeInfo{.data_type = DataType::float64, .component_count = 1, .bitpix = 64};
  case NIFTI_TYPE_RGB24:
    return NiftiTypeInfo{.data_type = DataType::uint8, .component_count = 3, .bitpix = 24};
  case NIFTI_TYPE_RGBA32:
    return NiftiTypeInfo{.data_type = DataType::uint8, .component_count = 4, .bitpix = 32};
  default:
    return std::nullopt;
  }
}

Result<NiftiMetadata> ReadNiftiHeader(const std::filesystem::path& filePath, bool useAffineIfPresent)
{
  const std::string pathStr = filePath.string();
  gzFile gzPtr = gzopen(pathStr.c_str(), "rb");
  if(gzPtr == nullptr)
  {
    return MakeErrorResult<NiftiMetadata>(-34700, fmt::format("Could not open NIfTI file for reading: '{}'", pathStr));
  }

  gzbuffer(gzPtr, k_GzReadBufferSize);

  nifti_1_header hdr{};
  int bytesRead = gzread(gzPtr, &hdr, k_HeaderSize);
  gzclose(gzPtr);

  if(bytesRead != static_cast<int>(k_HeaderSize))
  {
    return MakeErrorResult<NiftiMetadata>(-34701, fmt::format("Failed to read 348-byte NIfTI-1 header from '{}' (read {} bytes)", pathStr, bytesRead));
  }

  bool byteSwap = false;
  if(hdr.sizeof_hdr != static_cast<int>(k_HeaderSize))
  {
    int swapped = nx::core::Byteswap(hdr.sizeof_hdr);
    if(swapped == static_cast<int>(k_HeaderSize))
    {
      byteSwap = true;
      ByteSwapHeader(hdr);
    }
    else
    {
      return MakeErrorResult<NiftiMetadata>(
          -34702, fmt::format("Invalid NIfTI-1 header in '{}': sizeof_hdr={} (expected 348 in either byte order). File does not appear to be a valid NIfTI-1 file.", pathStr, hdr.sizeof_hdr));
    }
  }

  if(std::memcmp(std::data(hdr.magic), k_SingleFileMagic.data(), 4) != 0)
  {
    if(std::memcmp(std::data(hdr.magic), k_PairFileMagic.data(), 4) == 0)
    {
      return MakeErrorResult<NiftiMetadata>(
          -34703, fmt::format("NIfTI file '{}' uses the .hdr/.img pair format (magic='ni1'). This filter only supports the single-file format (.nii / .nii.gz, magic='n+1').", pathStr));
    }
    const std::string magicDisplay(std::data(hdr.magic), 4);
    return MakeErrorResult<NiftiMetadata>(-34704, fmt::format("NIfTI file '{}' has unrecognized magic value '{}'. Expected 'n+1' for a single-file NIfTI-1.", pathStr, magicDisplay));
  }

  const int16 rank = hdr.dim[0];
  if(rank != 3)
  {
    return MakeErrorResult<NiftiMetadata>(-34705, fmt::format("NIfTI file '{}' is {}-dimensional (dim[0]={}). This filter currently supports 3D NIfTI files only.", pathStr, rank, rank));
  }

  if(hdr.dim[1] <= 0 || hdr.dim[2] <= 0 || hdr.dim[3] <= 0)
  {
    return MakeErrorResult<NiftiMetadata>(-34706, fmt::format("NIfTI file '{}' has invalid dimensions: ({}, {}, {})", pathStr, hdr.dim[1], hdr.dim[2], hdr.dim[3]));
  }

  auto typeInfo = NiftiDatatypeToSimplnx(hdr.datatype);
  if(!typeInfo.has_value())
  {
    return MakeErrorResult<NiftiMetadata>(-34707, fmt::format("NIfTI file '{}' has unsupported datatype code {} (bitpix={}). Supported: uint8/int8, uint16/int16, uint32/int32, uint64/int64, "
                                                              "float32, float64, RGB24, RGBA32.",
                                                              pathStr, hdr.datatype, hdr.bitpix));
  }

  if(hdr.bitpix != 0 && hdr.bitpix != typeInfo->bitpix)
  {
    return MakeErrorResult<NiftiMetadata>(-34708,
                                          fmt::format("NIfTI file '{}': datatype code {} implies bitpix={}, but header reports bitpix={}.", pathStr, hdr.datatype, typeInfo->bitpix, hdr.bitpix));
  }

  NiftiMetadata md;
  md.spatial_units = XYZT_TO_SPACE(hdr.xyzt_units);
  md.file_path = pathStr;
  md.magic = std::string(std::data(hdr.magic), 3);
  for(int i = 0; i < 8; i++)
  {
    md.dim[i] = hdr.dim[i];
    md.pixdim[i] = hdr.pixdim[i];
  }
  md.dimensions = {static_cast<usize>(hdr.dim[1]), static_cast<usize>(hdr.dim[2]), static_cast<usize>(hdr.dim[3])};

  // Use the spacing magnitude. Keep the signed pixdim values for orientation diagnostics.
  md.spacing = {std::fabs(hdr.pixdim[1]), std::fabs(hdr.pixdim[2]), std::fabs(hdr.pixdim[3])};

  md.nifti_datatype = hdr.datatype;
  md.bitpix = typeInfo->bitpix;
  md.data_type = typeInfo->data_type;
  md.component_count = typeInfo->component_count;

  usize vo = (hdr.vox_offset <= 0.0f) ? k_MinVoxOffset : static_cast<usize>(hdr.vox_offset);
  vo = std::max(vo, k_MinVoxOffset);
  md.vox_offset = vo;
  md.byte_swap_required = byteSwap;

  md.scl_slope = hdr.scl_slope;
  md.scl_inter = hdr.scl_inter;
  md.has_nontrivial_scaling = std::isfinite(md.scl_slope) && (md.scl_slope != 0.0f) && (md.scl_slope != 1.0f || (std::isfinite(md.scl_inter) && md.scl_inter != 0.0f));
  if(md.nifti_datatype == NIFTI_TYPE_RGB24 || md.nifti_datatype == NIFTI_TYPE_RGBA32)
  {
    md.has_nontrivial_scaling = false;
  }

  md.qform_code = hdr.qform_code;
  md.sform_code = hdr.sform_code;
  for(int k = 0; k < 4; k++)
  {
    md.sform_matrix[0][k] = hdr.srow_x[k];
    md.sform_matrix[1][k] = hdr.srow_y[k];
    md.sform_matrix[2][k] = hdr.srow_z[k];
  }

  const float32 rotEps = 1.0e-5f;
  if(useAffineIfPresent && hdr.sform_code > 0)
  {
    md.affine_has_flip = hdr.srow_x[0] < 0.0f || hdr.srow_y[1] < 0.0f || hdr.srow_z[2] < 0.0f;
    md.origin = {hdr.srow_x[3], hdr.srow_y[3], hdr.srow_z[3]};
    for(int col = 0; col < 3; col++)
    {
      const float64 cx = hdr.srow_x[col];
      const float64 cy = hdr.srow_y[col];
      const float64 cz = hdr.srow_z[col];
      const float64 mag = std::sqrt(cx * cx + cy * cy + cz * cz);
      md.spacing[col] = mag > std::numeric_limits<float32>::max() ? std::numeric_limits<float32>::infinity() : static_cast<float32>(mag);
      for(int row = 0; row < 3; row++)
      {
        if(row == col)
        {
          continue;
        }
        const float64 nonXComponent = row == 1 ? cy : cz;
        const float64 comp = row == 0 ? cx : nonXComponent;
        if(std::fabs(comp) > rotEps * std::max(mag, 1.0e-6))
        {
          md.affine_has_rotation = true;
        }
      }
    }
  }
  else if(useAffineIfPresent && hdr.qform_code > 0)
  {
    md.affine_has_flip = hdr.pixdim[0] < 0.0f;
    md.origin = {hdr.qoffset_x, hdr.qoffset_y, hdr.qoffset_z};
    const float32 bcdSq = hdr.quatern_b * hdr.quatern_b + hdr.quatern_c * hdr.quatern_c + hdr.quatern_d * hdr.quatern_d;
    if(bcdSq > rotEps)
    {
      md.affine_has_rotation = true;
    }
  }
  else
  {
    md.origin = {0.0f, 0.0f, 0.0f};
  }

  if(useAffineIfPresent && hdr.sform_code <= 0)
  {
    md.affine_has_flip = md.affine_has_flip || hdr.pixdim[1] < 0.0f || hdr.pixdim[2] < 0.0f || hdr.pixdim[3] < 0.0f;
  }

  md.intent_code = hdr.intent_code;
  auto fixedCharsToString = [](const char* src, usize maxLen) {
    usize len = 0;
    while(len < maxLen && src[len] != '\0')
    {
      len++;
    }
    return std::string(src, len);
  };
  md.intent_name = fixedCharsToString(std::data(hdr.intent_name), sizeof(hdr.intent_name));
  md.descrip = fixedCharsToString(std::data(hdr.descrip), sizeof(hdr.descrip));

  return {md};
}

} // namespace nx::core::nifti
