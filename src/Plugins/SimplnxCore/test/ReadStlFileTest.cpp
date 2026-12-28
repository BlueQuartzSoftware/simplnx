#include "SimplnxCore/Filters/Algorithms/ReadStlFile.hpp"
#include "SimplnxCore/Filters/ReadStlFileFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "SimplnxCore/utils/StlUtilities.hpp"

#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <type_traits>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;

namespace
{
/**
 * @brief Describes one triangle record to write into a synthetic binary STL file.
 */
struct StlTriangleSpec
{
  /** @brief The value written into the 2 byte "attribute byte count" field. */
  uint16_t attribute_byte_count = 0;
  /** @brief How many real payload bytes to write after that field. Often 0 in the wild. */
  uint16_t payload_bytes = 0;
  /** @brief Normal components to store in this triangle record. */
  std::array<float32, 3> normal = {0.0F, 0.0F, 1.0F};
};

/**
 * @brief Writes a synthetic binary STL file so the reader can be exercised against files that do
 * not obey the STL specification without shipping binary fixtures in the data archive.
 *
 * Triangle @c t is given vertices (10t, 0, 0), (10t + 1, 0, 0) and (10t, 1, 0) so that every vertex
 * in the file is unique and the exact coordinates can be asserted afterwards. A misaligned read
 * produces garbage coordinates, which is what makes the attribute-byte-count tests meaningful.
 */
void WriteBinaryStlFile(const fs::path& path, const std::string& headerText, uint32 declaredTriangleCount, const std::vector<StlTriangleSpec>& triangleSpecs)
{
  fs::create_directories(path.parent_path());
  std::ofstream outputFile(path, std::ios::binary | std::ios::trunc);
  REQUIRE(outputFile.is_open());

  std::string header(stl_constants::k_StlHeaderLength, '\0');
  const size_t copyLength = std::min(headerText.size(), stl_constants::k_StlHeaderLength);
  std::copy_n(headerText.begin(), copyLength, header.begin());
  outputFile.write(header.data(), static_cast<std::streamsize>(stl_constants::k_StlHeaderLength));
  outputFile.write(reinterpret_cast<const char*>(&declaredTriangleCount), sizeof(declaredTriangleCount));

  for(size_t t = 0; t < triangleSpecs.size(); t++)
  {
    const float base = static_cast<float>(t) * 10.0F;
    const auto& normal = triangleSpecs[t].normal;
    const std::array<float, stl_constants::k_StlElementCount> values = {
        normal[0],   normal[1], normal[2], // facet normal
        base,        0.0F,      0.0F,      // vertex 0
        base + 1.0F, 0.0F,      0.0F,      // vertex 1
        base,        1.0F,      0.0F       // vertex 2
    };
    outputFile.write(reinterpret_cast<const char*>(values.data()), static_cast<std::streamsize>(values.size() * sizeof(float)));
    outputFile.write(reinterpret_cast<const char*>(&triangleSpecs[t].attribute_byte_count), sizeof(uint16_t));

    const std::vector<char> payload(triangleSpecs[t].payload_bytes, 0x5A);
    if(!payload.empty())
    {
      outputFile.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    }
  }
  outputFile.close();
}

/**
 * @brief Runs ReadStlFileFilter over @p inputFile and returns the execute result.
 */
IFilter::ExecuteResult RunReadStlFileFilter(DataStructure& dataStructure, const fs::path& inputFile, const DataPath& triangleGeomDataPath)
{
  Arguments args;
  ReadStlFileFilter filter;
  args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<FileSystemPathParameter::ValueType>(inputFile));
  args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(triangleGeomDataPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  DataStructure preview = dataStructure;
  const auto applied = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto& mesh = unit_test::GetRequiredData<TriangleGeom>(preview, triangleGeomDataPath);
  const auto faces = stl_utilities::SanityCheckFile(inputFile).num_triangles;
  CHECK(mesh.getNumberOfFaces() == faces);
  CHECK(mesh.getVerticesRef().getNumberOfTuples().has_value() == (faces == 0));
  CHECK(mesh.getVertexAttributeMatrixRef().getNumberOfTuples().has_value() == (faces == 0));

  return filter.execute(dataStructure, args);
}

/**
 * @brief Asserts that every triangle written by WriteBinaryStlFile() came back with the exact
 * coordinates it was written with. Reads the coordinates through the face connectivity so the test
 * is insensitive to any vertex reordering done by EliminateDuplicateNodes().
 */
void CheckSyntheticTriangleGeometry(const TriangleGeom& triangleGeom, size_t expectedTriangleCount)
{
  REQUIRE(triangleGeom.getNumberOfFaces() == expectedTriangleCount);
  REQUIRE(triangleGeom.getNumberOfVertices() == expectedTriangleCount * 3);

  const auto& facesRef = triangleGeom.getFaces()->getDataStoreRef();
  const auto& verticesRef = triangleGeom.getVertices()->getDataStoreRef();

  for(size_t t = 0; t < expectedTriangleCount; t++)
  {
    const float base = static_cast<float>(t) * 10.0F;
    const usize vertex0 = facesRef[t * 3 + 0];
    const usize vertex1 = facesRef[t * 3 + 1];
    const usize vertex2 = facesRef[t * 3 + 2];

    REQUIRE(verticesRef[vertex0 * 3 + 0] == Approx(base));
    REQUIRE(verticesRef[vertex0 * 3 + 1] == Approx(0.0F));
    REQUIRE(verticesRef[vertex0 * 3 + 2] == Approx(0.0F));
    REQUIRE(verticesRef[vertex1 * 3 + 0] == Approx(base + 1.0F));
    REQUIRE(verticesRef[vertex1 * 3 + 1] == Approx(0.0F));
    REQUIRE(verticesRef[vertex2 * 3 + 0] == Approx(base));
    REQUIRE(verticesRef[vertex2 * 3 + 1] == Approx(1.0F));
  }
}
} // namespace

TEST_CASE("SimplnxCore::ReadStlFileFilter:Valid_File", "[SimplnxCore][ReadStlFileFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "ReadSTLFileTest.tar.gz", "ReadSTLFileTest");

  // Instantiate the filter, a DataStructure object and an Arguments Object
  DataStructure dataStructure;
  Arguments args;
  ReadStlFileFilter filter;

  DataPath triangleGeomDataPath({"[Triangle Geometry]"});

  std::string inputFile = fmt::format("{}/ReadSTLFileTest/ASTMD638_specimen.stl", unit_test::k_TestFilesDir);

  // Create default Parameters for the filter.
  args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(inputFile)));
  args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(triangleGeomDataPath));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(triangleGeomDataPath);
  REQUIRE(triangleGeom.getNumberOfFaces() == 92);
  REQUIRE(triangleGeom.getNumberOfVertices() == 48);

  // Write the DataStructure out to the file system
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/StlFileReaderTest.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReadStlFileFilter:Invalid binary STL", "[SimplnxCore][ReadStlFileFilter]")
{
  const fs::path inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStlFileTest" / "invalid.stl";
  // Keep just one record even for the largest counts. Truncate the header for the short-read cases.
  const auto [fileSize, count, expectedError, minimumBytes] = GENERATE(table<usize, uint32, int32, uint64>({
      {79, 0, -1104, 0},
      {80, 0, -1105, 0},
      {83, 0, -1105, 0},
      {134, 0x7FFFFFFFU, -1108, 107374182434ULL},
      {134, 0x80000000U, -1108, 107374182484ULL},
      {134, 0xFFFFFFFFU, -1108, 214748364834ULL},
  }));
  CAPTURE(fileSize, count);
  WriteBinaryStlFile(inputFile, "Truncated mesh", count, std::vector<StlTriangleSpec>(1));
  fs::resize_file(inputFile, fileSize);

  const auto check = stl_utilities::SanityCheckFile(inputFile);
  REQUIRE(check.error == expectedError);
  REQUIRE(check.error_message.find(inputFile.string()) != std::string::npos);
  REQUIRE(check.num_triangles == 0);
  REQUIRE_FALSE(check.attribute_payload_present);
  if(expectedError == stl_constants::k_StlFileLengthError)
  {
    REQUIRE(check.error_message.find(std::to_string(count)) != std::string::npos);
    REQUIRE(check.error_message.find(std::to_string(minimumBytes)) != std::string::npos);
  }

  DataStructure dataStructure;
  Arguments args;
  ReadStlFileFilter filter;
  args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<FileSystemPathParameter::ValueType>(inputFile));
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().front().code == expectedError);

  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().front().code == expectedError);
}

TEST_CASE("SimplnxCore::ReadStlFileFilter: Triangle count increases after preflight", "[SimplnxCore][ReadStlFileFilter]")
{
  ReadStlFileInputValues inputs;
  inputs.stl_file_path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStlFileTest" / "changed.stl";
  inputs.geometry_path = DataPath({"Mesh"});
  inputs.face_group_path = inputs.geometry_path.createChildPath("Face Data");
  inputs.face_normals_data_path = inputs.face_group_path.createChildPath("Face Normals");
  WriteBinaryStlFile(inputs.stl_file_path, "Original", 1, std::vector<StlTriangleSpec>(1));

  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<fs::path>(inputs.stl_file_path));
  args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(inputs.geometry_path));
  const auto preflight = ReadStlFileFilter().preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto applied = preflight.output_actions.value().applyRegular(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);

  // Run the algorithm on the original outputs because filter.execute() would preflight the new file again.
  WriteBinaryStlFile(inputs.stl_file_path, "Replacement", 2, std::vector<StlTriangleSpec>(2));
  const auto result = ReadStlFile(dataStructure, {}, false, &inputs)();
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const auto& normals = unit_test::GetRequiredData<Float64ArrayType>(dataStructure, inputs.face_normals_data_path);
  REQUIRE(RequireTupleCount(normals.getNumberOfTuples()) == 2);
  REQUIRE(normals[5] == 1.0);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReadStlFileFilter:STLParseError", "[SimplnxCore][ReadStlFileFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "ReadSTLFileTest.tar.gz", "ReadSTLFileTest");

  // Instantiate the filter, a DataStructure object and an Arguments Object
  DataStructure dataStructure;
  Arguments args;
  ReadStlFileFilter filter;

  DataPath triangleGeomDataPath({"[Triangle Geometry]"});

  std::string inputFile = fmt::format("{}/ReadSTLFileTest/stl_test_wrong_num_triangles.stl", unit_test::k_TestFilesDir);

  // Create default Parameters for the filter.
  args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(inputFile)));
  args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(triangleGeomDataPath));

  // Reject the truncated file before allocating output arrays
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().front().code == stl_constants::k_StlFileLengthError);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);

  REQUIRE(executeResult.result.errors().front().code == stl_constants::k_StlFileLengthError);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReadStlFileFilter:TriangleParseError", "[SimplnxCore][ReadStlFileFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "ReadSTLFileTest.tar.gz", "ReadSTLFileTest");

  // Instantiate the filter, a DataStructure object and an Arguments Object
  DataStructure dataStructure;
  Arguments args;
  ReadStlFileFilter filter;

  DataPath triangleGeomDataPath({"[Triangle Geometry]"});

  std::string inputFile = fmt::format("{}/ReadSTLFileTest/stl_test_2_TriangleParseError.stl", unit_test::k_TestFilesDir);

  // Create default Parameters for the filter.
  args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(inputFile)));
  args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(triangleGeomDataPath));

  // Reject the truncated file before allocating output arrays
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().front().code == stl_constants::k_StlFileLengthError);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);

  REQUIRE(executeResult.result.errors().front().code == stl_constants::k_StlFileLengthError);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReadStlFileFilter:AttributeParseError", "[SimplnxCore][ReadStlFileFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "ReadSTLFileTest.tar.gz", "ReadSTLFileTest");

  // Instantiate the filter, a DataStructure object and an Arguments Object
  DataStructure dataStructure;
  Arguments args;
  ReadStlFileFilter filter;

  DataPath triangleGeomDataPath({"[Triangle Geometry]"});

  std::string inputFile = fmt::format("{}/ReadSTLFileTest/stl_test_2_AttributeParseError.stl", unit_test::k_TestFilesDir);

  // Create default Parameters for the filter.
  args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(inputFile)));
  args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(triangleGeomDataPath));

  // Reject the truncated file before allocating output arrays
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().front().code == stl_constants::k_StlFileLengthError);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);

  REQUIRE(executeResult.result.errors().front().code == stl_constants::k_StlFileLengthError);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReadStlFileFilter:NonConformingAttributeByteCount", "[SimplnxCore][ReadStlFileFilter]")
{
  unit_test::LoadPlugins();

  constexpr uint32 k_TriangleCount = 8;
  const DataPath triangleGeomDataPath({"[Triangle Geometry]"});

  // Every case below writes a file whose size is exactly 84 + 50 * numTriangles, meaning there is
  // no room for attribute payload at all. The reader must therefore ignore the attribute byte count
  // of every triangle no matter what value it holds. Note that in each case triangle 0 carries a
  // count of 0, so any heuristic that samples only the first triangle concludes the file is
  // well behaved and then desynchronizes on the very first non-zero triangle.
  std::vector<StlTriangleSpec> triangleSpecs(k_TriangleCount);
  for(size_t t = 1; t < k_TriangleCount; t++)
  {
    triangleSpecs[t].attribute_byte_count = static_cast<uint16_t>(0x3C1F + t); // A packed color, not a length
  }

  const std::string kMagicsHeader = "COLOR=\xFF\xFF\xFF\xFF,MATERIAL=\xFF\xFF\xFF";
  const std::string kVxElementsHeader = "Exported by VXelements";
  const std::string kAnonymousHeader = "Written by some CAD package that nobody has heard of";

  auto headerText = GENERATE_COPY(as<std::string>{}, kMagicsHeader, kVxElementsHeader, kAnonymousHeader);

  DYNAMIC_SECTION("Header: '" << headerText << "'")
  {
    const fs::path inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStlFileTest" / "non_conforming_attribute_byte_count.stl";
    WriteBinaryStlFile(inputFile, headerText, k_TriangleCount, triangleSpecs);
    REQUIRE(fs::file_size(inputFile) == stl_constants::k_StlFixedHeaderBytes + (k_TriangleCount * stl_constants::k_StlTriangleBytes));

    // The file size proves there is no payload, so no seeking may happen regardless of vendor.
    const stl_constants::StlFileCheck stlFileCheck = stl_utilities::SanityCheckFile(inputFile);
    REQUIRE(stlFileCheck.error == 0);
    REQUIRE(stlFileCheck.num_triangles == k_TriangleCount);
    REQUIRE(stlFileCheck.attribute_payload_present == false);

    DataStructure dataStructure;
    auto executeResult = RunReadStlFileFilter(dataStructure, inputFile, triangleGeomDataPath);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(triangleGeomDataPath));
    const auto& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(triangleGeomDataPath);
    CheckSyntheticTriangleGeometry(triangleGeom, k_TriangleCount);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::ReadStlFileFilter:ConformingAttributePayload", "[SimplnxCore][ReadStlFileFilter]")
{
  unit_test::LoadPlugins();

  constexpr uint32 k_TriangleCount = 8;
  const uint16_t kPayloadBytes = 6;
  const DataPath triangleGeomDataPath({"[Triangle Geometry]"});

  // A spec-conforming file that really does carry attribute payload after every triangle. Here the
  // byte counts are genuine lengths and MUST be honored, otherwise the read desynchronizes.
  std::vector<StlTriangleSpec> triangleSpecs(k_TriangleCount);
  for(StlTriangleSpec& spec : triangleSpecs)
  {
    spec.attribute_byte_count = kPayloadBytes;
    spec.payload_bytes = kPayloadBytes;
  }

  triangleSpecs[1].normal = {0.0F, 0.0F, -1.0F};
  const fs::path inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStlFileTest" / "conforming_attribute_payload.stl";
  WriteBinaryStlFile(inputFile, "A well behaved binary STL writer", k_TriangleCount, triangleSpecs);
  REQUIRE(fs::file_size(inputFile) == stl_constants::k_StlFixedHeaderBytes + (k_TriangleCount * (stl_constants::k_StlTriangleBytes + kPayloadBytes)));

  const stl_constants::StlFileCheck stlFileCheck = stl_utilities::SanityCheckFile(inputFile);
  REQUIRE(stlFileCheck.error == 0);
  REQUIRE(stlFileCheck.num_triangles == k_TriangleCount);
  REQUIRE(stlFileCheck.attribute_payload_present == true);

  DataStructure dataStructure;
  auto executeResult = RunReadStlFileFilter(dataStructure, inputFile, triangleGeomDataPath);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(triangleGeomDataPath));
  const auto& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(triangleGeomDataPath);
  CheckSyntheticTriangleGeometry(triangleGeom, k_TriangleCount);

  const auto& normals = unit_test::GetRequiredData<Float64ArrayType>(dataStructure, triangleGeomDataPath.createChildPath("Face Data").createChildPath("Face Normals"));
  REQUIRE(RequireTupleCount(normals.getNumberOfTuples()) == k_TriangleCount);
  REQUIRE(normals.getNumberOfComponents() == 3);
  for(usize triangle = 0; triangle < k_TriangleCount; ++triangle)
  {
    CHECK(normals[3 * triangle] == 0.0);
    CHECK(normals[3 * triangle + 1] == 0.0);
    CHECK(normals[3 * triangle + 2] == (triangle == 1 ? -1.0 : 1.0));
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReadStlFileFilter:ShortFileWithAttributePayload", "[SimplnxCore][ReadStlFileFilter]")
{
  unit_test::LoadPlugins();

  constexpr uint32 k_DeclaredTriangleCount = 10;
  const size_t kActualTriangleCount = 5;
  const uint16_t kPayloadBytes = 100;
  const DataPath triangleGeomDataPath({"[Triangle Geometry]"});

  // A file that carries real attribute payload but whose header over-declares the triangle count.
  // The reader tracks its own read offset, and that offset only stays correct if the skipped
  // payload bytes are counted too. If they are not, the running offset lags far behind the real
  // file position and the overrun is misreported as a triangle parse error instead of a file
  // length error.
  std::vector<StlTriangleSpec> triangleSpecs(kActualTriangleCount);
  for(StlTriangleSpec& spec : triangleSpecs)
  {
    spec.attribute_byte_count = kPayloadBytes;
    spec.payload_bytes = kPayloadBytes;
  }

  const fs::path inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStlFileTest" / "short_file_with_attribute_payload.stl";
  WriteBinaryStlFile(inputFile, "Header over-declares the triangle count", k_DeclaredTriangleCount, triangleSpecs);

  const uintmax_t expectedFileSize = stl_constants::k_StlFixedHeaderBytes + (kActualTriangleCount * (stl_constants::k_StlTriangleBytes + kPayloadBytes));
  REQUIRE(fs::file_size(inputFile) == expectedFileSize);

  // There are spare bytes beyond the declared records, so the attribute counts are honored.
  const stl_constants::StlFileCheck stlFileCheck = stl_utilities::SanityCheckFile(inputFile);
  REQUIRE(stlFileCheck.error == 0);
  REQUIRE(stlFileCheck.attribute_payload_present == true);

  DataStructure dataStructure;
  auto executeResult = RunReadStlFileFilter(dataStructure, inputFile, triangleGeomDataPath);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().front().code == stl_constants::k_StlFileLengthError);

  // The reported position must be the real end of the data, which is only reachable when the
  // payload bytes are included in the running offset.
  REQUIRE(executeResult.result.errors().front().message.find(std::to_string(expectedFileSize)) != std::string::npos);
}

TEST_CASE("SimplnxCore::ReadStlFileFilter:TruncatedRecordAfterPayload", "[SimplnxCore][ReadStlFileFilter]")
{
  const DataPath triangleGeomDataPath({"[Triangle Geometry]"});

  // Triangle 0 contains 10 payload bytes. The file exceeds the 184-byte minimum for two records,
  // so the reader honors attribute counts. Triangle 1 starts at byte
  // 84 + 50 + 10 = 144 and is cut short, so the read loop itself must report where it stopped.
  // - 44 trailing bytes (file size 188): only 11 of the 12 floats can be read.
  // - 48 trailing bytes (file size 192): the 12 floats are read, the 2 byte attribute count is not.
  const uint16_t kPayloadBytes = 10;
  std::vector<StlTriangleSpec> triangleSpecs(1);
  triangleSpecs[0].attribute_byte_count = kPayloadBytes;
  triangleSpecs[0].payload_bytes = kPayloadBytes;

  auto [trailingBytes, expectedError] = GENERATE(table<size_t, int32_t>({{44, stl_constants::k_TriangleParseError}, {48, stl_constants::k_AttributeParseError}}));

  DYNAMIC_SECTION("Trailing bytes: " << trailingBytes)
  {
    const fs::path inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStlFileTest" / "truncated_record_after_payload.stl";
    WriteBinaryStlFile(inputFile, "Payload then a truncated record", 2, triangleSpecs);
    {
      std::ofstream outputFile(inputFile, std::ios::binary | std::ios::app);
      REQUIRE(outputFile.is_open());
      const std::vector<char> partialRecord(trailingBytes, 0x00);
      outputFile.write(partialRecord.data(), static_cast<std::streamsize>(partialRecord.size()));
    }
    REQUIRE(fs::file_size(inputFile) == 144 + trailingBytes);

    const stl_constants::StlFileCheck stlFileCheck = stl_utilities::SanityCheckFile(inputFile);
    REQUIRE(stlFileCheck.error == 0);
    REQUIRE(stlFileCheck.num_triangles == 2);
    REQUIRE(stlFileCheck.attribute_payload_present == true);

    DataStructure dataStructure;
    auto executeResult = RunReadStlFileFilter(dataStructure, inputFile, triangleGeomDataPath);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors().front().code == expectedError);
  }
}

TEST_CASE("SimplnxCore::StlUtilities:SanityCheckFile", "[SimplnxCore][ReadStlFileFilter]")
{
  const fs::path testDir = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStlFileTest";
  fs::create_directories(testDir);

  SECTION("Missing file returns an error instead of throwing")
  {
    const fs::path inputFile = testDir / "this_file_does_not_exist.stl";
    fs::remove(inputFile);

    stl_constants::StlFileCheck stlFileCheck;
    REQUIRE_NOTHROW(stlFileCheck = stl_utilities::SanityCheckFile(inputFile));
    REQUIRE(stlFileCheck.error == -1103);
    // The message has to name the file the user actually chose.
    REQUIRE(stlFileCheck.error_message.find(inputFile.string()) != std::string::npos);
  }

  SECTION("A zero count imports an empty mesh")
  {
    const fs::path inputFile = testDir / "empty.stl";
    WriteBinaryStlFile(inputFile, "Empty mesh", 0, {});
    const auto check = stl_utilities::SanityCheckFile(inputFile);
    STATIC_REQUIRE(std::is_same_v<decltype(check.num_triangles), uint32>);
    REQUIRE(check.error == 0);
    REQUIRE(check.num_triangles == 0);

    DataStructure dataStructure;
    const DataPath geometryPath({"Empty Mesh"});
    const auto result = RunReadStlFileFilter(dataStructure, inputFile, geometryPath);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const auto& geometry = unit_test::GetRequiredData<TriangleGeom>(dataStructure, geometryPath);
    REQUIRE(geometry.getNumberOfFaces() == 0);
    REQUIRE(geometry.getNumberOfVertices() == 0);
  }
}

TEST_CASE("SimplnxCore::ReadStlFileFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ReadStlFileFilter][BackwardsCompatibility]")
{
  const std::string version = GENERATE("6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ReadStlFileFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ReadStlFileFilter>::uuid);
  if(version == "6_5")
  {
    CHECK(args.value<bool>(ReadStlFileFilter::k_ScaleOutput) == true);
    CHECK(args.value<float32>(ReadStlFileFilter::k_ScaleFactor) == 2.5f);
    CHECK(args.value<std::string>(ReadStlFileFilter::k_VertexAttributeMatrixName_Key) == "TestName");
  }
  CHECK(args.value<FileSystemPathParameter::ValueType>(ReadStlFileFilter::k_StlFilePath_Key) == fs::path("/test/path/file.txt"));
  CHECK(args.value<DataPath>(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<std::string>(ReadStlFileFilter::k_FaceAttributeMatrixName_Key) == "TestName");
  CHECK(args.value<std::string>(ReadStlFileFilter::k_FaceNormalsName_Key) == "TestName");
}
