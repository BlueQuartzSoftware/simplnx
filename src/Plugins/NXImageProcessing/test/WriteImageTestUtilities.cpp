#include "WriteImageTestUtilities.hpp"

#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Utilities/ImageIO/IImageIO.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOFactory.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"

#include <cstring>

namespace write_image_test
{
namespace
{
void CheckDatasetLayout(const hdf5::H5DatasetIO& dataset, ShapeType shape, DataType type)
{
  REQUIRE((dataset.getId() > 0));
  REQUIRE(dataset.isValid());
  const auto actualType = dataset.getDataType();
  SIMPLNX_RESULT_REQUIRE_VALID(actualType);
  REQUIRE((actualType.value() == type));
  shape.push_back(1);
  REQUIRE((dataset.getDimensions() == shape));
}
} // namespace

void CheckDataset(const std::filesystem::path& file, const std::string& datasetPath, const ShapeType& shape, DataType type)
{
  REQUIRE_FALSE(datasetPath.empty());
  auto fileIO = hdf5::H5FileIO::ReadFile(file);
  REQUIRE(fileIO.isValid());
  CheckDatasetLayout(fileIO.openDataset(datasetPath), shape, type);
}

Arguments WriteArguments(const DataPath& input, const std::filesystem::path& output)
{
  const WriteImageFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WriteImageFilter::k_ImageGeomPath_Key, std::make_any<DataPath>(input.getParent().getParent()));
  args.insertOrAssign(WriteImageFilter::k_ImageArrayPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(WriteImageFilter::k_FileName_Key, std::make_any<std::filesystem::path>(output));
  args.insertOrAssign(WriteImageFilter::k_Plane_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(WriteImageFilter::k_TotalIndexDigits_Key, std::make_any<int32>(3));
  return args;
}

template <class T>
std::vector<T> Decode(const std::filesystem::path& path, usize width, usize height, usize components)
{
  const auto imageIO = CreateImageIO(path);
  SIMPLNX_RESULT_REQUIRE_VALID(imageIO);
  REQUIRE((imageIO.value() != nullptr));
  const auto metadata = imageIO.value()->readMetadata(path);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  REQUIRE((metadata.value().data_type == GetDataType<T>()));
  REQUIRE((metadata.value().width == width));
  REQUIRE((metadata.value().height == height));
  REQUIRE((metadata.value().num_components == components));
  REQUIRE((metadata.value().num_pages == 1));
  std::vector<T> values(width * height * components);
  std::vector<uint8> bytes(values.size() * sizeof(T));
  const auto read = imageIO.value()->readPixelData(path, std::span<uint8>(bytes));
  SIMPLNX_RESULT_REQUIRE_VALID(read);
  std::memcpy(values.data(), bytes.data(), bytes.size());
  return values;
}

template std::vector<uint8> Decode<uint8>(const std::filesystem::path&, usize, usize, usize);
template std::vector<uint16> Decode<uint16>(const std::filesystem::path&, usize, usize, usize);
template std::vector<float32> Decode<float32>(const std::filesystem::path&, usize, usize, usize);
} // namespace write_image_test
