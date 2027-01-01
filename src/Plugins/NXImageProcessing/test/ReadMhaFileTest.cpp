#include "simplnx/UnitTest/ReaderGeometryTest.hpp"

#include <catch2/catch.hpp>

#include "NXImageProcessing/Filters/Algorithms/ReadMhaFile.hpp"
#include "NXImageProcessing/Filters/ReadMhaFileFilter.hpp"
#include "NXImageProcessing/utils/MetaImageUtilities.hpp"

#include "NXImageProcessing/NXImageProcessing_test_dirs.hpp"

#include "simplnx/Common/Bit.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/Uuid.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/CropGeometryParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/UnitTest/AlgorithmTestScope.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

using namespace nx::core;
using namespace nx::core::unit_test;

namespace
{
fs::path MhaOutputDir()
{
  fs::path dir = fs::path(std::string(nx::core::unit_test::k_BinaryTestOutputDir.view())) / "ReadMhaFile";
  fs::create_directories(dir);
  return dir;
}

// Writes an attached MetaImage: ASCII "Key = Value" header lines, then the
// binary data appended immediately after the ElementDataFile line's newline.
// `headerLines` must already end with an "ElementDataFile = LOCAL" line.
void WriteMhaAttached(const fs::path& path, const std::vector<std::string>& headerLines, const std::vector<uint8_t>& data)
{
  std::ofstream ofs(path, std::ios::binary);
  REQUIRE(ofs.is_open());
  for(const auto& line : headerLines)
  {
    ofs << line << "\n";
  }
  if(!data.empty())
  {
    ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  }
}

template <typename T>
std::vector<uint8_t> ToBytes(const std::vector<T>& values)
{
  std::vector<uint8_t> out(values.size() * sizeof(T));
  std::memcpy(out.data(), values.data(), out.size());
  return out;
}

Arguments MakeMhaArgs(const fs::path& inputFile, const DataPath& geomPath, const std::string& amName, const std::string& arrName,
                      const CropGeometryParameter::ValueType& crop = CropGeometryParameter::ValueType{})
{
  Arguments args;
  args.insertOrAssign(ReadMhaFileFilter::k_InputFilePath_Key, std::make_any<FileSystemPathParameter::ValueType>(inputFile));
  args.insertOrAssign(ReadMhaFileFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));
  args.insertOrAssign(ReadMhaFileFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(ReadMhaFileFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(amName));
  args.insertOrAssign(ReadMhaFileFilter::k_ImageDataArrayName_Key, std::make_any<std::string>(arrName));
  args.insertOrAssign(ReadMhaFileFilter::k_ApplyImageTransformation_Key, std::make_any<bool>(false));
  args.insertOrAssign(ReadMhaFileFilter::k_InterpolationType_Key, std::make_any<ChoicesParameter::ValueType>(0ULL));
  args.insertOrAssign(ReadMhaFileFilter::k_TransposeTransformMatrix_Key, std::make_any<bool>(false));
  args.insertOrAssign(ReadMhaFileFilter::k_SaveImageTransformation_Key, std::make_any<bool>(false));
  args.insertOrAssign(ReadMhaFileFilter::k_TransformationMatrixPath_Key, std::make_any<ArrayCreationParameter::ValueType>(geomPath.createChildPath("TransformationMatrix")));
  return args;
}

template <typename T>
void RequireMhaArrayEquals(const DataStructure& dataStructure, const DataPath& arrPath, const std::vector<T>& expected)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(arrPath));
  const auto& store = dataStructure.getDataRefAs<DataArray<T>>(arrPath).getDataStoreRef();
  REQUIRE(store.getSize() == expected.size());
  for(usize i = 0; i < expected.size(); i++)
  {
    if(store[i] != expected[i])
    {
      UNSCOPED_INFO(fmt::format("Mismatch at index {}: expected {}, got {}", i, expected[i], store[i]));
      REQUIRE(store[i] == expected[i]);
    }
  }
}
} // namespace

namespace
{
void ExecuteMhaWithSavedTransform(const ReadMhaFileFilter& filter, DataStructure& dataStructure, const Arguments& args)
{
  auto result = filter.execute(dataStructure, args);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while) -- The project assertion macro uses a do-while wrapper.
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
}

void CheckMhaSavedTransformPath(unit_test::AlgorithmTestScope* algorithmTestScopePtr)
{
  const fs::path inputPath = MhaOutputDir() / ("nested-saved-transform-" + Uuid::GenerateV4().str() + ".mha");
  const auto removeInput = MakeScopeGuard([&inputPath]() noexcept {
    std::error_code error;
    fs::remove(inputPath, error);
  });
  const std::vector<uint8> expectedPixels = {3, 7, 13, 19, 29, 37, 47, 59};
  WriteMhaAttached(inputPath,
                   {"ObjectType = Image", "NDims = 3", "BinaryData = True", "CompressedData = False", "TransformMatrix = 1 0 0 0 1 0 0 0 1", "Offset = 0 0 0", "CenterOfRotation = 0 0 0",
                    "ElementSpacing = 1 1 1", "DimSize = 2 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                   expectedPixels);
  DataStructure dataStructure;
  REQUIRE((DataGroup::Create(dataStructure, "Image Group") != nullptr));
  auto* decoyPtr = DataGroup::Create(dataStructure, "Image");
  REQUIRE((decoyPtr != nullptr));
  auto* decoyChildPtr = DataGroup::Create(dataStructure, "Keep Me", decoyPtr->getId());
  REQUIRE((decoyChildPtr != nullptr));
  const auto decoyId = decoyPtr->getId();
  const auto decoyChildId = decoyChildPtr->getId();
  const DataPath geometryPath({"Image Group", "Image"});
  const DataPath matrixPath({"Image Group", "Image", "Image Transform"});
  const DataPath pixelsPath({"Image Group", "Image", "Image Cells", "Image Pixels"});
  const ReadMhaFileFilter filter;
  Arguments args = MakeMhaArgs(inputPath, geometryPath, "Image Cells", "Image Pixels");
  args.insertOrAssign(ReadMhaFileFilter::k_ApplyImageTransformation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ReadMhaFileFilter::k_SaveImageTransformation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ReadMhaFileFilter::k_TransformationMatrixPath_Key, std::make_any<ArrayCreationParameter::ValueType>(matrixPath));
  const auto preflight = filter.preflight(dataStructure, args);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while) -- The project assertion macro uses a do-while wrapper.
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  // MHA preflight declares the saved input matrix; transform actions stay internal to execute.
  bool declaresMatrix = false;
  for(const auto& action : preflight.output_actions.value().actions)
  {
    const auto* creationActionPtr = dynamic_cast<const IDataCreationAction*>(action.get());
    if(creationActionPtr != nullptr && creationActionPtr->getCreatedPath() == matrixPath)
    {
      declaresMatrix = true;
    }
  }
  CHECK(declaresMatrix);
  const auto before = GetAlgorithmPathExecutionCounts();
  if(algorithmTestScopePtr != nullptr)
  {
    algorithmTestScopePtr->execute([&] { ExecuteMhaWithSavedTransform(filter, dataStructure, args); });
  }
  else
  {
    ExecuteMhaWithSavedTransform(filter, dataStructure, args);
  }
  if(algorithmTestScopePtr == nullptr)
  {
    const auto after = GetAlgorithmPathExecutionCounts();
    CHECK((after.out_of_core_on_out_of_core_store > before.out_of_core_on_out_of_core_store));
    CHECK((after.in_core == before.in_core));
    CHECK((after.out_of_core_on_in_memory_store == before.out_of_core_on_in_memory_store));
  }

  const auto& geometry = unit_test::GetRequiredData<ImageGeom>(dataStructure, geometryPath);
  CHECK((geometry.getDimensions() == SizeVec3Type{2, 2, 2}));
  CHECK((geometry.getOrigin() == FloatVec3Type{0, 0, 0}));
  CHECK((geometry.getSpacing() == FloatVec3Type{1, 1, 1}));
  const auto& matrix = unit_test::GetRequiredData<Float32ArrayType>(dataStructure, matrixPath);
  REQUIRE((RequireTupleCount(matrix.getNumberOfTuples()) == 1));
  REQUIRE((matrix.getNumberOfComponents() == 16));
  constexpr std::array<float32, 16> k_ExpectedMatrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  for(usize index = 0; index < k_ExpectedMatrix.size(); ++index)
  {
    CHECK((matrix[index] == k_ExpectedMatrix.at(index)));
  }
  const auto& pixels = unit_test::GetRequiredData<UInt8ArrayType>(dataStructure, pixelsPath);
  REQUIRE((pixels.getTupleShape().copyDimensions() == ShapeType{2, 2, 2}));
  REQUIRE((pixels.getNumberOfComponents() == 1));
  for(usize index = 0; index < expectedPixels.size(); ++index)
  {
    CHECK((pixels[index] == expectedPixels[index]));
  }
  if(algorithmTestScopePtr == nullptr)
  {
    unit_test::RequireDiskBackedStore(pixels);
    unit_test::RequireDiskBackedStore(matrix);
  }
  CHECK((dataStructure.getTopLevelData().size() == 2));
  CHECK((unit_test::GetRequiredData<DataGroup>(dataStructure, DataPath({"Image"})).getId() == decoyId));
  CHECK((unit_test::GetRequiredData<DataGroup>(dataStructure, DataPath({"Image", "Keep Me"})).getId() == decoyChildId));
  CHECK_FALSE(dataStructure.containsData(DataPath({"Image Group", ".Image"})));
  CHECK_FALSE(dataStructure.containsData(DataPath({".Image Group"})));
  CHECK_FALSE(dataStructure.containsData(DataPath({".Image"})));
  CHECK_FALSE(dataStructure.containsData(DataPath({"Image Group", "Image", ".Image Transform"})));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: nested geometry preserves saved transform child path", "[NXImageProcessing][ReadMhaFileFilter][NestedPaths]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);
  CheckMhaSavedTransformPath(&algorithmTestScope);
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: nested geometry preserves saved transform child path with real OOC stores", "[NXImageProcessing][ReadMhaFileFilter][NestedPaths][.OocStoreContract]")
{
  REQUIRE(data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"));
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  REQUIRE_FALSE(ForceInCoreAlgorithm());
  REQUIRE_FALSE(ForceOocAlgorithm());
  CheckMhaSavedTransformPath(nullptr);
}

TEST_CASE("NXImageProcessing::MetaImageUtilities: ElementType string -> DataType map", "[NXImageProcessing][ReadMhaFileFilter]")
{
  using mhd::MetTypeToSimplnx;
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_CHAR")).first == DataType::int8);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_UCHAR")).first == DataType::uint8);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_SHORT")).first == DataType::int16);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_USHORT")).first == DataType::uint16);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_INT")).first == DataType::int32);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_UINT")).first == DataType::uint32);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_LONG")).first == DataType::int32); // MetaIO MET_LONG == 4 bytes
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_LONG")).second == 4);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_ULONG")).first == DataType::uint32);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_LONG_LONG")).first == DataType::int64);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_ULONG_LONG")).first == DataType::uint64);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_FLOAT")).first == DataType::float32);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_DOUBLE")).first == DataType::float64);
  REQUIRE(unit_test::RequireValue(MetTypeToSimplnx("MET_DOUBLE")).second == 8);
  REQUIRE_FALSE(MetTypeToSimplnx("MET_STRING").has_value());
  REQUIRE_FALSE(MetTypeToSimplnx("nonsense").has_value());
}

TEST_CASE("NXImageProcessing::MetaImageUtilities: parse scalar 2D header (compressed)", "[NXImageProcessing][ReadMhaFileFilter]")
{
  const fs::path p = MhaOutputDir() / "hdr_scalar2d.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "BinaryDataByteOrderMSB = False", "CompressedData = True", "TransformMatrix = 1 0 0 1", "Offset = -1 2",
                    "CenterOfRotation = 0 0", "ElementSpacing = 0.5 0.75", "DimSize = 4 3", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                   {});

  const auto result = mhd::ReadMetaImageHeader(p);
  REQUIRE(result.valid());
  const auto& md = result.value();
  REQUIRE(md.n_dims == 2);
  REQUIRE(md.data_type == DataType::uint8);
  REQUIRE(md.component_count == 1);
  REQUIRE(md.dimensions == std::array<usize, 3>{4, 3, 1}); // Z=1 for 2D
  REQUIRE(md.spacing[0] == Approx(0.5f));
  REQUIRE(md.spacing[1] == Approx(0.75f));
  REQUIRE(md.origin[0] == Approx(-1.0f));
  REQUIRE(md.origin[1] == Approx(2.0f));
  REQUIRE(md.encoding == mhd::Encoding::Compressed);
  REQUIRE(md.byte_swap_required == false); // little-endian on a little-endian host
  REQUIRE(md.detached == false);
  REQUIRE(md.data_start_offset > 0);
  REQUIRE(md.transform_matrix == std::vector<float64>{1, 0, 0, 1});
}

TEST_CASE("NXImageProcessing::MetaImageUtilities: parse 3D multi-component raw header", "[NXImageProcessing][ReadMhaFileFilter]")
{
  const fs::path p = MhaOutputDir() / "hdr_3d_multicomp.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 3", "BinaryData = True", "CompressedData = False", "ElementNumberOfChannels = 2", "ElementSpacing = 1 2 3", "Offset = 0 0 0", "DimSize = 5 4 3",
                    "ElementType = MET_FLOAT", "ElementDataFile = LOCAL"},
                   {});
  const auto result = mhd::ReadMetaImageHeader(p);
  REQUIRE(result.valid());
  const auto& md = result.value();
  REQUIRE(md.n_dims == 3);
  REQUIRE(md.dimensions == std::array<usize, 3>{5, 4, 3});
  REQUIRE(md.component_count == 2);
  REQUIRE(md.data_type == DataType::float32);
  REQUIRE(md.spacing[2] == Approx(3.0f));
  REQUIRE(md.encoding == mhd::Encoding::Raw);
}

TEST_CASE("NXImageProcessing::MetaImageUtilities: big-endian flag sets byteSwapRequired", "[NXImageProcessing][ReadMhaFileFilter]")
{
  const fs::path p = MhaOutputDir() / "hdr_bigendian.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "BinaryDataByteOrderMSB = True", "CompressedData = False", "ElementSpacing = 1 1", "DimSize = 2 2",
                    "ElementType = MET_SHORT", "ElementDataFile = LOCAL"},
                   {});
  const auto result = mhd::ReadMetaImageHeader(p);
  REQUIRE(result.valid());
  const auto& md = result.value();
  // On the (little-endian) CI/dev host, a big-endian file requires a swap.
  const bool hostIsLittle = (nx::core::CheckEndian() == nx::core::endian::little);
  REQUIRE(md.byte_swap_required == hostIsLittle);
}

TEST_CASE("NXImageProcessing::MetaImageUtilities: detached .mhd resolves sibling .raw", "[NXImageProcessing][ReadMhaFileFilter]")
{
  // Create the sibling raw file, then a .mhd that points at it by name.
  const fs::path raw = MhaOutputDir() / "vol_detached.raw";
  {
    std::ofstream ofs(raw, std::ios::binary);
    REQUIRE(ofs.is_open());
    const std::vector<uint8_t> bytes(2ULL * 2, 0);
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }
  const fs::path mhd = MhaOutputDir() / "vol_detached.mhd";
  {
    std::ofstream ofs(mhd, std::ios::binary);
    REQUIRE(ofs.is_open());
    for(const char* linePtr :
        {"ObjectType = Image", "NDims = 2", "BinaryData = True", "CompressedData = False", "ElementSpacing = 1 1", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = vol_detached.raw"})
    {
      ofs << linePtr << "\n";
    }
  }
  const auto result = mhd::ReadMetaImageHeader(mhd);
  REQUIRE(result.valid());
  const auto& md = result.value();
  REQUIRE(md.detached == true);
  REQUIRE(md.data_start_offset == 0);
  REQUIRE(md.data_file_path.filename() == fs::path("vol_detached.raw"));
}

TEST_CASE("NXImageProcessing::MetaImageUtilities: rejects bad headers", "[NXImageProcessing][ReadMhaFileFilter]")
{
  SECTION("unsupported ElementType")
  {
    const fs::path p = MhaOutputDir() / "hdr_bad_type.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "DimSize = 2 2", "ElementType = MET_STRING", "ElementDataFile = LOCAL"}, {});
    REQUIRE(mhd::ReadMetaImageHeader(p).invalid());
  }
  SECTION("NDims not 2 or 3")
  {
    const fs::path p = MhaOutputDir() / "hdr_4d.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 4", "DimSize = 2 2 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"}, {});
    REQUIRE(mhd::ReadMetaImageHeader(p).invalid());
  }
  SECTION("Dimension and channel diagnostics")
  {
    struct HeaderCase
    {
      std::string dimensions;
      std::string size;
      std::string channels;
      int32 code;
    };
    const auto header = GENERATE(from_range(std::vector<HeaderCase>{{"bad", "2 2", "1", -35806}, {"2", "2 bad", "1", -35815}, {"2", "2 2", "bad", -35816}, {"3", "2 2", "1", -35817}}));
    CAPTURE(header.code);
    const fs::path path = MhaOutputDir() / "hdr_bad_dimensions.mha";
    WriteMhaAttached(
        path, {"ObjectType = Image", "NDims = " + header.dimensions, "DimSize = " + header.size, "ElementNumberOfChannels = " + header.channels, "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
        {});
    const auto result = mhd::ReadMetaImageHeader(path);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == header.code);
  }
  SECTION("ObjectType not Image")
  {
    const fs::path p = MhaOutputDir() / "hdr_not_image.mha";
    WriteMhaAttached(p, {"ObjectType = Tube", "NDims = 2", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"}, {});
    REQUIRE(mhd::ReadMetaImageHeader(p).invalid());
  }
  SECTION("BinaryData = False (ASCII data)")
  {
    const fs::path p = MhaOutputDir() / "hdr_ascii.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "BinaryData = False", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"}, {});
    REQUIRE(mhd::ReadMetaImageHeader(p).invalid());
  }
  SECTION("no ElementDataFile tag")
  {
    const fs::path p = MhaOutputDir() / "hdr_no_datafile.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "DimSize = 2 2", "ElementType = MET_UCHAR"}, {});
    REQUIRE(mhd::ReadMetaImageHeader(p).invalid());
  }
}

TEST_CASE("NXImageProcessing::MetaImageUtilities: rejects nonzero HeaderSize", "[NXImageProcessing][ReadMhaFileFilter]")
{
  // MetaIO honors HeaderSize (metaImage.cxx ~2352/2367); this reader cannot, so a nonzero
  // value is rejected rather than silently dropped (which would read the wrong voxels).
  SECTION("HeaderSize = 8 -> -35814")
  {
    const fs::path p = MhaOutputDir() / "hdr_headersize8.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "BinaryData = True", "HeaderSize = 8", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"}, {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.invalid());
    REQUIRE(result.errors()[0].code == -35814);
  }
  SECTION("HeaderSize = -1 (seek-from-end sentinel) -> -35814")
  {
    const fs::path p = MhaOutputDir() / "hdr_headersize_neg1.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "BinaryData = True", "HeaderSize = -1", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"}, {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.invalid());
    REQUIRE(result.errors()[0].code == -35814);
  }
  SECTION("HeaderSize = 0 is a no-op and accepted")
  {
    const fs::path p = MhaOutputDir() / "hdr_headersize0.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "BinaryData = True", "HeaderSize = 0", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                     std::vector<uint8_t>(2ULL * 2, 0));
    REQUIRE(mhd::ReadMetaImageHeader(p).valid());
  }
}

TEST_CASE("NXImageProcessing::MetaImageUtilities: numeric booleans and multi-alias precedence", "[NXImageProcessing][ReadMhaFileFilter]")
{
  const bool hostIsLittle = (nx::core::CheckEndian() == nx::core::endian::little);

  SECTION("CompressedData = 1 (numeric) is treated as compressed")
  {
    // MetaIO decides booleans on the first char only, so "1" == true. The old whole-string
    // "== true" check mis-read this as raw.
    const fs::path p = MhaOutputDir() / "hdr_numeric_compressed.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "BinaryData = True", "CompressedData = 1", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"}, {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.valid());
    REQUIRE(result.value().encoding == mhd::Encoding::Compressed);
  }
  SECTION("BinaryDataByteOrderMSB = T (numeric-form true) sets the byteswap flag")
  {
    const fs::path p = MhaOutputDir() / "hdr_msb_t.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "BinaryData = True", "BinaryDataByteOrderMSB = T", "DimSize = 2 2", "ElementType = MET_SHORT", "ElementDataFile = LOCAL"}, {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.valid());
    REQUIRE(result.value().byte_swap_required == hostIsLittle); // big-endian file on a little-endian host
  }
  SECTION("origin precedence: Origin wins over Offset and Position regardless of file order")
  {
    // MetaIO reads Position, then Offset, then Origin into m_Offset (last wins).
    const fs::path p = MhaOutputDir() / "hdr_origin_precedence.mha";
    WriteMhaAttached(
        p, {"ObjectType = Image", "NDims = 2", "BinaryData = True", "Origin = 3 3", "Offset = 2 2", "Position = 1 1", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"}, {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.valid());
    REQUIRE(result.value().origin[0] == Approx(3.0f));
    REQUIRE(result.value().origin[1] == Approx(3.0f));
  }
  SECTION("origin precedence: ImagePosition wins over Origin")
  {
    const fs::path p = MhaOutputDir() / "hdr_imageposition.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "BinaryData = True", "Origin = 3 3", "ImagePosition = 7 7", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"}, {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.valid());
    REQUIRE(result.value().origin[0] == Approx(7.0f));
    REQUIRE(result.value().origin[1] == Approx(7.0f));
  }
  SECTION("byte-order precedence: BinaryDataByteOrderMSB overrides ElementByteOrderMSB")
  {
    // ElementByteOrderMSB says big-endian, BinaryDataByteOrderMSB says little-endian; the
    // latter wins, so on any host no swap is required for a little-endian file.
    const fs::path p = MhaOutputDir() / "hdr_byteorder_precedence.mha";
    WriteMhaAttached(
        p,
        {"ObjectType = Image", "NDims = 2", "BinaryData = True", "ElementByteOrderMSB = True", "BinaryDataByteOrderMSB = False", "DimSize = 2 2", "ElementType = MET_SHORT", "ElementDataFile = LOCAL"},
        {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.valid());
    REQUIRE(result.value().byte_swap_required == !hostIsLittle); // little-endian file wins
  }
  SECTION("transform precedence: TransformMatrix wins over Rotation and Orientation")
  {
    const fs::path p = MhaOutputDir() / "hdr_transform_precedence.mha";
    WriteMhaAttached(p,
                     {"ObjectType = Image", "NDims = 2", "BinaryData = True", "Orientation = 1 0 0 1", "Rotation = 0 1 1 0", "TransformMatrix = 2 0 0 2", "DimSize = 2 2", "ElementType = MET_UCHAR",
                      "ElementDataFile = LOCAL"},
                     {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.valid());
    REQUIRE(result.value().transform_matrix == std::vector<float64>{2, 0, 0, 2});
  }
}

TEST_CASE("NXImageProcessing::MetaImageUtilities: ElementDataFile LIST vs single filename classification", "[NXImageProcessing][ReadMhaFileFilter]")
{
  SECTION("a name whose first 4 chars are LIST is rejected (-35807)")
  {
    // MetaIO treats first-4-chars == "LIST" as a multi-file list (metaImage.cxx ~1230); a
    // literal "LISTfoo.raw" must be rejected, not mis-opened as a data file.
    const fs::path p = MhaOutputDir() / "hdr_list_prefix.mha";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "BinaryData = True", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LISTfoo.raw"}, {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.invalid());
    REQUIRE(result.errors()[0].code == -35807);
  }
  SECTION("a single detached filename containing spaces is accepted, not misread as multi-file")
  {
    const fs::path raw = MhaOutputDir() / "my scan data.raw";
    {
      std::ofstream ofs(raw, std::ios::binary);
      REQUIRE(ofs.is_open());
      const std::vector<uint8_t> bytes(2ULL * 2, 0);
      ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    const fs::path p = MhaOutputDir() / "hdr_spaced_filename.mhd";
    WriteMhaAttached(p, {"ObjectType = Image", "NDims = 2", "BinaryData = True", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = my scan data.raw"}, {});
    const auto result = mhd::ReadMetaImageHeader(p);
    REQUIRE(result.valid());
    REQUIRE(result.value().detached == true);
    REQUIRE(result.value().data_file_path.filename() == fs::path("my scan data.raw"));
  }
}

namespace
{
// Compress @p data as a raw ZLIB stream (windowBits 15) -- the MetaImage
// CompressedData wire format. (The reader's 15+32 auto-detect also accepts gzip,
// but real .mha payloads are zlib, so tests exercise the zlib path.)
std::vector<uint8_t> ZlibCompress(const std::vector<uint8_t>& data)
{
  z_stream zs{};
  REQUIRE(deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
  std::vector<uint8_t> out(deflateBound(&zs, static_cast<uLong>(data.size())));
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast) zlib reads next_in through a legacy mutable pointer.
  zs.next_in = const_cast<Bytef*>(data.data());
  zs.avail_in = static_cast<uInt>(data.size());
  zs.next_out = out.data();
  zs.avail_out = static_cast<uInt>(out.size());
  const int rc = deflate(&zs, Z_FINISH);
  REQUIRE(rc == Z_STREAM_END);
  out.resize(zs.total_out);
  deflateEnd(&zs);
  return out;
}
} // namespace

TEST_CASE("NXImageProcessing::MetaImageDataReader: raw + zlib readBytes", "[NXImageProcessing][ReadMhaFileFilter]")
{
  std::vector<int16_t> values(4ULL * 3 * 2);
  for(size_t i = 0; i < values.size(); i++)
  {
    values[i] = static_cast<int16>(static_cast<int16_t>(i) - 5);
  }
  const std::vector<uint8_t> raw = ToBytes(values);

  for(bool compressed : {false, true})
  {
    DYNAMIC_SECTION("compressed=" << (compressed ? "true" : "false"))
    {
      const fs::path p = MhaOutputDir() / (compressed ? "reader_zlib.mha" : "reader_raw.mha");
      WriteMhaAttached(p,
                       {"ObjectType = Image", "NDims = 3", "BinaryData = True", "BinaryDataByteOrderMSB = False", compressed ? "CompressedData = True" : "CompressedData = False",
                        "ElementSpacing = 1 1 1", "DimSize = 4 3 2", "ElementType = MET_SHORT", "ElementDataFile = LOCAL"},
                       compressed ? ZlibCompress(raw) : raw);

      const auto mdResult = mhd::ReadMetaImageHeader(p);
      REQUIRE(mdResult.valid());
      auto readerResult = mhd::MetaImageDataReader::Create(mdResult.value());
      REQUIRE(readerResult.valid());
      auto& reader = *readerResult.value();

      std::vector<int16_t> readBack(values.size());
      const auto r = reader.readBytes(readBack.data(), readBack.size() * sizeof(int16_t));
      REQUIRE(r.valid());
      REQUIRE(readBack == values);

      // Reading past the end must fail with a short-read error.
      int16_t extra = 0;
      REQUIRE(reader.readBytes(&extra, sizeof(int16_t)).invalid());
    }
  }
}

namespace
{
const DataPath k_AlgoGeomPath({"ImageGeometry"});
const std::string k_AlgoCellDataName = "CellData";
const std::string k_AlgoArrayName = "ImageData";

DataPath AlgoImageDataPath()
{
  return k_AlgoGeomPath.createChildPath(k_AlgoCellDataName).createChildPath(k_AlgoArrayName);
}

// Mirrors what ReadMhaFileFilter::preflight creates: ImageGeom + cell AM + typed
// DataArray sized to destDims (X,Y,Z) tuples with `comp` components. The cell AM
// tuple dims are [Z, Y, X].
DataStructure BuildMhaTarget(DataType dataType, const std::array<usize, 3>& destDims, usize comp)
{
  DataStructure dataStructure;
  const CreateImageGeometryAction::DimensionType dims = {destDims[0], destDims[1], destDims[2]};
  const CreateImageGeometryAction::OriginType origin = {0.0f, 0.0f, 0.0f};
  const CreateImageGeometryAction::SpacingType spacing = {1.0f, 1.0f, 1.0f};
  auto geomAction = CreateImageGeometryAction(k_AlgoGeomPath, dims, origin, spacing, k_AlgoCellDataName, IGeometry::LengthUnit::Unspecified);
  REQUIRE(geomAction.apply(dataStructure, IDataAction::Mode::Execute).valid());
  const std::vector<usize> tupleDims = {destDims[2], destDims[1], destDims[0]}; // [Z, Y, X]
  auto arrayAction = CreateArrayAction(dataType, TupleShapeType::FromStorage(tupleDims), {comp}, AlgoImageDataPath());
  REQUIRE(arrayAction.apply(dataStructure, IDataAction::Mode::Execute).valid());
  return dataStructure;
}

Result<> RunReadMhaFile(DataStructure& dataStructure, const fs::path& inputFile, const CropGeometryParameter::ValueType& crop = {})
{
  ReadMhaFileInputValues inputValues;
  inputValues.input_file_path = inputFile;
  inputValues.image_geometry_path = k_AlgoGeomPath;
  inputValues.cell_attribute_matrix_name = k_AlgoCellDataName;
  inputValues.image_data_array_name = k_AlgoArrayName;
  inputValues.cropping_options = crop;
  const IFilter::MessageHandler messageHandler{};
  const std::atomic_bool shouldCancel{false};
  ReadMhaFile algorithm(dataStructure, messageHandler, shouldCancel, &inputValues);
  return algorithm();
}
} // namespace

TEST_CASE("NXImageProcessing::ReadMhaFile: scalar 3D streams X-fastest [Z,Y,X]", "[NXImageProcessing][ReadMhaFileFilter]")
{
  constexpr usize k_X = 4;
  constexpr usize k_Y = 3;
  constexpr usize k_Z = 2;
  std::vector<int16_t> fileValues(k_X * k_Y * k_Z);
  std::iota(fileValues.begin(), fileValues.end(), static_cast<int16_t>(-5));
  const fs::path p = MhaOutputDir() / "algo_scalar3d.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 3", "BinaryData = True", "BinaryDataByteOrderMSB = False", "CompressedData = False", "ElementSpacing = 1 1 1", "DimSize = 4 3 2",
                    "ElementType = MET_SHORT", "ElementDataFile = LOCAL"},
                   ToBytes(fileValues));

  DataStructure dataStructure = BuildMhaTarget(DataType::int16, {k_X, k_Y, k_Z}, 1);
  REQUIRE(RunReadMhaFile(dataStructure, p).valid());
  const auto& store = dataStructure.getDataRefAs<DataArray<int16>>(AlgoImageDataPath()).getDataStoreRef();
  REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == k_X * k_Y * k_Z);
  for(usize i = 0; i < fileValues.size(); i++)
  {
    REQUIRE(store.getValue(i) == fileValues[i]);
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFile: big-endian data is byteswapped", "[NXImageProcessing][ReadMhaFileFilter]")
{
  constexpr usize k_X = 4;
  constexpr usize k_Y = 3;
  constexpr usize k_Z = 1;
  std::vector<int16_t> logical(k_X * k_Y * k_Z);
  for(usize i = 0; i < logical.size(); i++)
  {
    logical[i] = static_cast<int16_t>(static_cast<int>(i) * 257 - 1000);
  }
  // Serialize big-endian, independent of host endianness.
  std::vector<uint8_t> data(logical.size() * sizeof(int16_t));
  for(usize i = 0; i < logical.size(); i++)
  {
    const auto u = static_cast<uint16_t>(logical[i]);
    data[i * 2 + 0] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    data[i * 2 + 1] = static_cast<uint8_t>(u & 0xFFu);
  }
  const fs::path p = MhaOutputDir() / "algo_bigendian.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "BinaryDataByteOrderMSB = True", "CompressedData = False", "ElementSpacing = 1 1", "DimSize = 4 3",
                    "ElementType = MET_SHORT", "ElementDataFile = LOCAL"},
                   data);
  DataStructure dataStructure = BuildMhaTarget(DataType::int16, {k_X, k_Y, k_Z}, 1);
  REQUIRE(RunReadMhaFile(dataStructure, p).valid());
  const auto& store = dataStructure.getDataRefAs<DataArray<int16>>(AlgoImageDataPath()).getDataStoreRef();
  for(usize i = 0; i < logical.size(); i++)
  {
    REQUIRE(store.getValue(i) == logical[i]);
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFile: numeric CompressedData = 1 round-trips", "[NXImageProcessing][ReadMhaFileFilter]")
{
  // Regression for the ParseBool fix: "CompressedData = 1" must decode as zlib, not be
  // read raw (which short-read errored before).
  constexpr usize k_X = 4;
  constexpr usize k_Y = 3;
  constexpr usize k_Z = 2;
  std::vector<int16_t> fileValues(k_X * k_Y * k_Z);
  std::iota(fileValues.begin(), fileValues.end(), static_cast<int16_t>(-5));
  const fs::path p = MhaOutputDir() / "algo_numeric_compressed.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 3", "BinaryData = True", "BinaryDataByteOrderMSB = False", "CompressedData = 1", "ElementSpacing = 1 1 1", "DimSize = 4 3 2",
                    "ElementType = MET_SHORT", "ElementDataFile = LOCAL"},
                   ZlibCompress(ToBytes(fileValues)));
  DataStructure dataStructure = BuildMhaTarget(DataType::int16, {k_X, k_Y, k_Z}, 1);
  REQUIRE(RunReadMhaFile(dataStructure, p).valid());
  const auto& store = dataStructure.getDataRefAs<DataArray<int16>>(AlgoImageDataPath()).getDataStoreRef();
  REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == k_X * k_Y * k_Z);
  for(usize i = 0; i < fileValues.size(); i++)
  {
    REQUIRE(store.getValue(i) == fileValues[i]);
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFile: BinaryDataByteOrderMSB = T byteswaps to correct values", "[NXImageProcessing][ReadMhaFileFilter]")
{
  // Regression for the ParseBool fix: the numeric-form true "T" must engage the byteswap
  // just like "True"; the old whole-string check left it off and produced wrong values.
  constexpr usize k_X = 4;
  constexpr usize k_Y = 3;
  constexpr usize k_Z = 1;
  std::vector<int16_t> logical(k_X * k_Y * k_Z);
  for(usize i = 0; i < logical.size(); i++)
  {
    logical[i] = static_cast<int16_t>(static_cast<int>(i) * 257 - 1000);
  }
  // Serialize big-endian, independent of host endianness.
  std::vector<uint8_t> data(logical.size() * sizeof(int16_t));
  for(usize i = 0; i < logical.size(); i++)
  {
    const auto u = static_cast<uint16_t>(logical[i]);
    data[i * 2 + 0] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    data[i * 2 + 1] = static_cast<uint8_t>(u & 0xFFu);
  }
  const fs::path p = MhaOutputDir() / "algo_msb_t.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "BinaryDataByteOrderMSB = T", "CompressedData = False", "ElementSpacing = 1 1", "DimSize = 4 3", "ElementType = MET_SHORT",
                    "ElementDataFile = LOCAL"},
                   data);
  DataStructure dataStructure = BuildMhaTarget(DataType::int16, {k_X, k_Y, k_Z}, 1);
  REQUIRE(RunReadMhaFile(dataStructure, p).valid());
  const auto& store = dataStructure.getDataRefAs<DataArray<int16>>(AlgoImageDataPath()).getDataStoreRef();
  for(usize i = 0; i < logical.size(); i++)
  {
    REQUIRE(store.getValue(i) == logical[i]);
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFile: multi-component interleaves channels", "[NXImageProcessing][ReadMhaFileFilter]")
{
  constexpr usize k_Comp = 2;
  constexpr usize k_X = 4;
  constexpr usize k_Y = 2;
  constexpr usize k_Z = 1;
  std::vector<float32> fileValues(k_Comp * k_X * k_Y);
  std::iota(fileValues.begin(), fileValues.end(), 0.0f);
  const fs::path p = MhaOutputDir() / "algo_multicomp.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "BinaryDataByteOrderMSB = False", "CompressedData = False", "ElementNumberOfChannels = 2", "ElementSpacing = 1 1",
                    "DimSize = 4 2", "ElementType = MET_FLOAT", "ElementDataFile = LOCAL"},
                   ToBytes(fileValues));
  DataStructure dataStructure = BuildMhaTarget(DataType::float32, {k_X, k_Y, k_Z}, k_Comp);
  REQUIRE(RunReadMhaFile(dataStructure, p).valid());
  const auto& store = dataStructure.getDataRefAs<DataArray<float32>>(AlgoImageDataPath()).getDataStoreRef();
  REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == k_X * k_Y);
  REQUIRE(store.getNumberOfComponents() == k_Comp);
  for(usize i = 0; i < fileValues.size(); i++)
  {
    REQUIRE(store.getValue(i) == fileValues[i]);
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFile: voxel subvolume crop keeps only the requested region", "[NXImageProcessing][ReadMhaFileFilter]")
{
  constexpr usize k_X = 4;
  constexpr usize k_Y = 3;
  constexpr usize k_Z = 2;
  std::vector<int16_t> fileValues(k_X * k_Y * k_Z);
  std::iota(fileValues.begin(), fileValues.end(), static_cast<int16_t>(0)); // value == flat file position (X-fastest)
  const fs::path p = MhaOutputDir() / "algo_crop.mha";
  WriteMhaAttached(
      p, {"ObjectType = Image", "NDims = 3", "BinaryData = True", "CompressedData = False", "ElementSpacing = 1 1 1", "DimSize = 4 3 2", "ElementType = MET_SHORT", "ElementDataFile = LOCAL"},
      ToBytes(fileValues));
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume;
  crop.crop_x = true;
  crop.x_bound_voxels = {1, 2};
  crop.crop_y = true;
  crop.y_bound_voxels = {0, 1};
  crop.crop_z = true;
  crop.z_bound_voxels = {1, 1};
  DataStructure dataStructure = BuildMhaTarget(DataType::int16, {2, 2, 1}, 1);
  REQUIRE(RunReadMhaFile(dataStructure, p, crop).valid());
  const auto& store = dataStructure.getDataRefAs<DataArray<int16>>(AlgoImageDataPath()).getDataStoreRef();
  // file pos = (z*Y + y)*X + x; z=1,y=0,x=1..2 then z=1,y=1,x=1..2.
  const std::vector<int16_t> expected = {13, 14, 17, 18};
  REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == expected.size());
  for(usize i = 0; i < expected.size(); i++)
  {
    REQUIRE(store.getValue(i) == expected[i]);
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: scalar 2D round trip (raw + zlib)", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();

  const usize x = 4;
  const usize y = 3;
  std::vector<uint8_t> voxels(x * y);
  for(usize i = 0; i < voxels.size(); i++)
  {
    voxels[i] = static_cast<uint8_t>(i * 3 + 1);
  }

  const DataPath geomPath({"MHA Image"});
  const DataPath arrPath = geomPath.createChildPath("Cell Data").createChildPath("ImageData");

  for(bool compressed : {false, true})
  {
    DYNAMIC_SECTION("compressed=" << (compressed ? "true" : "false"))
    {
      const fs::path p = MhaOutputDir() / (compressed ? "rt_scalar.zlib.mha" : "rt_scalar.raw.mha");
      WriteMhaAttached(p,
                       {"ObjectType = Image", "NDims = 2", "BinaryData = True", "BinaryDataByteOrderMSB = False", compressed ? "CompressedData = True" : "CompressedData = False",
                        "TransformMatrix = 1 0 0 1", "Offset = -1 2", "CenterOfRotation = 0 0", "ElementSpacing = 0.5 0.75", "DimSize = 4 3", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                       compressed ? ZlibCompress(voxels) : voxels);

      DataStructure dataStructure;
      ReadMhaFileFilter filter;
      const Arguments args = MakeMhaArgs(p, geomPath, "Cell Data", "ImageData");
      const auto preflightResult = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
      const auto executeResult = filter.execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

      const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
      CHECK(geom.getUnits() == IGeometry::LengthUnit::Unspecified);
      REQUIRE(geom.getDimensions()[0] == 4);
      REQUIRE(geom.getDimensions()[1] == 3);
      REQUIRE(geom.getDimensions()[2] == 1);
      REQUIRE(geom.getSpacing()[0] == Approx(0.5f));
      REQUIRE(geom.getOrigin()[1] == Approx(2.0f));
      RequireMhaArrayEquals<uint8>(dataStructure, arrPath, voxels);
      unit_test::CheckArraysInheritTupleDims(dataStructure);
    }
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: multi-component float32 round trip", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();
  const usize x = 4;
  const usize y = 3;
  const usize comp = 2;
  std::vector<float32> voxels(x * y * comp);
  std::iota(voxels.begin(), voxels.end(), 0.5f);
  const fs::path p = MhaOutputDir() / "rt_multicomp.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "CompressedData = False", "ElementNumberOfChannels = 2", "ElementSpacing = 1 1", "DimSize = 4 3", "ElementType = MET_FLOAT",
                    "ElementDataFile = LOCAL"},
                   ToBytes(voxels));
  const DataPath geomPath({"MHA MC"});
  const DataPath arrPath = geomPath.createChildPath("Cell Data").createChildPath("ImageData");
  DataStructure dataStructure;
  ReadMhaFileFilter filter;
  const Arguments args = MakeMhaArgs(p, geomPath, "Cell Data", "ImageData");
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto& arr = dataStructure.getDataRefAs<DataArray<float32>>(arrPath);
  REQUIRE(arr.getNumberOfComponents() == 2);
  RequireMhaArrayEquals<float32>(dataStructure, arrPath, voxels);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// Regression for the physical-crop preflight/execute divergence: an out-of-range physical
// box green-preflights (CropImageGeometryFilter clamps the bounds into the volume with a
// warning) but the old execute path hard-errored (ImageGeom::getIndex returns nullopt for
// an OOB coordinate). Execute now clamps identically, so preflight and execute agree.
TEST_CASE("NXImageProcessing::ReadMhaFileFilter: PhysicalSubvolume crop clamps out-of-range bounds", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_X = 6;
  constexpr usize k_Y = 5;
  constexpr usize k_Z = 4;
  std::vector<uint16_t> voxels(k_X * k_Y * k_Z);
  std::iota(voxels.begin(), voxels.end(), static_cast<uint16_t>(0)); // value == flat file position (X-fastest)

  // spacing {2,3,4}, origin {10,20,30}; far corner = origin + dims*spacing = {22,35,46}.
  const fs::path p = MhaOutputDir() / "rt_crop_physical_oob.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 3", "BinaryData = True", "CompressedData = False", "ElementSpacing = 2 3 4", "Offset = 10 20 30", "DimSize = 6 5 4", "ElementType = MET_USHORT",
                    "ElementDataFile = LOCAL"},
                   ToBytes(voxels));

  // Bounds extend far below the origin and far above the far corner on every axis, so both
  // ends clamp to the full extent -> the whole 6x5x4 volume is read.
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume;
  crop.crop_x = crop.crop_y = crop.crop_z = true;
  crop.x_bound_physical = {-100.0f, 1000.0f};
  crop.y_bound_physical = {-100.0f, 1000.0f};
  crop.z_bound_physical = {-100.0f, 1000.0f};

  const DataPath geomPath({"MHA PhysCropOOB"});
  const DataPath arrPath = geomPath.createChildPath("Cell Data").createChildPath("ImageData");
  DataStructure dataStructure;
  ReadMhaFileFilter filter;
  const Arguments args = MakeMhaArgs(p, geomPath, "Cell Data", "ImageData", crop);
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  CHECK(geom.getUnits() == IGeometry::LengthUnit::Unspecified);
  REQUIRE(geom.getDimensions()[0] == k_X);
  REQUIRE(geom.getDimensions()[1] == k_Y);
  REQUIRE(geom.getDimensions()[2] == k_Z);
  RequireMhaArrayEquals<uint16>(dataStructure, arrPath, voxels);
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: rejects missing file and bad ObjectType", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();
  SECTION("missing file")
  {
    DataStructure dataStructure;
    ReadMhaFileFilter filter;
    const Arguments args = MakeMhaArgs(MhaOutputDir() / "does_not_exist_654.mha", DataPath({"X"}), "Cell Data", "ImageData");
    const auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.invalid());
  }
  SECTION("not an image")
  {
    const fs::path p = MhaOutputDir() / "rt_not_image.mha";
    WriteMhaAttached(p, {"ObjectType = Tube", "NDims = 2", "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"}, {});
    DataStructure dataStructure;
    ReadMhaFileFilter filter;
    const Arguments args = MakeMhaArgs(p, DataPath({"X"}), "Cell Data", "ImageData");
    const auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.invalid());
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: apply-transform preflights against staged geometry", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();

  // A 2D 90-degree rotation ("0 -1 1 0", determinant 1). With apply_image_transformation = true the
  // filter must preflight ApplyTransformationToGeometry against the geometry it queues, not the
  // (empty) incoming DataStructure. Before the staging fix, that downstream filter could not see the
  // queued ImageGeom and took its "not an Image Geometry" branch: it emitted the spurious -5555
  // warning and declared none of the transform's output actions -- a misleading preflight result.
  std::vector<uint8_t> pixels(4ULL * 3);
  std::iota(pixels.begin(), pixels.end(), static_cast<uint8_t>(1));
  const fs::path p = MhaOutputDir() / "xform_apply_preflight.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "CompressedData = False", "TransformMatrix = 0 -1 1 0", "Offset = 0 0", "CenterOfRotation = 0 0", "ElementSpacing = 1 1",
                    "DimSize = 4 3", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                   pixels);

  const DataPath geomPath({"MHA Apply"});
  DataStructure dataStructure;
  ReadMhaFileFilter filter;
  Arguments args = MakeMhaArgs(p, geomPath, "Cell Data", "ImageData");
  args.insertOrAssign(ReadMhaFileFilter::k_ApplyImageTransformation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ReadMhaFileFilter::k_InterpolationType_Key, std::make_any<ChoicesParameter::ValueType>(0ULL)); // nearest neighbor

  const auto preflight = filter.preflight(dataStructure, args);
  // Post-fix: the downstream transform sees the staged geometry, so preflight is VALID.
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  // Post-fix: the geometry is found, so the spurious "-5555 not an Image Geometry" warning is gone.
  for(const auto& w : preflight.output_actions.warnings())
  {
    REQUIRE(w.code != -5555);
  }
}

namespace
{
// The real ITK regression .mha files live under the ITKImageProcessing source tree.
fs::path ItkMhaInputDir()
{
  return fs::path(std::string(nx::core::unit_test::k_SimplnxSourceDIr.view())) / "src" / "Plugins" / "NXImageProcessing" / "data" / "ItkGolden";
}

// ITKImageReaderFilter param-key STRINGS (hard-coded to avoid linking the ITK plugin).
constexpr StringLiteralType k_ItkFileName = "file_name";
constexpr StringLiteralType k_ItkGeometryPath = "output_geometry_path";
constexpr StringLiteralType k_ItkArrayName = "image_data_array_name";
constexpr StringLiteralType k_ItkCellDataName = "cell_attribute_matrix_name";
constexpr StringLiteralType k_ItkChangeOrigin = "change_origin";
constexpr StringLiteralType k_ItkChangeSpacing = "change_spacing";

template <class T>
void RequireStoresEqual(const IDataArray& a, const IDataArray& b)
{
  const auto& sa = dynamic_cast<const DataArray<T>&>(a).getDataStoreRef();
  const auto& sb = dynamic_cast<const DataArray<T>&>(b).getDataStoreRef();
  REQUIRE(sa.getSize() == sb.getSize());
  for(usize i = 0; i < sa.getSize(); i++)
  {
    if(sa[i] != sb[i])
    {
      UNSCOPED_INFO(fmt::format("byte/element mismatch at {}: ours={}, itk={}", i, sa[i], sb[i]));
      REQUIRE(sa[i] == sb[i]);
    }
  }
}

void RequireArraysIdentical(const IDataArray& ours, const IDataArray& itk)
{
  REQUIRE(ours.getDataType() == itk.getDataType());
  REQUIRE(ours.getNumberOfComponents() == itk.getNumberOfComponents());
  switch(ours.getDataType())
  {
  case DataType::int8:
    RequireStoresEqual<int8>(ours, itk);
    break;
  case DataType::uint8:
    RequireStoresEqual<uint8>(ours, itk);
    break;
  case DataType::int16:
    RequireStoresEqual<int16>(ours, itk);
    break;
  case DataType::uint16:
    RequireStoresEqual<uint16>(ours, itk);
    break;
  case DataType::int32:
    RequireStoresEqual<int32>(ours, itk);
    break;
  case DataType::uint32:
    RequireStoresEqual<uint32>(ours, itk);
    break;
  case DataType::int64:
    RequireStoresEqual<int64>(ours, itk);
    break;
  case DataType::uint64:
    RequireStoresEqual<uint64>(ours, itk);
    break;
  case DataType::float32:
    RequireStoresEqual<float32>(ours, itk);
    break;
  case DataType::float64:
    RequireStoresEqual<float64>(ours, itk);
    break;
  default:
    FAIL("unexpected DataType");
  }
}
} // namespace

namespace
{
// Reads the .mha at @p p twice through ReadMhaFileFilter -- once forced in-core, once forced
// out-of-core with a tiny large-data threshold so the output store is disk-backed -- then asserts
// the OOC store equals the in-core read AND equals @p expected, element-by-element (byte-exact:
// the reader does a byte-exact bulk copy, so even float values are bit-identical). In an OOC-free
// build ForceOutOfCore is inert and both reads are in-memory; the comparison still holds.
template <typename T>
void RequireMhaOocMatchesInCore(const fs::path& p, const std::vector<T>& expected)
{
  auto readInto = [&](DataStructure& dataStructure) {
    ReadMhaFileFilter filter;
    const DataPath geomPath({"MHA OOC"});
    const Arguments args = MakeMhaArgs(p, geomPath, "Cell Data", "ImageData");
    const auto preflight = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
    const auto execute = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(execute.result);
    return geomPath.createChildPath("Cell Data").createChildPath("ImageData");
  };

  DataStructure inCoreDs;
  DataPath arrPath;
  {
    const unit_test::PreferencesSentinel sentinel(nx::core::DataStorageMode::ForceInCore, 0);
    arrPath = readInto(inCoreDs);
  }
  DataStructure oocDs;
  {
    const unit_test::PreferencesSentinel sentinel(nx::core::DataStorageMode::ForceOutOfCore, 1024);
    readInto(oocDs);
  }

  const auto& inCore = inCoreDs.getDataRefAs<DataArray<T>>(arrPath).getDataStoreRef();
  const auto& ooc = oocDs.getDataRefAs<DataArray<T>>(arrPath).getDataStoreRef();
  REQUIRE(inCore.getSize() == ooc.getSize());
  REQUIRE(inCore.getSize() == expected.size());
  for(usize i = 0; i < expected.size(); i++)
  {
    REQUIRE(ooc[i] == inCore[i]);
    REQUIRE(ooc[i] == expected[i]);
  }
}
} // namespace

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: OOC output matches in-core (scalar + multi-component)", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();

  SECTION("float32 scalar (compressed)")
  {
    // 40x40x20 == 32000 tuples (128 KiB); large enough for a forced-OOC store to span chunks.
    constexpr usize k_X = 40;
    constexpr usize k_Y = 40;
    constexpr usize k_Z = 20;
    std::vector<float32> voxels(k_X * k_Y * k_Z);
    for(usize i = 0; i < voxels.size(); i++)
    {
      voxels[i] = static_cast<float32>(i) * 0.25f - 1234.5f; // finite (no NaN/inf) so == is exact
    }
    const fs::path p = MhaOutputDir() / "ooc_float32.mha";
    WriteMhaAttached(p,
                     {"ObjectType = Image", "NDims = 3", "BinaryData = True", "BinaryDataByteOrderMSB = False", "CompressedData = True", "ElementSpacing = 1 1 1", "DimSize = 40 40 20",
                      "ElementType = MET_FLOAT", "ElementDataFile = LOCAL"},
                     ZlibCompress(ToBytes(voxels)));
    RequireMhaOocMatchesInCore<float32>(p, voxels);
  }

  SECTION("uint8 multi-component (ElementNumberOfChannels=3, raw)")
  {
    // 2D image (Z=1): 48x32 == 1536 tuples x 3 components == 4608 bytes.
    constexpr usize k_X = 48;
    constexpr usize k_Y = 32;
    std::vector<uint8> voxels(3 * k_X * k_Y);
    for(usize i = 0; i < voxels.size(); i++)
    {
      voxels[i] = static_cast<uint8>((i * 3 + 7) % 251);
    }
    const fs::path p = MhaOutputDir() / "ooc_rgb_uint8.mha";
    WriteMhaAttached(p,
                     {"ObjectType = Image", "NDims = 2", "BinaryData = True", "CompressedData = False", "ElementNumberOfChannels = 3", "ElementSpacing = 1 1", "DimSize = 48 32",
                      "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                     voxels);
    RequireMhaOocMatchesInCore<uint8>(p, voxels);
  }
}

namespace
{
// Reads a synthetic .mha and returns the 16 saved transform-matrix floats (row-major 4x4).
std::vector<float32> ReadSavedTransform(const fs::path& p, bool transpose)
{
  const DataPath geomPath({"MHA T"});
  const DataPath tMatrixPath = geomPath.createChildPath("TransformationMatrix");
  DataStructure dataStructure;
  ReadMhaFileFilter filter;
  Arguments args = MakeMhaArgs(p, geomPath, "Cell Data", "ImageData");
  args.insertOrAssign(ReadMhaFileFilter::k_SaveImageTransformation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ReadMhaFileFilter::k_TransposeTransformMatrix_Key, std::make_any<bool>(transpose));
  args.insertOrAssign(ReadMhaFileFilter::k_TransformationMatrixPath_Key, std::make_any<ArrayCreationParameter::ValueType>(tMatrixPath));
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto execute = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execute.result);
  const auto& store = dataStructure.getDataRefAs<DataArray<float32>>(tMatrixPath).getDataStoreRef();
  std::vector<float32> out(store.getSize());
  for(usize i = 0; i < out.size(); i++)
  {
    out[i] = store[i];
  }
  return out;
}
} // namespace

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: transform matrix 2D parse + save-as-array", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();
  // 2D 90-degree rotation: [[0,-1],[1,0]] (row-major "0 -1 1 0"), determinant 1.
  std::vector<uint8_t> pixels(4ULL * 3, 0);
  const fs::path p = MhaOutputDir() / "xform_2d.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "CompressedData = False", "TransformMatrix = 0 -1 1 0", "Offset = 0 0", "CenterOfRotation = 0 0", "ElementSpacing = 1 1",
                    "DimSize = 4 3", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                   pixels);

  const std::vector<float32> saved = ReadSavedTransform(p, /*transpose=*/false);
  const std::vector<float32> expected = {0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  REQUIRE(saved.size() == expected.size());
  for(usize i = 0; i < expected.size(); i++)
  {
    REQUIRE(saved[i] == Approx(expected[i]));
  }

  // Transpose of a pure rotation is allowed (determinant 1) and swaps off-diagonals.
  const std::vector<float32> transposed = ReadSavedTransform(p, /*transpose=*/true);
  const std::vector<float32> expectedT = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  for(usize i = 0; i < expectedT.size(); i++)
  {
    REQUIRE(transposed[i] == Approx(expectedT[i]));
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: transform matrix 3D parse + save-as-array", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();
  // 3D 90-degree rotation about z: row-major "0 -1 0 1 0 0 0 0 1".
  std::vector<uint8_t> pixels(2ULL * 2 * 2, 0);
  const fs::path p = MhaOutputDir() / "xform_3d.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 3", "BinaryData = True", "CompressedData = False", "TransformMatrix = 0 -1 0 1 0 0 0 0 1", "Offset = 0 0 0", "CenterOfRotation = 0 0 0",
                    "ElementSpacing = 1 1 1", "DimSize = 2 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                   pixels);
  const std::vector<float32> saved = ReadSavedTransform(p, /*transpose=*/false);
  const std::vector<float32> expected = {0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  REQUIRE(saved.size() == expected.size());
  for(usize i = 0; i < expected.size(); i++)
  {
    REQUIRE(saved[i] == Approx(expected[i]));
  }
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: transpose of a non-rotation matrix errors -35852", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();
  // A 2D scale matrix (determinant 4) is not a pure rotation: transpose must error.
  std::vector<uint8_t> pixels(2ULL * 2, 0);
  const fs::path p = MhaOutputDir() / "xform_scale.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "CompressedData = False", "TransformMatrix = 2 0 0 2", "Offset = 0 0", "CenterOfRotation = 0 0", "ElementSpacing = 1 1",
                    "DimSize = 2 2", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                   pixels);
  DataStructure dataStructure;
  ReadMhaFileFilter filter;
  Arguments args = MakeMhaArgs(p, DataPath({"MHA Bad"}), "Cell Data", "ImageData");
  args.insertOrAssign(ReadMhaFileFilter::k_TransposeTransformMatrix_Key, std::make_any<bool>(true));
  const auto preflight = filter.preflight(dataStructure, args);
  REQUIRE(preflight.output_actions.invalid());
  bool found = false;
  for(const auto& e : preflight.output_actions.errors())
  {
    if(e.code == -35852)
    {
      found = true;
    }
  }
  REQUIRE(found);
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: apply transformation to geometry executes", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();
  // 2D 90-degree rotation applied to a small image via ApplyTransformationToGeometry.
  std::vector<uint8_t> pixels(4ULL * 3);
  std::iota(pixels.begin(), pixels.end(), static_cast<uint8_t>(1));
  const fs::path p = MhaOutputDir() / "xform_apply.mha";
  WriteMhaAttached(p,
                   {"ObjectType = Image", "NDims = 2", "BinaryData = True", "CompressedData = False", "TransformMatrix = 0 -1 1 0", "Offset = 0 0", "CenterOfRotation = 0 0", "ElementSpacing = 1 1",
                    "DimSize = 4 3", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                   pixels);
  const DataPath geomPath({"MHA Apply"});
  DataStructure dataStructure;
  ReadMhaFileFilter filter;
  Arguments args = MakeMhaArgs(p, geomPath, "Cell Data", "ImageData");
  args.insertOrAssign(ReadMhaFileFilter::k_ApplyImageTransformation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ReadMhaFileFilter::k_InterpolationType_Key, std::make_any<ChoicesParameter::ValueType>(0ULL)); // nearest neighbor
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto execute = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execute.result);
  // The geometry still exists after the transform resample.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(geomPath));
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: PhysicalCrop_MaxAtBound", "[NXImageProcessing][ReadMhaFileFilter]")
{
  unit_test::LoadPlugins();
  const DataPath geomPath({"Physical Crop"});
  const fs::path filePath = ItkMhaInputDir() / "Input" / "2th_cthead1.mha";
  Arguments args = MakeMhaArgs(filePath, geomPath, "Cell Data", "ImageData");

  ReadMhaFileFilter filter;
  DataStructure fullDataStructure;
  auto fullPreflight = filter.preflight(fullDataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(fullPreflight.output_actions);
  auto fullActions = fullPreflight.output_actions.value().applyAll(fullDataStructure, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(fullActions);
  REQUIRE_NOTHROW(fullDataStructure.getDataRefAs<ImageGeom>(geomPath));
  const auto& fullGeom = fullDataStructure.getDataRefAs<ImageGeom>(geomPath);
  const auto origin = fullGeom.getOrigin();
  const auto spacing = fullGeom.getSpacing();
  const auto dims = fullGeom.getDimensions();

  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume;
  crop.crop_x = true;
  crop.crop_y = false;
  crop.crop_z = false;
  crop.x_bound_physical = {origin[0], origin[0] + static_cast<float32>(dims[0]) * spacing[0]};
  const int outside = GENERATE(-1, 0, 1);
  if(outside < 0)
  {
    crop.x_bound_physical[0] -= spacing[0];
  }
  if(outside > 0)
  {
    crop.x_bound_physical[1] += spacing[0];
  }
  CAPTURE(origin[0], spacing[0], dims[0], crop.x_bound_physical[1]);
  args.insertOrAssign(ReadMhaFileFilter::k_CroppingOptions_Key, crop);
  DataStructure croppedDataStructure;
  auto croppedPreflight = filter.preflight(croppedDataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(croppedPreflight.output_actions);
  const auto& warnings = croppedPreflight.output_actions.warnings();
  REQUIRE(std::ranges::count(warnings, -50503, &Warning::code) == (outside < 0 ? 1 : 0));
  REQUIRE(std::ranges::count(warnings, -50565, &Warning::code) == (outside > 0 ? 1 : 0));
  auto croppedActions = croppedPreflight.output_actions.value().applyAll(croppedDataStructure, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(croppedActions);
  REQUIRE_NOTHROW(croppedDataStructure.getDataRefAs<ImageGeom>(geomPath));
  const auto& croppedGeom = croppedDataStructure.getDataRefAs<ImageGeom>(geomPath);
  REQUIRE(croppedGeom.getDimensions() == dims);
  REQUIRE(croppedGeom.getOrigin() == origin);
  unit_test::CheckArraysInheritTupleDims(croppedDataStructure);
}

TEST_CASE("NXImageProcessing::ReadMhaFileFilter: override invalid stored image metadata", "[NXImageProcessing][ReadMhaFileFilter]")
{
  const bool badSpacing = GENERATE(false, true);
  const fs::path path = MhaOutputDir() / "BadMetadata.mha";
  WriteMhaAttached(path, {"ObjectType = Image", "NDims = 2", "DimSize = 2 2", badSpacing ? "ElementSpacing = 0 1" : "Offset = nan 0", "ElementType = MET_UCHAR", "ElementDataFile = LOCAL"},
                   {1, 2, 3, 4});
  const DataPath geometry({"Override MHA"});
  auto args = MakeMhaArgs(path, geometry, "Cell Data", "Pixels");
  const ReadMhaFileFilter filter;
  unit_test::RequireBadReaderMetadata(filter, args, path, badSpacing);
  unit_test::SetReaderGeometryOverrides(args, {4, -3, 8}, {2, 3, 4});
  unit_test::RequireReaderGeometryExecution(filter, args, geometry, {4, -3, 8}, {2, 3, 4});
}
