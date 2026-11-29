#include "WriteImageTestUtilities.hpp"

#include "NXImageProcessing/Filters/ReadMhaFileFilter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Utilities/ImageIO/IImageIO.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOFactory.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/FileIO.hpp"

#include <array>
#include <cstring>
#include <numbers>

namespace write_image_test
{
namespace
{
const DataPath k_Geometry({"Image Geometry"});

void CheckDatasetLayout(const hdf5::DatasetIO& dataset, ShapeType shape, DataType type)
{
  REQUIRE((dataset.getId() > 0));
  REQUIRE(dataset.isValid());
  const auto actualType = dataset.getDataType();
  SIMPLNX_RESULT_REQUIRE_VALID(actualType);
  REQUIRE((actualType.value() == type));
  shape.push_back(1);
  REQUIRE((dataset.getDimensions() == shape));
}

void CheckPlaneGeometry(const ImageGeom& geometry)
{
  REQUIRE((geometry.getDimensions() == SizeVec3Type{3, 1, 1}));
  REQUIRE((geometry.getSpacing() == FloatVec3Type{1, 2, 1}));
  REQUIRE((geometry.getOrigin() == FloatVec3Type{4, 5, 0}));
}
} // namespace

void SetGeometry(DataStructure& dataStructure)
{
  auto* geometryPtr = dataStructure.getDataAs<ImageGeom>(k_Geometry);
  REQUIRE((geometryPtr != nullptr));
  const auto spacing = geometryPtr->setSpacing({1, 2, 3});
  SIMPLNX_RESULT_REQUIRE_VALID(spacing);
  const auto origin = geometryPtr->setOrigin({4, 5, 6});
  SIMPLNX_RESULT_REQUIRE_VALID(origin);
  geometryPtr->setUnits(IGeometry::LengthUnit::Millimeter);
}

void CheckGeometry(const DataStructure& dataStructure, const SizeVec3Type& dimensions)
{
  const auto* geometryPtr = dataStructure.getDataAs<ImageGeom>(k_Geometry);
  REQUIRE((geometryPtr != nullptr));
  REQUIRE((geometryPtr->getDimensions() == dimensions));
  REQUIRE((geometryPtr->getSpacing() == FloatVec3Type{1, 2, 3}));
  REQUIRE((geometryPtr->getOrigin() == FloatVec3Type{4, 5, 6}));
  REQUIRE((geometryPtr->getUnits() == IGeometry::LengthUnit::Millimeter));
}

std::vector<float32> ReadSamples(const DataStructure& dataStructure, const DataPath& path, const ShapeType& shape, IDataStore::StoreType storage)
{
  const auto* arrayPtr = dataStructure.getDataAs<Float32ArrayType>(path);
  REQUIRE((arrayPtr != nullptr));
  REQUIRE((arrayPtr->getTupleShape() == shape));
  REQUIRE((arrayPtr->getComponentShape() == ShapeType{1}));
  const auto& store = arrayPtr->getDataStoreRef();
  REQUIRE((store.getStoreType() == storage));
  if(storage == IDataStore::StoreType::OutOfCore)
  {
    unit_test::RequireDiskBackedStore(*arrayPtr);
  }
  std::vector<float32> samples(arrayPtr->getSize());
  const auto read = store.copyIntoBuffer(0, nonstd::span<float32>(samples.data(), samples.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(read);
  return samples;
}

void CheckDataset(const std::filesystem::path& file, const std::string& datasetPath, const ShapeType& shape, DataType type)
{
  REQUIRE_FALSE(datasetPath.empty());
  auto fileIO = hdf5::FileIO::ReadFile(file);
  REQUIRE(fileIO.isValid());
  CheckDatasetLayout(fileIO.openDataset(datasetPath), shape, type);
}

void CheckSavedSamples(const std::filesystem::path& file, const DataPath& path, const ShapeType& shape, const std::vector<float32>& expected)
{
  auto fileIO = hdf5::FileIO::ReadFile(file);
  REQUIRE(fileIO.isValid());
  auto dataset = fileIO.openDataset("DataStructure/" + path.toString());
  CheckDatasetLayout(dataset, shape, DataType::float32);
  std::vector<float32> samples(expected.size());
  const auto read = dataset.readIntoSpan<float32>(nonstd::span<float32>(samples.data(), samples.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(read);
  REQUIRE((samples == expected));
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

template std::vector<float32> Decode<float32>(const std::filesystem::path&, usize, usize, usize);
template std::vector<uint8> Decode<uint8>(const std::filesystem::path&, usize, usize, usize);

std::vector<float32> QuantitativeSamples(usize pattern)
{
  constexpr auto k_Pi = std::numbers::pi_v<float32>;
  constexpr auto k_HalfPi = k_Pi / 2.0F;
  constexpr float32 k_Tangent = 1.5574077246549022305F;
  constexpr std::array<std::array<float32, 6>, 3> k_Samples{
      {{0, k_HalfPi, k_Pi, k_Pi, k_HalfPi, 0}, {-k_HalfPi, 0, k_HalfPi, k_HalfPi, 0, -k_HalfPi}, {0, k_Tangent, -k_Tangent, -k_Tangent, k_Tangent, 0}}};
  return {k_Samples.at(pattern).begin(), k_Samples.at(pattern).end()};
}

void CheckQuantitativeSlices(const std::filesystem::path& output, const std::vector<float32>& expected, IDataStore::StoreType storage, bool checkDisplay)
{
  for(usize slice = 0; slice < 2; ++slice)
  {
    CAPTURE(slice);
    const std::string suffix = slice == 0 ? "_000" : "_001";
    const ReadMhaFileFilter reader;
    auto args = reader.getDefaultArguments();
    args.insertOrAssign(ReadMhaFileFilter::k_InputFilePath_Key, std::make_any<std::filesystem::path>(output / ("raw" + suffix + ".mha")));
    args.insertOrAssign(ReadMhaFileFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(k_Geometry));
    args.insertOrAssign(ReadMhaFileFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>("CellData"));
    args.insertOrAssign(ReadMhaFileFilter::k_ImageDataArrayName_Key, std::make_any<std::string>("Pixels"));
    DataStructure raw;
    const auto read = reader.execute(raw, args);
    SIMPLNX_RESULT_REQUIRE_VALID(read.result);
    const auto pixels = ReadSamples(raw, DataPath({"Image Geometry", "CellData", "Pixels"}), {1, 1, 3}, storage);
    const auto* geometryPtr = raw.getDataAs<ImageGeom>(k_Geometry);
    REQUIRE((geometryPtr != nullptr));
    CheckPlaneGeometry(*geometryPtr);
    for(usize column = 0; column < 3; ++column)
    {
      REQUIRE((pixels.at(column) == expected.at((slice * 3) + column)));
    }
    unit_test::CheckArraysInheritTupleDims(raw);
    if(checkDisplay)
    {
      const auto tiffPath = output / ("raw" + suffix + ".tif");
      REQUIRE((Decode<float32>(tiffPath, 3, 1) == pixels));
      const auto io = CreateImageIO(tiffPath);
      SIMPLNX_RESULT_REQUIRE_VALID(io);
      const auto metadata = io.value()->readMetadata(tiffPath);
      SIMPLNX_RESULT_REQUIRE_VALID(metadata);
      REQUIRE((metadata.value().spacing == FloatVec3Type{1, 2, 1}));
      REQUIRE((metadata.value().origin == FloatVec3Type{4, 5, 0}));
      const auto display = Decode<uint8>(output / ("display" + suffix + ".png"), 3, 1, 3);
      const std::vector<uint8> expectedDisplay = slice == 0 ? std::vector<uint8>{0, 0, 0, 127, 127, 127, 255, 255, 255} : std::vector<uint8>{255, 255, 255, 127, 127, 127, 0, 0, 0};
      REQUIRE((display == expectedDisplay));
    }
  }
}
} // namespace write_image_test
