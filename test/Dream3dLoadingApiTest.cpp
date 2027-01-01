#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/EmptyListStore.hpp"
#include "simplnx/DataStructure/EmptyStringStore.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataIOManager.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataStoreFormatResolver.hpp"
#include "simplnx/DataStructure/IO/Generic/IOConstants.hpp"
#include "simplnx/DataStructure/IO/Generic/InMemoryFormatResolver.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataArrayIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataIOManager.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Filter/Actions/ImportH5ObjectPathsAction.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIOInternal.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dPreflightCache.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"

#include "simplnx/unit_test/simplnx_test_dirs.hpp"

#include <catch2/catch.hpp>

#include <H5Dpublic.h>
#include <H5Fpublic.h>
#include <H5Spublic.h>
#include <H5Tpublic.h>
#include <algorithm>
#include <array>
#include <atomic>

#include <filesystem>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
// These constants define paths used by the loading API scenarios.
constexpr StringLiteralType k_GroupName = "TopGroup";
constexpr StringLiteralType k_SmallAttrMatName = "SmallAM";
constexpr StringLiteralType k_LargeAttrMatName = "LargeAM";
constexpr StringLiteralType k_SmallArrayName = "SmallArray";
constexpr StringLiteralType k_LargeArrayName = "LargeArray";

constexpr usize k_SmallArraySize = 10;
constexpr usize k_LargeArraySize = 100;

// These paths select arrays and their ancestor containers.
const DataPath k_GroupPath({k_GroupName});
const DataPath k_SmallAMPath({k_GroupName, k_SmallAttrMatName});
const DataPath k_LargeAMPath({k_GroupName, k_LargeAttrMatName});
const DataPath k_SmallArrayPath({k_GroupName, k_SmallAttrMatName, k_SmallArrayName});
const DataPath k_LargeArrayPath({k_GroupName, k_LargeAttrMatName, k_LargeArrayName});

// These paths select the multi-group prune fixture.
constexpr StringLiteralType k_GroupAName = "GroupA";
constexpr StringLiteralType k_GroupBName = "GroupB";
constexpr StringLiteralType k_AttrMatAName = "AttrMatA";
constexpr StringLiteralType k_AttrMatBName = "AttrMatB";
constexpr StringLiteralType k_ArrayA1Name = "ArrayA1";
constexpr StringLiteralType k_ArrayA2Name = "ArrayA2";
constexpr StringLiteralType k_ArrayB1Name = "ArrayB1";
constexpr StringLiteralType k_ArrayB2Name = "ArrayB2";
constexpr usize k_PruneArraySize = 20;

const DataPath k_GroupAPath({k_GroupAName});
const DataPath k_AttrMatAPath({k_GroupAName, k_AttrMatAName});
const DataPath k_ArrayA1Path({k_GroupAName, k_AttrMatAName, k_ArrayA1Name});
const DataPath k_ArrayA2Path({k_GroupAName, k_AttrMatAName, k_ArrayA2Name});
const DataPath k_GroupBPath({k_GroupBName});
const DataPath k_AttrMatBPath({k_GroupBName, k_AttrMatBName});
const DataPath k_ArrayB1Path({k_GroupBName, k_AttrMatBName, k_ArrayB1Name});
const DataPath k_ArrayB2Path({k_GroupBName, k_AttrMatBName, k_ArrayB2Name});

// These paths select numeric and nonnumeric sibling arrays from one AttributeMatrix.
constexpr StringLiteralType k_NonnumericGroupName = "NonnumericGroup";
constexpr StringLiteralType k_NonnumericAttrMatName = "NonnumericAM";
constexpr StringLiteralType k_NonnumericNumericArrayName = "Numeric";
constexpr StringLiteralType k_NonnumericRecoverySiblingName = "RecoverySibling";
constexpr StringLiteralType k_NonnumericStringArrayName = "Strings";
constexpr StringLiteralType k_NonnumericNeighborListName = "Neighbors";
constexpr usize k_NonnumericTupleCount = 3;

const DataPath k_NonnumericGroupPath({k_NonnumericGroupName});
const DataPath k_NonnumericAttrMatPath({k_NonnumericGroupName, k_NonnumericAttrMatName});
const DataPath k_NonnumericNumericArrayPath({k_NonnumericGroupName, k_NonnumericAttrMatName, k_NonnumericNumericArrayName});
const DataPath k_NonnumericRecoverySiblingPath({k_NonnumericGroupName, k_NonnumericAttrMatName, k_NonnumericRecoverySiblingName});
const DataPath k_NonnumericStringArrayPath({k_NonnumericGroupName, k_NonnumericAttrMatName, k_NonnumericStringArrayName});
const DataPath k_NonnumericNeighborListPath({k_NonnumericGroupName, k_NonnumericAttrMatName, k_NonnumericNeighborListName});

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables) The materialization hook counts excluded objects across loading operations.
std::atomic_size_t GExcludedMaterializations = 0;

class ImportSelectionFloatArrayIO : public hdf5::Float32ArrayIoType
{
public:
  Result<> finishImportingData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& parentGroupReader) const override
  {
    if(dataPath == k_LargeArrayPath)
    {
      ++GExcludedMaterializations;
    }
    return hdf5::Float32ArrayIoType::finishImportingData(dataStructure, dataPath, parentGroupReader);
  }
};

struct ScopedImportSelectionManager
{
  DataIOCollection& collection;
  std::shared_ptr<IDataIOManager> original;

  explicit ScopedImportSelectionManager(DataIOCollection& ioCollection)
  : collection(ioCollection)
  , original(collection.getManager("HDF5"))
  {
    REQUIRE(original != nullptr);
    auto replacement = std::make_shared<hdf5::DataIOManager>();
    replacement->addFactory<ImportSelectionFloatArrayIO>();
    auto result = collection.addIOManager(replacement);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }

  ~ScopedImportSelectionManager()
  {
    (void)collection.addIOManager(original);
  }

  ScopedImportSelectionManager(const ScopedImportSelectionManager&) = delete;
  ScopedImportSelectionManager(ScopedImportSelectionManager&&) = delete;
  ScopedImportSelectionManager& operator=(const ScopedImportSelectionManager&) = delete;
  ScopedImportSelectionManager& operator=(ScopedImportSelectionManager&&) = delete;
};

/**
 * @brief Replaces optional import finalizers with core-only managers.
 *
 * This guard forces the public loader's direct in-memory route.
 * It restores each replaced manager during stack
 * unwinding.
 */
class CoreImportOnlyManager : public IDataIOManager
{
public:
  explicit CoreImportOnlyManager(std::string formatName)
  : m_FormatName(std::move(formatName))
  {
  }

  std::string formatName() const override
  {
    return m_FormatName;
  }

private:
  std::string m_FormatName;
};

struct ScopedCoreImportManagers
{
  DataIOCollection& collection;
  std::vector<std::pair<std::string, std::shared_ptr<IDataIOManager>>> originals;

  explicit ScopedCoreImportManagers(DataIOCollection& ioCollection)
  : collection(ioCollection)
  {
    // Snapshot before replacement because DataIOCollection owns a mutable map.
    // Replacing a manager while a range-for loop references that map can change
    // the current entry's shared pointer.
    for(const auto& [formatName, manager] : collection)
    {
      if(manager->finalizesImport())
      {
        originals.emplace_back(formatName, manager);
      }
    }

    for(const auto& original : originals)
    {
      auto result = collection.addIOManager(std::make_shared<CoreImportOnlyManager>(original.first));
      if(result.invalid())
      {
        restore();
        SIMPLNX_RESULT_REQUIRE_VALID(result);
      }
    }
  }

  ~ScopedCoreImportManagers()
  {
    restore();
  }

  void restore()
  {
    for(const auto& original : originals)
    {
      (void)collection.addIOManager(original.second);
    }
    originals.clear();
  }

  ScopedCoreImportManagers(const ScopedCoreImportManagers&) = delete;
  ScopedCoreImportManagers(ScopedCoreImportManagers&&) = delete;
  ScopedCoreImportManagers& operator=(const ScopedCoreImportManagers&) = delete;
  ScopedCoreImportManagers& operator=(ScopedCoreImportManagers&&) = delete;
};

/**
 * @brief Returns a distinct warning before core materializes deferred placeholders.
 */
class WarningImportFinalizerManager : public hdf5::DataIOManager
{
public:
  bool finalizesImport() const override
  {
    return true;
  }

  Result<> onImportFinalize(DataStructure& /*dataStructure*/, const std::vector<DataPath>& /*paths*/, const hdf5::H5FileIO& /*fileReader*/) override
  {
    return MakeWarningVoidResult(-89201, "Synthetic import-finalizer warning");
  }
};

struct ScopedWarningImportFinalizerManager
{
  DataIOCollection& collection;
  std::shared_ptr<IDataIOManager> original;

  explicit ScopedWarningImportFinalizerManager(DataIOCollection& ioCollection)
  : collection(ioCollection)
  , original(collection.getManager("HDF5"))
  {
    REQUIRE(original != nullptr);
    auto result = collection.addIOManager(std::make_shared<WarningImportFinalizerManager>());
    if(result.invalid())
    {
      restore();
      SIMPLNX_RESULT_REQUIRE_VALID(result);
    }
  }

  ~ScopedWarningImportFinalizerManager()
  {
    restore();
  }

  void restore()
  {
    (void)collection.addIOManager(original);
  }

  ScopedWarningImportFinalizerManager(const ScopedWarningImportFinalizerManager&) = delete;
  ScopedWarningImportFinalizerManager(ScopedWarningImportFinalizerManager&&) = delete;
  ScopedWarningImportFinalizerManager& operator=(const ScopedWarningImportFinalizerManager&) = delete;
  ScopedWarningImportFinalizerManager& operator=(ScopedWarningImportFinalizerManager&&) = delete;
};

class RecordingResolver : public IDataStoreFormatResolver
{
public:
  mutable std::vector<DataPath> paths;
  mutable std::vector<DataType> types;
  mutable std::vector<uint64> bytes;
  std::vector<DataPath> required_context_paths;
  mutable bool context_was_complete = true;
  std::string failure_message;

  std::string resolveFormat([[maybe_unused]] const DataStructure& dataStructure, const DataPath& path, DataType numericType, uint64 logicalBytes) const override
  {
    paths.push_back(path);
    types.push_back(numericType);
    bytes.push_back(logicalBytes);
    for(const auto& requiredPath : required_context_paths)
    {
      context_was_complete = context_was_complete && dataStructure.containsData(requiredPath);
    }
    if(!failure_message.empty())
    {
      throw std::runtime_error(failure_message);
    }
    return {};
  }
};

class ThrowingCountingResolver : public IDataStoreFormatResolver
{
public:
  mutable usize calls = 0;

  std::string resolveFormat([[maybe_unused]] const DataStructure& dataStructure, [[maybe_unused]] const DataPath& path, [[maybe_unused]] DataType numericType,
                            [[maybe_unused]] uint64 logicalBytes) const override
  {
    ++calls;
    throw std::runtime_error("materialization must not replay storage policy");
  }
};

class RecordingImportFinalizer : public IDataIOManager
{
public:
  explicit RecordingImportFinalizer(std::string formatName)
  : m_FormatName(std::move(formatName))
  {
  }

  std::string formatName() const override
  {
    return m_FormatName;
  }

  bool finalizesImport() const override
  {
    return m_Finalizes;
  }

  Result<> onImportFinalize([[maybe_unused]] DataStructure& dataStructure, const std::vector<DataPath>& paths, [[maybe_unused]] const hdf5::H5FileIO& fileReader) override
  {
    m_Counters.calls.push_back(paths);
    return {};
  }

  void disable()
  {
    m_Finalizes = false;
  }

private:
  std::string m_FormatName;
  bool m_Finalizes = true;

public:
  /**
   * @brief Switches and counters that the test sets and reads.
   */
  struct Counters
  {
    std::vector<std::vector<DataPath>> calls;
  };

  Counters& counters()
  {
    return m_Counters;
  }

  const Counters& counters() const
  {
    return m_Counters;
  }

private:
  Counters m_Counters;
};

struct ScopedRecordingImportFinalizer
{
  DataIOCollection& collection;
  std::shared_ptr<IDataIOManager> original;
  std::shared_ptr<RecordingImportFinalizer> recorder;

  explicit ScopedRecordingImportFinalizer(DataIOCollection& ioCollection)
  : collection(ioCollection)
  {
    for(const auto& [name, manager] : collection)
    {
      if(manager->finalizesImport())
      {
        original = manager;
        break;
      }
    }
    const std::string formatName = original == nullptr ? "Task4-Recording-Finalizer" : original->formatName();
    recorder = std::make_shared<RecordingImportFinalizer>(formatName);
    REQUIRE(collection.addIOManager(recorder).valid());
  }

  ~ScopedRecordingImportFinalizer()
  {
    if(original != nullptr)
    {
      (void)collection.addIOManager(original);
    }
    else
    {
      recorder->disable();
    }
  }

  ScopedRecordingImportFinalizer(const ScopedRecordingImportFinalizer&) = delete;
  ScopedRecordingImportFinalizer(ScopedRecordingImportFinalizer&&) = delete;
  ScopedRecordingImportFinalizer& operator=(const ScopedRecordingImportFinalizer&) = delete;
  ScopedRecordingImportFinalizer& operator=(ScopedRecordingImportFinalizer&&) = delete;
};

// The helpers create and clean temporary DREAM3D files.

/**
 * @struct ScopedTempFile
 * @brief Removes one temporary file when the guard is destroyed.
 *
 * Ensures test-output files are cleaned up even when a REQUIRE assertion
 * throws and skips the remaining test body.
 */
struct ScopedTempFile
{
  explicit ScopedTempFile(fs::path p)
  : path(std::move(p))
  {
  }
  ScopedTempFile(const ScopedTempFile&) = delete;
  ScopedTempFile& operator=(const ScopedTempFile&) = delete;
  ScopedTempFile(ScopedTempFile&&) = delete;
  ScopedTempFile& operator=(ScopedTempFile&&) = delete;

  ~ScopedTempFile() noexcept
  {
    std::error_code ec;
    fs::remove(path, ec);
  }
  fs::path path;
};

/**
 * @brief Returns the binary test-output directory.
 * @return Directory for temporary DREAM3D files.
 */
fs::path GetTestOutputDir()
{
  return {unit_test::k_BinaryTestOutputDir.view()};
}

/**
 * @brief Creates a two-array DataStructure for loading tests.
 * @return A hierarchy with independent small and large AttributeMatrices.
 *
 * Separate AttributeMatrices permit different tuple dimensions. SmallArray
 * values use `i * 3`; LargeArray values use `i * 1.5`.
 */
DataStructure CreateSimpleTestDataStructure()
{
  DataStructure dataStructure;

  auto* groupPtr = DataGroup::Create(dataStructure, k_GroupName);
  REQUIRE(groupPtr != nullptr);

  // SmallAM holds SmallArray (10 tuples)
  auto* smallAmPtr = AttributeMatrix::Create(dataStructure, k_SmallAttrMatName, TupleShapeType({k_SmallArraySize}), groupPtr->getId());
  REQUIRE(smallAmPtr != nullptr);

  auto smallStore = std::make_unique<DataStore<int32>>(std::vector<usize>{k_SmallArraySize}, std::vector<usize>{1}, static_cast<int32>(0));
  for(usize i = 0; i < k_SmallArraySize; ++i)
  {
    smallStore->setValue(i, static_cast<int32>(i * 3));
  }
  auto* smallArrayPtr = DataArray<int32>::Create(dataStructure, k_SmallArrayName, std::move(smallStore), smallAmPtr->getId());
  REQUIRE(smallArrayPtr != nullptr);

  // LargeAM holds LargeArray (100 tuples)
  auto* largeAmPtr = AttributeMatrix::Create(dataStructure, k_LargeAttrMatName, TupleShapeType({k_LargeArraySize}), groupPtr->getId());
  REQUIRE(largeAmPtr != nullptr);

  auto largeStore = std::make_unique<DataStore<float32>>(std::vector<usize>{k_LargeArraySize}, std::vector<usize>{1}, static_cast<float32>(0));
  for(usize i = 0; i < k_LargeArraySize; ++i)
  {
    largeStore->setValue(i, static_cast<float32>(i) * 1.5f);
  }
  auto* largeArrayPtr = DataArray<float32>::Create(dataStructure, k_LargeArrayName, std::move(largeStore), largeAmPtr->getId());
  REQUIRE(largeArrayPtr != nullptr);

  return dataStructure;
}

/**
 * @brief Writes a DataStructure to a temporary DREAM3D file.
 * @param ds DataStructure to write.
 * @param fileName Output file name.
 * @return The written file path.
 */
fs::path WriteTestFile(const DataStructure& dataStructure, const std::string& fileName)
{
  fs::path outputPath = GetTestOutputDir() / fileName;
  Result<> writeResult = dream3d::WriteFile(outputPath, dataStructure);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  REQUIRE(fs::exists(outputPath));
  return outputPath;
}

fs::path CreateMalformedCurrentArrayFile(const std::string& fileName)
{
  const fs::path outputPath = GetTestOutputDir() / fileName;
  auto fileWriter = hdf5::H5FileIO::WriteFile(outputPath);
  REQUIRE(fileWriter.isValid());
  auto writeStringAttributeResult = fileWriter.writeStringAttribute("FileVersion", dream3d::k_CurrentFileVersion.str());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult);
  auto dataStructureGroup = fileWriter.createGroup(constants::k_DataStructureTag);
  REQUIRE(dataStructureGroup.isValid());
  auto writeScalarAttributeResult = dataStructureGroup.writeScalarAttribute(constants::k_NextIdTag, DataObject::IdType{2});
  SIMPLNX_RESULT_REQUIRE_VALID(writeScalarAttributeResult);

  auto dataset = dataStructureGroup.createDataset("MalformedArray");
  const std::vector<int32> values = {1, 2, 3};
  auto sizeResult = dataset.writeSpan<int32>({values.size()}, nonstd::span<const int32>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(sizeResult);
  auto writeStringAttributeResult2 = dataset.writeStringAttribute(constants::k_ObjectTypeTag, DataArray<int32>::GetTypeName());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult2);
  auto writeScalarAttributeResult2 = dataset.writeScalarAttribute(constants::k_ObjectIdTag, DataObject::IdType{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeScalarAttributeResult2);
  auto writeScalarAttributeResult3 = dataset.writeScalarAttribute(constants::k_ImportableTag, int32{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeScalarAttributeResult3);
  auto writeVectorAttributeResult = dataset.writeVectorAttribute(io_constants::k_TupleShapeTag, ShapeType{3});
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult);
  return outputPath;
}

fs::path CreateCorruptCurrentArrayFile(const std::string& fileName)
{
  const fs::path outputPath = GetTestOutputDir() / fileName;
  auto fileWriter = hdf5::H5FileIO::WriteFile(outputPath);
  REQUIRE(fileWriter.isValid());
  auto writeStringAttributeResult3 = fileWriter.writeStringAttribute("FileVersion", dream3d::k_CurrentFileVersion.str());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult3);
  auto dataStructureGroup = fileWriter.createGroup(constants::k_DataStructureTag);
  REQUIRE(dataStructureGroup.isValid());
  auto writeScalarAttributeResult4 = dataStructureGroup.writeScalarAttribute(constants::k_NextIdTag, DataObject::IdType{2});
  SIMPLNX_RESULT_REQUIRE_VALID(writeScalarAttributeResult4);

  auto dataset = dataStructureGroup.createDataset("CorruptShapeArray");
  const std::vector<int32> values = {1, 2, 3};
  auto sizeResult2 = dataset.writeSpan<int32>({values.size()}, nonstd::span<const int32>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(sizeResult2);
  auto writeStringAttributeResult4 = dataset.writeStringAttribute(constants::k_ObjectTypeTag, DataArray<int32>::GetTypeName());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult4);
  auto writeScalarAttributeResult5 = dataset.writeScalarAttribute(constants::k_ObjectIdTag, DataObject::IdType{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeScalarAttributeResult5);
  auto writeScalarAttributeResult6 = dataset.writeScalarAttribute(constants::k_ImportableTag, int32{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeScalarAttributeResult6);
  auto writeVectorAttributeResult2 = dataset.writeVectorAttribute(io_constants::k_TupleShapeTag, ShapeType{3});
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult2);
  auto writeStringAttributeResult5 = dataset.writeStringAttribute(io_constants::k_ComponentShapeTag.str(), "not-a-numeric-shape");
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult5);
  return outputPath;
}

fs::path CreateMissingImportableCurrentArrayFile(const std::string& fileName)
{
  const fs::path outputPath = GetTestOutputDir() / fileName;
  auto fileWriter = hdf5::H5FileIO::WriteFile(outputPath);
  REQUIRE(fileWriter.isValid());
  REQUIRE(fileWriter.writeStringAttribute("FileVersion", dream3d::k_CurrentFileVersion.str()).valid());
  auto dataStructureGroup = fileWriter.createGroup(constants::k_DataStructureTag);
  REQUIRE(dataStructureGroup.isValid());
  REQUIRE(dataStructureGroup.writeScalarAttribute(constants::k_NextIdTag, DataObject::IdType{2}).valid());

  auto dataset = dataStructureGroup.createDataset("MissingImportableArray");
  const std::vector<int32> values = {1, 2, 3};
  REQUIRE(dataset.writeSpan<int32>({values.size()}, nonstd::span<const int32>(values.data(), values.size())).valid());
  REQUIRE(dataset.writeStringAttribute(constants::k_ObjectTypeTag, DataArray<int32>::GetTypeName()).valid());
  REQUIRE(dataset.writeScalarAttribute(constants::k_ObjectIdTag, DataObject::IdType{1}).valid());
  REQUIRE(dataset.writeVectorAttribute(io_constants::k_TupleShapeTag, ShapeType{3}).valid());
  REQUIRE(dataset.writeVectorAttribute(io_constants::k_ComponentShapeTag, ShapeType{1}).valid());
  return outputPath;
}

fs::path CreateOverflowCurrentArrayFile(const std::string& fileName)
{
  const fs::path outputPath = GetTestOutputDir() / fileName;
  auto fileWriter = hdf5::H5FileIO::WriteFile(outputPath);
  REQUIRE(fileWriter.isValid());
  auto writeStringAttributeResult6 = fileWriter.writeStringAttribute("FileVersion", dream3d::k_CurrentFileVersion.str());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult6);
  auto dataStructureGroup = fileWriter.createGroup(constants::k_DataStructureTag);
  REQUIRE(dataStructureGroup.isValid());
  auto writeScalarAttributeResult7 = dataStructureGroup.writeScalarAttribute(constants::k_NextIdTag, DataObject::IdType{2});
  SIMPLNX_RESULT_REQUIRE_VALID(writeScalarAttributeResult7);

  const hid_t groupId = dataStructureGroup.getId();
  {
    std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
    const hsize_t zero = 0;
    hdf5::DataspaceIdHandle dataspaceId{H5Screate_simple(1, &zero, nullptr)};
    REQUIRE(dataspaceId.get() >= 0);
    hdf5::DatasetIdHandle datasetId{H5Dcreate2(groupId, "OverflowArray", H5T_NATIVE_INT32, dataspaceId.get(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT)};
    REQUIRE(datasetId.get() >= 0);
    REQUIRE(datasetId.close() >= 0);
    REQUIRE(dataspaceId.close() >= 0);
  }

  auto dataset = dataStructureGroup.openDataset("OverflowArray");
  auto writeStringAttributeResult7 = dataset.writeStringAttribute(constants::k_ObjectTypeTag, DataArray<int32>::GetTypeName());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult7);
  auto writeScalarAttributeResult8 = dataset.writeScalarAttribute(constants::k_ObjectIdTag, DataObject::IdType{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeScalarAttributeResult8);
  auto writeScalarAttributeResult9 = dataset.writeScalarAttribute(constants::k_ImportableTag, int32{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeScalarAttributeResult9);
  auto writeVectorAttributeResult3 = dataset.writeVectorAttribute(io_constants::k_TupleShapeTag, ShapeType{std::numeric_limits<usize>::max(), 2});
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult3);
  auto writeVectorAttributeResult4 = dataset.writeVectorAttribute(io_constants::k_ComponentShapeTag, ShapeType{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult4);
  return outputPath;
}

template <typename T>
void WriteLegacyArray(hdf5::H5GroupIO& group, const std::string& name, const ShapeType& tupleShape, const ShapeType& componentShape, const std::vector<T>& values)
{
  auto dataset = group.createDataset(name);
  ShapeType physicalShape = tupleShape;
  physicalShape.insert(physicalShape.end(), componentShape.begin(), componentShape.end());
  auto dataResult = dataset.writeSpan<T>(physicalShape, nonstd::span<const T>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(dataResult);
  auto writeStringAttributeResult8 = dataset.writeStringAttribute(constants::k_ObjectTypeTag, DataArray<T>::GetTypeName());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult8);
  auto writeVectorAttributeResult5 = dataset.writeVectorAttribute("TupleDimensions", tupleShape);
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult5);
  auto writeVectorAttributeResult6 = dataset.writeVectorAttribute("ComponentDimensions", componentShape);
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult6);
}

hdf5::H5GroupIO CreateLegacyGeometryGroup(hdf5::H5GroupIO& containers, const std::string& containerName, const std::string& geometryType)
{
  auto container = containers.createGroup(containerName);
  auto geometry = container.createGroup("_SIMPL_GEOMETRY");
  REQUIRE(geometry.isValid());
  auto writeStringAttributeResult9 = geometry.writeStringAttribute("GeometryTypeName", geometryType);
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult9);
  return geometry;
}

fs::path CreateLegacyGeometryFile(const std::string& fileName)
{
  const fs::path outputPath = GetTestOutputDir() / fileName;
  auto fileWriter = hdf5::H5FileIO::WriteFile(outputPath);
  REQUIRE(fileWriter.isValid());
  auto writeStringAttributeResult10 = fileWriter.writeStringAttribute("FileVersion", dream3d::k_LegacyFileVersion.str());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult10);
  auto containers = fileWriter.createGroup("DataContainers");
  const std::vector<float32> vertices = {0.0F, 1.0F, 2.0F, 3.0F, 4.0F, 5.0F, 6.0F, 7.0F, 8.0F, 9.0F, 10.0F, 11.0F};

  {
    auto geometry = CreateLegacyGeometryGroup(containers, "LegacyVertex", "VertexGeometry");
    WriteLegacyArray(geometry, "SharedVertexList", {4}, {3}, vertices);
  }
  {
    auto geometry = CreateLegacyGeometryGroup(containers, "LegacyEdge", "EdgeGeometry");
    WriteLegacyArray(geometry, "SharedVertexList", {4}, {3}, vertices);
    WriteLegacyArray<uint64>(geometry, "SharedEdgeList", {2}, {2}, {0, 1, 2, 3});
  }
  {
    auto geometry = CreateLegacyGeometryGroup(containers, "LegacyTriangle", "TriangleGeometry");
    WriteLegacyArray(geometry, "SharedVertexList", {4}, {3}, vertices);
    WriteLegacyArray<uint64>(geometry, "SharedTriList", {1}, {3}, {0, 1, 2});
  }
  {
    auto geometry = CreateLegacyGeometryGroup(containers, "LegacyQuad", "QuadrilateralGeometry");
    // Deliberately swap the two dimensions. Other geometries omit both attributes (#2078).
    const auto spatial = geometry.writeScalarAttribute<int32>("SpatialDimensionality", 2);
    SIMPLNX_RESULT_REQUIRE_VALID(spatial);
    const auto unit = geometry.writeScalarAttribute<int32>("UnitDimensionality", 3);
    SIMPLNX_RESULT_REQUIRE_VALID(unit);
    WriteLegacyArray(geometry, "SharedVertexList", {4}, {3}, vertices);
    WriteLegacyArray<uint64>(geometry, "SharedQuadList", {1}, {4}, {0, 1, 2, 3});
  }
  {
    auto geometry = CreateLegacyGeometryGroup(containers, "LegacyTetra", "TetrahedralGeometry");
    WriteLegacyArray(geometry, "SharedVertexList", {4}, {3}, vertices);
    WriteLegacyArray<uint64>(geometry, "SharedTetList", {1}, {4}, {0, 1, 2, 3});
  }
  {
    auto geometry = CreateLegacyGeometryGroup(containers, "LegacyHex", "HexahedralGeometry");
    WriteLegacyArray(geometry, "SharedVertexList", {8}, {3}, std::vector<float32>(24, 1.0F));
    WriteLegacyArray<uint64>(geometry, "SharedHexList", {1}, {8}, {0, 1, 2, 3, 4, 5, 6, 7});
  }
  {
    auto geometry = CreateLegacyGeometryGroup(containers, "LegacyRect", "RectGridGeometry");
    auto dimensions = geometry.createDataset("DIMENSIONS");
    const std::vector<int64> dims = {2, 2, 2};
    auto sizeResult3 = dimensions.writeSpan<int64>({dims.size()}, nonstd::span<const int64>(dims.data(), dims.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(sizeResult3);
    WriteLegacyArray<float32>(geometry, "xBounds", {3}, {1}, {0.0F, 1.0F, 2.0F});
    WriteLegacyArray<float32>(geometry, "yBounds", {3}, {1}, {0.0F, 1.0F, 2.0F});
    WriteLegacyArray<float32>(geometry, "zBounds", {3}, {1}, {0.0F, 1.0F, 2.0F});
  }
  return outputPath;
}

fs::path CreateMalformedLegacyArrayFile(const std::string& fileName)
{
  const fs::path outputPath = GetTestOutputDir() / fileName;
  auto fileWriter = hdf5::H5FileIO::WriteFile(outputPath);
  REQUIRE(fileWriter.isValid());
  auto writeStringAttributeResult11 = fileWriter.writeStringAttribute("FileVersion", dream3d::k_LegacyFileVersion.str());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult11);
  auto containers = fileWriter.createGroup("DataContainers");
  auto container = containers.createGroup("MalformedContainer");
  auto attributeMatrix = container.createGroup("MalformedAM");
  auto writeVectorAttributeResult7 = attributeMatrix.writeVectorAttribute("TupleDimensions", ShapeType{3});
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult7);
  auto assertionResult3 = attributeMatrix.writeScalarAttribute<uint32>("AttributeMatrixType", 13);
  SIMPLNX_RESULT_REQUIRE_VALID(assertionResult3);
  auto dataset = attributeMatrix.createDataset("MalformedLegacyArray");
  const std::vector<int32> values = {1, 2, 3};
  auto sizeResult4 = dataset.writeSpan<int32>({values.size()}, nonstd::span<const int32>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(sizeResult4);
  auto writeStringAttributeResult12 = dataset.writeStringAttribute(constants::k_ObjectTypeTag, DataArray<int32>::GetTypeName());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult12);
  auto writeVectorAttributeResult8 = dataset.writeVectorAttribute("TupleDimensions", ShapeType{3});
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult8);
  return outputPath;
}

fs::path CreateLegacyStringCountFile(const std::string& fileName, const std::vector<std::string>& values)
{
  const fs::path outputPath = GetTestOutputDir() / fileName;
  auto fileWriter = hdf5::H5FileIO::WriteFile(outputPath);
  REQUIRE(fileWriter.isValid());
  auto result = fileWriter.writeStringAttribute("FileVersion", dream3d::k_LegacyFileVersion.str());
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  auto containers = fileWriter.createGroup("DataContainers");
  auto container = containers.createGroup("StringContainer");
  auto attributeMatrix = container.createGroup("StringAM");
  result = attributeMatrix.writeVectorAttribute("TupleDimensions", ShapeType{2});
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  result = attributeMatrix.writeScalarAttribute<uint32>("AttributeMatrixType", 13);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  auto dataset = attributeMatrix.createDataset("Strings");
  result = dataset.writeVectorOfStrings(values);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  result = dataset.writeStringAttribute(constants::k_ObjectTypeTag, "StringDataArray");
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  result = dataset.writeVectorAttribute("TupleDimensions", ShapeType{2});
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  result = dataset.writeVectorAttribute("ComponentDimensions", ShapeType{1});
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  return outputPath;
}

fs::path CreateLegacyStatisticsFile(const std::string& fileName)
{
  const fs::path outputPath = GetTestOutputDir() / fileName;
  auto fileWriter = hdf5::H5FileIO::WriteFile(outputPath);
  REQUIRE(fileWriter.isValid());
  auto writeStringAttributeResult13 = fileWriter.writeStringAttribute("FileVersion", dream3d::k_LegacyFileVersion.str());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult13);
  auto containers = fileWriter.createGroup("DataContainers");
  auto container = containers.createGroup("StatsContainer");
  auto attributeMatrix = container.createGroup("StatsAM");
  auto writeVectorAttributeResult9 = attributeMatrix.writeVectorAttribute("TupleDimensions", ShapeType{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult9);
  auto assertionResult4 = attributeMatrix.writeScalarAttribute<uint32>("AttributeMatrixType", 13);
  SIMPLNX_RESULT_REQUIRE_VALID(assertionResult4);
  auto statistics = attributeMatrix.createGroup("StatisticsSource");
  auto writeStringAttributeResult14 = statistics.writeStringAttribute(constants::k_ObjectTypeTag, "Statistics");
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult14);
  auto values = statistics.createDataset("Values");
  const std::vector<float32> datasetValues = {1.0F};
  auto dataResult2 = values.writeSpan<float32>({1, 1}, nonstd::span<const float32>(datasetValues.data(), datasetValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(dataResult2);
  auto writeStringAttributeResult15 = values.writeStringAttribute(constants::k_ObjectTypeTag, DataArray<float32>::GetTypeName());
  SIMPLNX_RESULT_REQUIRE_VALID(writeStringAttributeResult15);
  auto writeVectorAttributeResult10 = values.writeVectorAttribute("TupleDimensions", ShapeType{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult10);
  auto writeVectorAttributeResult11 = values.writeVectorAttribute("ComponentDimensions", ShapeType{1});
  SIMPLNX_RESULT_REQUIRE_VALID(writeVectorAttributeResult11);
  auto assertionResult5 = values.writeVectorAttribute<float32>("Mean", {4.0F, 5.0F, 6.0F});
  SIMPLNX_RESULT_REQUIRE_VALID(assertionResult5);
  return outputPath;
}

/**
 * @brief Creates two groups with distinct integer and float arrays for pruning.
 * @return A populated multi-group DataStructure.
 */
DataStructure CreateMultiGroupTestDataStructure()
{
  DataStructure dataStructure;

  auto* groupAPtr = DataGroup::Create(dataStructure, k_GroupAName);
  REQUIRE(groupAPtr != nullptr);
  auto* attrMatAPtr = AttributeMatrix::Create(dataStructure, k_AttrMatAName, TupleShapeType({k_PruneArraySize}), groupAPtr->getId());
  REQUIRE(attrMatAPtr != nullptr);

  auto storeA1 = std::make_unique<DataStore<int32>>(std::vector<usize>{k_PruneArraySize}, std::vector<usize>{1}, static_cast<int32>(0));
  for(usize i = 0; i < k_PruneArraySize; ++i)
  {
    storeA1->setValue(i, static_cast<int32>(i));
  }
  auto* arrayA1Ptr = DataArray<int32>::Create(dataStructure, k_ArrayA1Name, std::move(storeA1), attrMatAPtr->getId());
  REQUIRE(arrayA1Ptr != nullptr);

  auto storeA2 = std::make_unique<DataStore<int32>>(std::vector<usize>{k_PruneArraySize}, std::vector<usize>{1}, static_cast<int32>(0));
  for(usize i = 0; i < k_PruneArraySize; ++i)
  {
    storeA2->setValue(i, static_cast<int32>(i * 2));
  }
  auto* arrayA2Ptr = DataArray<int32>::Create(dataStructure, k_ArrayA2Name, std::move(storeA2), attrMatAPtr->getId());
  REQUIRE(arrayA2Ptr != nullptr);

  auto* groupBPtr = DataGroup::Create(dataStructure, k_GroupBName);
  REQUIRE(groupBPtr != nullptr);
  auto* attrMatBPtr = AttributeMatrix::Create(dataStructure, k_AttrMatBName, TupleShapeType({k_PruneArraySize}), groupBPtr->getId());
  REQUIRE(attrMatBPtr != nullptr);

  auto storeB1 = std::make_unique<DataStore<float32>>(std::vector<usize>{k_PruneArraySize}, std::vector<usize>{1}, static_cast<float32>(0));
  for(usize i = 0; i < k_PruneArraySize; ++i)
  {
    storeB1->setValue(i, static_cast<float32>(i) * 0.5f);
  }
  auto* arrayB1Ptr = DataArray<float32>::Create(dataStructure, k_ArrayB1Name, std::move(storeB1), attrMatBPtr->getId());
  REQUIRE(arrayB1Ptr != nullptr);

  auto storeB2 = std::make_unique<DataStore<float32>>(std::vector<usize>{k_PruneArraySize}, std::vector<usize>{1}, static_cast<float32>(0));
  for(usize i = 0; i < k_PruneArraySize; ++i)
  {
    storeB2->setValue(i, static_cast<float32>(i) * 0.25f);
  }
  auto* arrayB2Ptr = DataArray<float32>::Create(dataStructure, k_ArrayB2Name, std::move(storeB2), attrMatBPtr->getId());
  REQUIRE(arrayB2Ptr != nullptr);

  return dataStructure;
}

/**
 * @brief Creates numeric, StringArray, and NeighborList siblings for selective import tests.
 * @return DataStructure with values that distinguish empty and nonempty nonnumeric tuples.
 */
DataStructure CreateNonnumericSelectionTestDataStructure()
{
  DataStructure dataStructure;

  auto* groupPtr = DataGroup::Create(dataStructure, k_NonnumericGroupName);
  REQUIRE(groupPtr != nullptr);
  auto* attrMatPtr = AttributeMatrix::Create(dataStructure, k_NonnumericAttrMatName, TupleShapeType({k_NonnumericTupleCount}), groupPtr->getId());
  REQUIRE(attrMatPtr != nullptr);

  auto numericStore = std::make_unique<DataStore<int32>>(std::vector<usize>{k_NonnumericTupleCount}, std::vector<usize>{1}, 0);
  numericStore->setValue(0, 2);
  numericStore->setValue(1, 4);
  numericStore->setValue(2, 6);
  REQUIRE(DataArray<int32>::Create(dataStructure, k_NonnumericNumericArrayName, std::move(numericStore), attrMatPtr->getId()) != nullptr);

  auto recoverySiblingStore = std::make_unique<DataStore<int32>>(std::vector<usize>{k_NonnumericTupleCount}, std::vector<usize>{1}, 0);
  recoverySiblingStore->setValue(0, 3);
  recoverySiblingStore->setValue(1, 6);
  recoverySiblingStore->setValue(2, 9);
  REQUIRE(DataArray<int32>::Create(dataStructure, k_NonnumericRecoverySiblingName, std::move(recoverySiblingStore), attrMatPtr->getId()) != nullptr);

  REQUIRE(StringArray::CreateWithValues(dataStructure, k_NonnumericStringArrayName, {k_NonnumericTupleCount}, {"alpha", "", "omega"}, attrMatPtr->getId()) != nullptr);

  auto* neighborListPtr = NeighborList<int32>::Create(dataStructure, k_NonnumericNeighborListName, {k_NonnumericTupleCount}, attrMatPtr->getId());
  REQUIRE(neighborListPtr != nullptr);
  neighborListPtr->setList(0, std::vector<int32>{});
  neighborListPtr->setList(1, std::vector<int32>{7, 11});
  neighborListPtr->setList(2, std::vector<int32>{13});

  return dataStructure;
}

/**
 * @brief Changes a numeric dataset's component shape while retaining its physical values.
 * @param filePath Identifies the test DREAM3D file.
 *
 * Creates a physical-count mismatch for a
 * recovery placeholder.
 * The valid sibling proves isolated recovery.
 */
void SetRecoveryPlaceholderComponentShape(const fs::path& filePath)
{
  auto fileWriter = hdf5::H5FileIO::AppendFile(filePath);
  REQUIRE(fileWriter.isValid());
  auto dataStructureGroup = fileWriter.openGroup("DataStructure");
  REQUIRE(dataStructureGroup.isValid());
  auto group = dataStructureGroup.openGroup(k_NonnumericGroupName.str());
  REQUIRE(group.isValid());
  auto attrMat = group.openGroup(k_NonnumericAttrMatName.str());
  REQUIRE(attrMat.isValid());
  auto numericDataset = attrMat.openDataset(k_NonnumericNumericArrayName.str());
  REQUIRE(numericDataset.getId() > 0);
  auto shapeResult = numericDataset.writeVectorAttribute<usize>(io_constants::k_ComponentShapeTag.str(), {2});
  SIMPLNX_RESULT_REQUIRE_VALID(shapeResult);
}

/**
 * @brief Returns true when a result contains the requested warning code.
 * @tparam T Specifies the result value type.
 * @param result Provides warnings to inspect.
 * @param code Identifies the
 * warning code.
 * @return True when result contains code.
 */
template <typename T>
bool ContainsWarning(const Result<T>& result, int32 code)
{
  return std::any_of(result.warnings().cbegin(), result.warnings().cend(), [code](const Warning& warning) { return warning.code == code; });
}

void CheckUnresolvedShape(const Result<>& result, const DataPath& path)
{
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE_FALSE(result.errors().empty());
  CHECK(result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(result.errors().front().message.find(path.toString()) != std::string::npos);
}
} // namespace

// =============================================================================
// Test Scenarios
// =============================================================================

TEST_CASE("Dream3dLoadingApi: LoadDataStructure loads all arrays")
{
  DataStructure srcDs = CreateSimpleTestDataStructure();
  fs::path filePath = WriteTestFile(srcDs, "Dream3dLoadingApiTest_LoadAll.dream3d");

  Result<DataStructure> result = dream3d::LoadDataStructure(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  const DataStructure& dataStructure = result.value();

  const auto& smallPath = k_SmallArrayPath;
  const auto& largePath = k_LargeArrayPath;

  // Both arrays must exist
  const auto* smallArrayPtr = dataStructure.getDataAs<Int32ArrayType>(smallPath);
  REQUIRE(smallArrayPtr != nullptr);
  REQUIRE(RequireTupleCount(smallArrayPtr->getNumberOfTuples()) == k_SmallArraySize);

  const auto* largeArrayPtr = dataStructure.getDataAs<Float32ArrayType>(largePath);
  REQUIRE(largeArrayPtr != nullptr);
  REQUIRE(RequireTupleCount(largeArrayPtr->getNumberOfTuples()) == k_LargeArraySize);

  // Verify SmallArray values
  const auto& smallStore = smallArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_SmallArraySize; ++i)
  {
    CHECK(smallStore[i] == static_cast<int32>(i * 3));
  }

  // Verify LargeArray values
  const auto& largeStore = largeArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_LargeArraySize; ++i)
  {
    CHECK(largeStore[i] == Approx(static_cast<float32>(i) * 1.5f));
  }
}

TEST_CASE("Dream3dLoadingApi: LoadDataStructureArrays loads only requested arrays")
{
  DataStructure srcDs = CreateSimpleTestDataStructure();
  fs::path filePath = WriteTestFile(srcDs, "Dream3dLoadingApiTest_Selective.dream3d");

  const auto& smallPath = k_SmallArrayPath;
  const auto& largePath = k_LargeArrayPath;

  Result<DataStructure> result = dream3d::LoadDataStructureArrays(filePath, {smallPath});
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  const DataStructure& dataStructure = result.value();

  // SmallArray must exist with correct data
  const auto* smallArrayPtr = dataStructure.getDataAs<Int32ArrayType>(smallPath);
  REQUIRE(smallArrayPtr != nullptr);
  REQUIRE(RequireTupleCount(smallArrayPtr->getNumberOfTuples()) == k_SmallArraySize);

  const auto& smallStore = smallArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_SmallArraySize; ++i)
  {
    CHECK(smallStore[i] == static_cast<int32>(i * 3));
  }

  // LargeArray must NOT exist
  const auto* largeArrayPtr = dataStructure.getDataAs<Float32ArrayType>(largePath);
  CHECK(largeArrayPtr == nullptr);

  // Ancestor containers must exist
  CHECK(dataStructure.getDataAs<DataGroup>(k_GroupPath) != nullptr);
  CHECK(dataStructure.getDataAs<AttributeMatrix>(k_SmallAMPath) != nullptr);
}

TEST_CASE("Dream3dLoadingApi: LoadDataStructureArraysMetadata loads only requested metadata")
{
  DataStructure srcDs = CreateSimpleTestDataStructure();
  fs::path filePath = WriteTestFile(srcDs, "Dream3dLoadingApiTest_SelectiveMeta.dream3d");

  const auto& smallPath = k_SmallArrayPath;
  const auto& largePath = k_LargeArrayPath;

  Result<DataStructure> result = dream3d::LoadDataStructureArraysMetadata(filePath, {smallPath});
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  const DataStructure& dataStructure = result.value();

  // SmallArray must exist
  const auto* smallArrayPtr = dataStructure.getDataAs<IDataArray>(smallPath);
  REQUIRE(smallArrayPtr != nullptr);

  // SmallArray store must be Empty (no data loaded)
  CHECK(smallArrayPtr->getStoreType() == IDataStore::StoreType::Empty);

  // LargeArray must NOT exist
  const auto* largeArrayPtr = dataStructure.getDataAs<IDataArray>(largePath);
  CHECK(largeArrayPtr == nullptr);

  // Ancestor containers must exist
  CHECK(dataStructure.getDataAs<DataGroup>(k_GroupPath) != nullptr);
  CHECK(dataStructure.getDataAs<AttributeMatrix>(k_SmallAMPath) != nullptr);
}

TEST_CASE("Dream3dLoadingApi: LoadDataStructureMetadata loads all metadata")
{
  DataStructure srcDs = CreateSimpleTestDataStructure();
  fs::path filePath = WriteTestFile(srcDs, "Dream3dLoadingApiTest_AllMeta.dream3d");

  Result<DataStructure> result = dream3d::LoadDataStructureMetadata(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  const DataStructure& dataStructure = result.value();

  const auto& smallPath = k_SmallArrayPath;
  const auto& largePath = k_LargeArrayPath;

  // Both arrays must exist
  const auto* smallArrayPtr = dataStructure.getDataAs<IDataArray>(smallPath);
  REQUIRE(smallArrayPtr != nullptr);
  const auto* largeArrayPtr = dataStructure.getDataAs<IDataArray>(largePath);
  REQUIRE(largeArrayPtr != nullptr);

  // Both must have Empty stores (no data loaded)
  CHECK(smallArrayPtr->getStoreType() == IDataStore::StoreType::Empty);
  CHECK(largeArrayPtr->getStoreType() == IDataStore::StoreType::Empty);
}

TEST_CASE("StorageFormatPlan: current metadata preserves an empty component shape and reloads scalar values", "[StorageFormatPlan][T17][T22][T29]")
{
  DataStructure source;
  auto store = std::make_shared<DataStore<int32>>(ShapeType{3}, ShapeType{}, 0);
  store->setValue(0, 11);
  store->setValue(1, 22);
  store->setValue(2, 33);
  REQUIRE(DataArray<int32>::Create(source, "ScalarComponents", store) != nullptr);

  ScopedTempFile fileGuard{WriteTestFile(source, "Dream3dLoadingApiTest_EmptyComponentShape.dream3d")};
  auto resolver = std::make_shared<RecordingResolver>();
  DataStructure::SetDefaultFormatResolver(resolver);

  auto metadataResult = dream3d::LoadDataStructureMetadata(fileGuard.path);
  DataStructure::SetDefaultFormatResolver(std::make_shared<InMemoryFormatResolver>());
  SIMPLNX_RESULT_REQUIRE_VALID(metadataResult);
  const DataPath arrayPath({"ScalarComponents"});
  const auto* metadataArrayPtr = metadataResult.value().getDataAs<Int32ArrayType>(arrayPath);
  REQUIRE(metadataArrayPtr != nullptr);
  REQUIRE(metadataArrayPtr->getTupleShape().copyDimensions() == ShapeType{3});
  REQUIRE(metadataArrayPtr->getComponentShape().empty());
  REQUIRE(RequireTupleCount(metadataArrayPtr->getNumberOfTuples()) == 3);
  REQUIRE(metadataArrayPtr->getNumberOfComponents() == 1);
  REQUIRE(metadataArrayPtr->getStoreType() == IDataStore::StoreType::Empty);
  REQUIRE(resolver->paths == std::vector<DataPath>{arrayPath});
  REQUIRE(resolver->types == std::vector<DataType>{DataType::int32});
  REQUIRE(resolver->bytes == std::vector<uint64>{3 * sizeof(int32)});

  auto loadedResult = dream3d::LoadDataStructure(fileGuard.path);
  SIMPLNX_RESULT_REQUIRE_VALID(loadedResult);
  const auto* loadedArrayPtr = loadedResult.value().getDataAs<Int32ArrayType>(arrayPath);
  REQUIRE(loadedArrayPtr != nullptr);
  REQUIRE(loadedArrayPtr->getTupleShape().copyDimensions() == ShapeType{3});
  REQUIRE(loadedArrayPtr->getComponentShape().empty());
  REQUIRE(loadedArrayPtr->getSize() == 3);
  CHECK(loadedArrayPtr->getDataStoreRef().getValue(0) == 11);
  CHECK(loadedArrayPtr->getDataStoreRef().getValue(1) == 22);
  CHECK(loadedArrayPtr->getDataStoreRef().getValue(2) == 33);
}

TEST_CASE("StorageFormatPlan: current metadata rejects a missing component-shape attribute", "[StorageFormatPlan][T29]")
{
  ScopedTempFile fileGuard{CreateMalformedCurrentArrayFile("Dream3dLoadingApiTest_MissingComponentShape.dream3d")};
  auto result = dream3d::LoadDataStructureMetadata(fileGuard.path);
  REQUIRE(result.invalid());
  REQUIRE_FALSE(result.errors().empty());
  CHECK(result.errors().front().message.find("Component") != std::string::npos);
  CHECK(result.errors().front().message.find("MalformedArray") != std::string::npos);
}

TEST_CASE("StorageFormatPlan: current metadata rejects a nonnumeric component-shape attribute", "[StorageFormatPlan][T29]")
{
  ScopedTempFile fileGuard{CreateCorruptCurrentArrayFile("Dream3dLoadingApiTest_CorruptComponentShape.dream3d")};
  auto result = dream3d::LoadDataStructureMetadata(fileGuard.path);
  REQUIRE(result.invalid());
  REQUIRE_FALSE(result.errors().empty());
  CHECK(result.errors().front().message.find("ComponentDimensions") != std::string::npos);
  CHECK(result.errors().front().message.find("CorruptShapeArray") != std::string::npos);
  CHECK(result.errors().front().message.find("not numeric") != std::string::npos);
}

TEST_CASE("StorageFormatPlan: current metadata propagates a missing importable attribute", "[StorageFormatPlan][T29]")
{
  ScopedTempFile fileGuard{CreateMissingImportableCurrentArrayFile("Dream3dLoadingApiTest_MissingImportable.dream3d")};
  auto fileReader = hdf5::H5FileIO::ReadFile(fileGuard.path);
  REQUIRE(fileReader.isValid());
  auto dataStructureGroup = fileReader.openGroup(constants::k_DataStructureTag);
  hdf5::DataStructureReader structureReader;
  hdf5::DataArrayIO<int32> arrayIO;
  auto result = arrayIO.readData(structureReader, dataStructureGroup, "MissingImportableArray", DataObject::IdType{1}, {}, true);
  REQUIRE(result.invalid());
  REQUIRE_FALSE(result.errors().empty());
  CHECK(result.errors().front().message.find(constants::k_ImportableTag) != std::string::npos);
  CHECK(result.errors().front().message.find("MissingImportableArray") != std::string::npos);
}

TEST_CASE("StorageFormatPlan: eager current reader rejects overflowing shape metadata", "[StorageFormatPlan][T22][T29]")
{
  ScopedTempFile fileGuard{CreateOverflowCurrentArrayFile("Dream3dLoadingApiTest_OverflowShape.dream3d")};
  auto result = hdf5::DataStructureReader::ReadFile(fileGuard.path, false);
  REQUIRE(result.invalid());
  REQUIRE_FALSE(result.errors().empty());
  CHECK(result.errors().front().code == -89201);
  CHECK(result.errors().front().message.find("OverflowArray") != std::string::npos);
  CHECK(result.errors().front().message.find("overflow") != std::string::npos);
}

TEST_CASE("StorageFormatPlan: memory materialization consumes the recorded plan", "[StorageFormatPlan][T13][T21]")
{
  DataStructure source;
  auto store = std::make_shared<DataStore<int32>>(ShapeType{3}, ShapeType{1}, 0);
  store->setValue(0, 11);
  store->setValue(1, 22);
  store->setValue(2, 33);
  REQUIRE(Int32ArrayType::Create(source, "Values", std::move(store)) != nullptr);
  ScopedTempFile fileGuard{WriteTestFile(source, "Dream3dLoadingApiTest_RecordedMemoryPlan.dream3d")};

  DataStructure prepared;
  auto plannedResult = Int32ArrayType::CreatePlanned(prepared, "Values", {3}, {1}, Preferences::k_InMemoryFormat.str());
  SIMPLNX_RESULT_REQUIRE_VALID(plannedResult);
  auto resolver = std::make_shared<ThrowingCountingResolver>();
  prepared.setFormatResolver(resolver);
  auto fileReader = hdf5::H5FileIO::ReadFile(fileGuard.path);
  REQUIRE(fileReader.isValid());

  auto materializeResult = dream3d::detail::MaterializeImportedPaths(prepared, fileReader, {DataPath({"Values"})});
  SIMPLNX_RESULT_REQUIRE_VALID(materializeResult);
  CHECK(resolver->calls == 0);
  REQUIRE_NOTHROW(prepared.getDataRefAs<Int32ArrayType>(DataPath({"Values"})));
  const auto& values = prepared.getDataRefAs<Int32ArrayType>(DataPath({"Values"}));
  REQUIRE(values.getStoreType() == IDataStore::StoreType::InMemory);
  CHECK(values.getDataStoreRef().getValue(0) == 11);
  CHECK(values.getDataStoreRef().getValue(1) == 22);
  CHECK(values.getDataStoreRef().getValue(2) == 33);
}

TEST_CASE("StorageFormatPlan: legacy geometry metadata plans and reloads connectivity and bounds", "[simplnx][StorageFormatPlan][T17][T29]")
{
  ScopedTempFile fileGuard{CreateLegacyGeometryFile("Dream3dLoadingApiTest_LegacyGeometries.dream3d")};
  const std::vector<DataPath> arrayPaths = {DataPath({"LegacyVertex", "SharedVertexList"}),
                                            DataPath({"LegacyEdge", "SharedVertexList"}),
                                            DataPath({"LegacyEdge", "SharedEdgeList"}),
                                            DataPath({"LegacyTriangle", "SharedVertexList"}),
                                            DataPath({"LegacyTriangle", "SharedTriList"}),
                                            DataPath({"LegacyQuad", "SharedVertexList"}),
                                            DataPath({"LegacyQuad", "SharedQuadList"}),
                                            DataPath({"LegacyTetra", "SharedVertexList"}),
                                            DataPath({"LegacyTetra", "SharedTetList"}),
                                            DataPath({"LegacyHex", "SharedVertexList"}),
                                            DataPath({"LegacyHex", "SharedHexList"}),
                                            DataPath({"LegacyRect", "xBounds"}),
                                            DataPath({"LegacyRect", "yBounds"}),
                                            DataPath({"LegacyRect", "zBounds"})};

  auto metadataResult = dream3d::LoadDataStructureMetadata(fileGuard.path);
  SIMPLNX_RESULT_REQUIRE_VALID(metadataResult);
  const auto* quadMetadataPtr = metadataResult.value().getDataAs<IGeometry>(DataPath({"LegacyQuad"}));
  REQUIRE(quadMetadataPtr != nullptr);
  CHECK(quadMetadataPtr->getUnitDimensionality() == 2);
  for(const auto& path : arrayPaths)
  {
    INFO(path.toString());
    const auto* arrayPtr = metadataResult.value().getDataAs<IDataArray>(path);
    REQUIRE(arrayPtr != nullptr);
    REQUIRE(arrayPtr->getStoreType() == IDataStore::StoreType::Empty);
  }

  auto loadedResult = dream3d::LoadDataStructure(fileGuard.path);
  SIMPLNX_RESULT_REQUIRE_VALID(loadedResult);
  const auto* quadLoadedPtr = loadedResult.value().getDataAs<IGeometry>(DataPath({"LegacyQuad"}));
  REQUIRE(quadLoadedPtr != nullptr);
  CHECK(quadLoadedPtr->getUnitDimensionality() == 2);
  for(const auto& path : arrayPaths)
  {
    INFO(path.toString());
    const auto* arrayPtr = loadedResult.value().getDataAs<IDataArray>(path);
    REQUIRE(arrayPtr != nullptr);
    REQUIRE(arrayPtr->getStoreType() == IDataStore::StoreType::InMemory);
  }
  const auto* loadedVerticesPtr = loadedResult.value().getDataAs<Float32ArrayType>(DataPath({"LegacyVertex", "SharedVertexList"}));
  REQUIRE(loadedVerticesPtr != nullptr);
  for(usize index = 0; index < 12; ++index)
  {
    CHECK(loadedVerticesPtr->getDataStoreRef().getValue(index) == static_cast<float32>(index));
  }
  const auto* loadedEdgesPtr = loadedResult.value().getDataAs<UInt64ArrayType>(DataPath({"LegacyEdge", "SharedEdgeList"}));
  REQUIRE(loadedEdgesPtr != nullptr);
  CHECK(loadedEdgesPtr->getDataStoreRef().getValue(3) == 3);
  const auto* gridPtr = loadedResult.value().getDataAs<RectGridGeom>(DataPath({"LegacyRect"}));
  REQUIRE(gridPtr != nullptr);
  CHECK(gridPtr->getDimensions() == SizeVec3Type(2, 2, 2));
  const auto* xBoundsPtr = loadedResult.value().getDataAs<Float32ArrayType>(DataPath({"LegacyRect", "xBounds"}));
  REQUIRE(xBoundsPtr != nullptr);
  CHECK(xBoundsPtr->getDataStoreRef().getValue(2) == 2.0F);
}

TEST_CASE("StorageFormatPlan: selected execute import plans against complete destination context", "[StorageFormatPlan][T15][T25][T26]")
{
  DataStructure source = CreateMultiGroupTestDataStructure();
  ScopedTempFile fileGuard{WriteTestFile(source, "Dream3dLoadingApiTest_SelectedDestinationContext.dream3d")};

  DataStructure destination;
  REQUIRE(DataGroup::Create(destination, "ExistingMarker") != nullptr);
  auto resolver = std::make_shared<RecordingResolver>();
  resolver->required_context_paths = {DataPath({"ExistingMarker"}), k_GroupAPath, k_AttrMatAPath};
  destination.setFormatResolver(resolver);

  ImportH5ObjectPathsAction action(fileGuard.path, {k_GroupAPath, k_AttrMatAPath, k_ArrayA1Path});
  auto result = action.apply(destination, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  REQUIRE(resolver->context_was_complete);
  REQUIRE(resolver->paths == std::vector<DataPath>{k_ArrayA1Path});
  REQUIRE(resolver->types == std::vector<DataType>{DataType::int32});
  REQUIRE(resolver->bytes == std::vector<uint64>{k_PruneArraySize * sizeof(int32)});
  REQUIRE(destination.containsData(DataPath({"ExistingMarker"})));
  REQUIRE(destination.containsData(k_ArrayA1Path));
  REQUIRE_FALSE(destination.containsData(k_ArrayA2Path));
  REQUIRE_FALSE(destination.containsData(k_GroupBPath));
  const auto& array = destination.getDataRefAs<Int32ArrayType>(k_ArrayA1Path);
  for(usize index = 0; index < k_PruneArraySize; ++index)
  {
    CHECK(array.getDataStoreRef().getValue(index) == static_cast<int32>(index));
  }
}

TEST_CASE("StorageFormatPlan: incremental import finalizes exact leaves only", "[StorageFormatPlan][T26]")
{
  DataStructure source = CreateMultiGroupTestDataStructure();
  ScopedTempFile fileGuard{WriteTestFile(source, "Dream3dLoadingApiTest_ExactIncrementalLeaves.dream3d")};
  auto metadataResult = dream3d::LoadDataStructureMetadata(fileGuard.path);
  SIMPLNX_RESULT_REQUIRE_VALID(metadataResult);
  auto fileReader = hdf5::H5FileIO::ReadFile(fileGuard.path);
  REQUIRE(fileReader.isValid());

  auto& collection = Application::GetOrCreateInstance()->getIOCollection();
  ScopedRecordingImportFinalizer finalizerGuard(collection);
  DataStructure destination;

  REQUIRE(dream3d::FinishImportingObject(metadataResult.value(), destination, k_GroupAPath, fileReader, false).valid());
  REQUIRE(dream3d::FinishImportingObject(metadataResult.value(), destination, k_AttrMatAPath, fileReader, false).valid());
  CHECK(finalizerGuard.recorder->counters().calls.empty());

  REQUIRE(dream3d::FinishImportingObject(metadataResult.value(), destination, k_ArrayA1Path, fileReader, false).valid());
  REQUIRE(finalizerGuard.recorder->counters().calls.size() == 1);
  CHECK(finalizerGuard.recorder->counters().calls.front() == std::vector<DataPath>{k_ArrayA1Path});
  REQUIRE(destination.containsData(k_ArrayA1Path));
  REQUIRE_FALSE(destination.containsData(k_ArrayA2Path));
}

TEST_CASE("StorageFormatPlan: selected import planning failure leaves destination unchanged", "[StorageFormatPlan][T26]")
{
  DataStructure source = CreateSimpleTestDataStructure();
  ScopedTempFile fileGuard{WriteTestFile(source, "Dream3dLoadingApiTest_SelectedPlanningFailure.dream3d")};

  DataStructure destination;
  REQUIRE(DataGroup::Create(destination, "ExistingMarker") != nullptr);
  auto resolver = std::make_shared<RecordingResolver>();
  resolver->failure_message = "injected destination planning failure";
  destination.setFormatResolver(resolver);
  const auto originalPaths = destination.getAllDataPaths();
  const auto originalNextId = destination.getNextId();

  ImportH5ObjectPathsAction action(fileGuard.path, {k_GroupPath, k_SmallAMPath, k_SmallArrayPath});
  auto result = action.apply(destination, IDataAction::Mode::Preflight);
  REQUIRE(result.invalid());
  REQUIRE_FALSE(result.errors().empty());
  CHECK(result.errors().front().message.find(k_SmallArrayPath.toString()) != std::string::npos);
  CHECK(result.errors().front().message.find(resolver->failure_message) != std::string::npos);
  CHECK(destination.getAllDataPaths() == originalPaths);
  CHECK(destination.getNextId() == originalNextId);
}

TEST_CASE("StorageFormatPlan: selected geometry import preserves partial selection", "[simplnx][StorageFormatPlan][T26]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  ScopedTempFile fileGuard{CreateLegacyGeometryFile("Dream3dLoadingApiTest_PartialLegacyGeometry.dream3d")};
  const DataPath geometryPath({"LegacyEdge"});
  const DataPath verticesPath({"LegacyEdge", "SharedVertexList"});
  const DataPath edgesPath({"LegacyEdge", "SharedEdgeList"});

  DataStructure destination;
  ImportH5ObjectPathsAction action(fileGuard.path, {geometryPath, verticesPath});
  auto actionApplyResult = action.apply(destination, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(actionApplyResult);
  const auto* edgePtr = destination.getDataAs<IGeometry>(geometryPath);
  REQUIRE(edgePtr != nullptr);
  CHECK(edgePtr->getUnitDimensionality() == 1);
  REQUIRE_FALSE(destination.containsData(edgesPath));
  const auto* verticesPtr = destination.getDataAs<Float32ArrayType>(verticesPath);
  REQUIRE(verticesPtr != nullptr);
  if(mode == IDataAction::Mode::Preflight)
  {
    CHECK(verticesPtr->getStoreType() == IDataStore::StoreType::Empty);
  }
  else
  {
    REQUIRE(verticesPtr->getSize() == 12);
    CHECK((*verticesPtr)[11] == 11.0F);
  }
}

TEST_CASE("Dream3dLoadingApi: LoadDataStructure with invalid path returns error")
{
  const fs::path bogusPath("/tmp/nonexistent_dream3d_file_12345.dream3d");

  const auto result = [&bogusPath] {
    const hdf5::H5ErrorPrintingGuard printingGuard;
    return dream3d::LoadDataStructure(bogusPath);
  }();

  REQUIRE(result.invalid());
  REQUIRE(!result.errors().empty());
  CHECK(result.errors()[0].code == -1);
}

TEST_CASE("Dream3dLoadingApi: LoadDataStructure with legacy file")
{
  const fs::path legacyPath = fs::path(unit_test::k_SourceDir.view()) / "test" / "Data" / "LegacyData.dream3d";
  REQUIRE(fs::exists(legacyPath));

  Result<DataStructure> result = dream3d::LoadDataStructure(legacyPath);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  // Verify the DataStructure has content (legacy files should load successfully)
  const DataStructure& dataStructure = result.value();
  CHECK(!dataStructure.getAllDataPaths().empty());
}

TEST_CASE("StorageFormatPlan: legacy dataset metadata receives a validated plan", "[StorageFormatPlan][T17][T29]")
{
  const fs::path legacyPath = fs::path(unit_test::k_SourceDir.view()) / "test" / "Data" / "LegacyData.dream3d";
  REQUIRE(fs::exists(legacyPath));
  auto resolver = std::make_shared<RecordingResolver>();
  DataStructure::SetDefaultFormatResolver(resolver);

  auto result = dream3d::LoadDataStructureMetadata(legacyPath);
  DataStructure::SetDefaultFormatResolver(std::make_shared<InMemoryFormatResolver>());
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  const DataPath arrayPath({"DataContainer", "AttributeMatrix", "Float32"});
  const auto* arrayPtr = result.value().getDataAs<Float32ArrayType>(arrayPath);
  REQUIRE(arrayPtr != nullptr);
  REQUIRE(arrayPtr->getStoreType() == IDataStore::StoreType::Empty);
  REQUIRE(arrayPtr->getTupleShape().copyDimensions() == ShapeType{1});
  REQUIRE(arrayPtr->getComponentShape() == ShapeType{1});
  const auto pathIter = std::find(resolver->paths.begin(), resolver->paths.end(), arrayPath);
  REQUIRE(pathIter != resolver->paths.end());
  const usize index = static_cast<usize>(std::distance(resolver->paths.begin(), pathIter));
  REQUIRE(resolver->types[index] == DataType::float32);
  REQUIRE(resolver->bytes[index] == sizeof(float32));
}

TEST_CASE("StorageFormatPlan: malformed legacy shape metadata preserves its attribute error", "[StorageFormatPlan][T29]")
{
  ScopedTempFile fileGuard{CreateMalformedLegacyArrayFile("Dream3dLoadingApiTest_MalformedLegacyShape.dream3d")};
  auto result = dream3d::LoadDataStructureMetadata(fileGuard.path);
  REQUIRE(result.invalid());
  REQUIRE_FALSE(result.errors().empty());
  CHECK(result.errors().front().message.find("ComponentDimensions") != std::string::npos);
  CHECK(result.errors().front().message.find("MalformedLegacyArray") != std::string::npos);
}

TEST_CASE("StorageFormatPlan: legacy Statistics attributes remain eagerly materialized", "[StorageFormatPlan][T17]")
{
  ScopedTempFile fileGuard{CreateLegacyStatisticsFile("Dream3dLoadingApiTest_LegacyStatistics.dream3d")};
  auto result = dream3d::LoadDataStructureMetadata(fileGuard.path);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  const DataPath attributePath({"StatsContainer", "Statistics", "Values_Mean"});
  const auto* attributeArrayPtr = result.value().getDataAs<Float32ArrayType>(attributePath);
  REQUIRE(attributeArrayPtr != nullptr);
  REQUIRE(attributeArrayPtr->getStoreType() == IDataStore::StoreType::InMemory);
  REQUIRE(attributeArrayPtr->getTupleShape().copyDimensions() == ShapeType{3});
  REQUIRE(attributeArrayPtr->getComponentShape() == ShapeType{1});
  CHECK(attributeArrayPtr->getDataStoreRef().getValue(0) == 4.0F);
  CHECK(attributeArrayPtr->getDataStoreRef().getValue(1) == 5.0F);
  CHECK(attributeArrayPtr->getDataStoreRef().getValue(2) == 6.0F);
}

TEST_CASE("StorageFormatPlan: selected legacy Statistics values use an independent destination store", "[StorageFormatPlan][T17][T25][T26]")
{
  ScopedTempFile fileGuard{CreateLegacyStatisticsFile("Dream3dLoadingApiTest_SelectedLegacyStatistics.dream3d")};
  auto& cache = dream3d::Dream3dPreflightCache::Instance();
  cache.clear();
  auto cleanup = MakeScopeGuard([&cache]() noexcept { cache.clear(); });

  const DataPath containerPath({"StatsContainer"});
  const DataPath statisticsPath({"StatsContainer", "Statistics"});
  const DataPath attributePath({"StatsContainer", "Statistics", "Values_Mean"});
  auto sourceResult = cache.fetch(fileGuard.path);
  SIMPLNX_RESULT_REQUIRE_VALID(sourceResult);
  const auto* sourceArrayPtr = sourceResult.value().getDataAs<Float32ArrayType>(attributePath);
  REQUIRE(sourceArrayPtr != nullptr);
  REQUIRE(sourceArrayPtr->getStoreType() == IDataStore::StoreType::InMemory);

  DataStructure destination;
  auto resolver = std::make_shared<RecordingResolver>();
  destination.setFormatResolver(resolver);
  ImportH5ObjectPathsAction action(fileGuard.path, {containerPath, statisticsPath, attributePath});
  auto importResult = action.apply(destination, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(importResult);

  auto* destinationArrayPtr = destination.getDataAs<Float32ArrayType>(attributePath);
  REQUIRE(destinationArrayPtr != nullptr);
  REQUIRE(destinationArrayPtr->getStoreType() == IDataStore::StoreType::InMemory);
  REQUIRE(destinationArrayPtr->getIDataStore() != sourceArrayPtr->getIDataStore());
  REQUIRE(resolver->paths == std::vector<DataPath>{attributePath});
  REQUIRE(resolver->types == std::vector<DataType>{DataType::float32});
  REQUIRE(resolver->bytes == std::vector<uint64>{3 * sizeof(float32)});
  CHECK(destinationArrayPtr->getDataStoreRef().getValue(0) == 4.0F);
  CHECK(destinationArrayPtr->getDataStoreRef().getValue(1) == 5.0F);
  CHECK(destinationArrayPtr->getDataStoreRef().getValue(2) == 6.0F);

  destinationArrayPtr->getDataStoreRef().setValue(0, 99.0F);
  auto nextSourceResult = cache.fetch(fileGuard.path);
  SIMPLNX_RESULT_REQUIRE_VALID(nextSourceResult);
  const auto* nextSourceArrayPtr = nextSourceResult.value().getDataAs<Float32ArrayType>(attributePath);
  REQUIRE(nextSourceArrayPtr != nullptr);
  REQUIRE(nextSourceArrayPtr->getIDataStore() != destinationArrayPtr->getIDataStore());
  CHECK(nextSourceArrayPtr->getDataStoreRef().getValue(0) == 4.0F);
}

TEST_CASE("Dream3dLoadingApi: LoadDataStructureArrays prune verification")
{
  DataStructure srcDs = CreateMultiGroupTestDataStructure();
  fs::path filePath = WriteTestFile(srcDs, "Dream3dLoadingApiTest_Prune.dream3d");

  Result<DataStructure> result = dream3d::LoadDataStructureArrays(filePath, {k_ArrayA1Path});
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  const DataStructure& dataStructure = result.value();

  // ArrayA1 and its ancestors must exist
  const auto* arrayA1Ptr = dataStructure.getDataAs<Int32ArrayType>(k_ArrayA1Path);
  REQUIRE(arrayA1Ptr != nullptr);
  REQUIRE(RequireTupleCount(arrayA1Ptr->getNumberOfTuples()) == k_PruneArraySize);
  CHECK(dataStructure.getDataAs<DataGroup>(k_GroupAPath) != nullptr);
  CHECK(dataStructure.getDataAs<AttributeMatrix>(k_AttrMatAPath) != nullptr);

  // ArrayA2 must NOT exist (same group, but not requested)
  CHECK(dataStructure.getDataAs<Int32ArrayType>(k_ArrayA2Path) == nullptr);

  // GroupB and its children must NOT exist
  CHECK(dataStructure.getDataAs<DataGroup>(k_GroupBPath) == nullptr);
  CHECK(dataStructure.getDataAs<Float32ArrayType>(k_ArrayB1Path) == nullptr);
  CHECK(dataStructure.getDataAs<Float32ArrayType>(k_ArrayB2Path) == nullptr);
}

TEST_CASE("Dream3dLoadingApi: selected StringArray preserves metadata and values", "[simplnx][Dream3dLoadingApi][SelectiveImport]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const auto source = CreateNonnumericSelectionTestDataStructure();
  const auto filePath = WriteTestFile(source, "Dream3dLoadingApiTest_SelectedStrings.dream3d");
  ScopedTempFile fileGuard(filePath);

  auto metadataResult = dream3d::LoadDataStructureArraysMetadata(filePath, {k_NonnumericStringArrayPath});
  SIMPLNX_RESULT_REQUIRE_VALID(metadataResult);
  const DataStructure& metadata = metadataResult.value();
  const StringArray* metadataStringsPtr = nullptr;
  REQUIRE_NOTHROW(metadataStringsPtr = &metadata.getDataRefAs<StringArray>(k_NonnumericStringArrayPath));
  REQUIRE(metadataStringsPtr != nullptr);
  CHECK(metadataStringsPtr->isPlaceholder());
  REQUIRE_THROWS_AS(metadataStringsPtr->at(0), std::runtime_error);
  CHECK(metadata.containsData(k_NonnumericGroupPath));
  CHECK(metadata.containsData(k_NonnumericAttrMatPath));
  CHECK_FALSE(metadata.containsData(k_NonnumericNumericArrayPath));
  CHECK_FALSE(metadata.containsData(k_NonnumericRecoverySiblingPath));
  CHECK_FALSE(metadata.containsData(k_NonnumericNeighborListPath));

  auto loadResult = dream3d::LoadDataStructureArrays(filePath, {k_NonnumericStringArrayPath});
  SIMPLNX_RESULT_REQUIRE_VALID(loadResult);
  DataStructure loaded = std::move(loadResult.value());
  StringArray* loadedStringsPtr = nullptr;
  REQUIRE_NOTHROW(loadedStringsPtr = &loaded.getDataRefAs<StringArray>(k_NonnumericStringArrayPath));
  REQUIRE(loadedStringsPtr != nullptr);
  CHECK_FALSE(loadedStringsPtr->isPlaceholder());
  CHECK(loadedStringsPtr->values() == std::vector<std::string>{"alpha", "", "omega"});
  CHECK(loaded.containsData(k_NonnumericGroupPath));
  CHECK(loaded.containsData(k_NonnumericAttrMatPath));
  CHECK_FALSE(loaded.containsData(k_NonnumericNumericArrayPath));
  CHECK_FALSE(loaded.containsData(k_NonnumericRecoverySiblingPath));
  CHECK_FALSE(loaded.containsData(k_NonnumericNeighborListPath));
  unit_test::CheckArraysInheritTupleDims(loaded);

  const ImportH5ObjectPathsAction action(filePath, {k_NonnumericGroupPath, k_NonnumericAttrMatPath, k_NonnumericStringArrayPath});
  DataStructure preflightDestination;
  auto preflightResult = action.apply(preflightDestination, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult);
  StringArray* preflightStringsPtr = nullptr;
  REQUIRE_NOTHROW(preflightStringsPtr = &preflightDestination.getDataRefAs<StringArray>(k_NonnumericStringArrayPath));
  REQUIRE(preflightStringsPtr != nullptr);
  CHECK(preflightStringsPtr->isPlaceholder());
  REQUIRE_THROWS_AS(preflightStringsPtr->at(0), std::runtime_error);
  CHECK_FALSE(preflightDestination.containsData(k_NonnumericNumericArrayPath));
  CHECK_FALSE(preflightDestination.containsData(k_NonnumericRecoverySiblingPath));
  CHECK_FALSE(preflightDestination.containsData(k_NonnumericNeighborListPath));
  unit_test::CheckArraysInheritTupleDims(preflightDestination);

  DataStructure executeDestination;
  auto executeResult = action.apply(executeDestination, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult);
  StringArray* executeStringsPtr = nullptr;
  REQUIRE_NOTHROW(executeStringsPtr = &executeDestination.getDataRefAs<StringArray>(k_NonnumericStringArrayPath));
  REQUIRE(executeStringsPtr != nullptr);
  CHECK_FALSE(executeStringsPtr->isPlaceholder());
  CHECK(executeStringsPtr->values() == std::vector<std::string>{"alpha", "", "omega"});
  CHECK(executeDestination.containsData(k_NonnumericGroupPath));
  CHECK(executeDestination.containsData(k_NonnumericAttrMatPath));
  CHECK_FALSE(executeDestination.containsData(k_NonnumericNumericArrayPath));
  CHECK_FALSE(executeDestination.containsData(k_NonnumericRecoverySiblingPath));
  CHECK_FALSE(executeDestination.containsData(k_NonnumericNeighborListPath));
  unit_test::CheckArraysInheritTupleDims(executeDestination);
}

TEST_CASE("Dream3dLoadingApi: empty packed values preserve every neighbor list row", "[simplnx][Dream3dLoadingApi][NeighborList]")
{
  const bool inMatrix = GENERATE(false, true);
  const bool selective = GENERATE(false, true);
  CAPTURE(inMatrix, selective);
  const auto application = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure source;
  const DataPath control({"Control"});
  const DataPath listsPath = inMatrix ? DataPath({"Features", "Lists"}) : DataPath({"Lists"});
  std::optional<DataObject::IdType> parent;
  if(inMatrix)
  {
    const auto* matrixPtr = AttributeMatrix::Create(source, "Features", TupleShapeType({4}));
    REQUIRE(matrixPtr != nullptr);
    parent = matrixPtr->getId();
  }
  REQUIRE(NeighborList<int32>::Create(source, "Lists", ShapeType{4}, parent) != nullptr);
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(source, "Control", ShapeType{2}, ShapeType{1});
  REQUIRE(valuesPtr != nullptr);
  (*valuesPtr)[0] = 42;
  (*valuesPtr)[1] = 99;
  const int32 level = GENERATE(0, 5);
  CAPTURE(level);
  const ScopedTempFile file(GetTestOutputDir() / "AllEmptyLists.dream3d");
  hdf5::DataStructureWriter::WriteOptions options;
  options.compression_level = level;
  const auto written = dream3d::WriteFile(file.path, source, Pipeline{}, false, options);
  SIMPLNX_RESULT_REQUIRE_VALID(written);

  auto loaded = selective ? dream3d::LoadDataStructureArrays(file.path, {listsPath, control}) : dream3d::ImportDataStructureFromFile(file.path, false);
  SIMPLNX_RESULT_REQUIRE_VALID(loaded);
  const auto* listsPtr = loaded.value().getDataAs<NeighborList<int32>>(listsPath);
  REQUIRE(listsPtr != nullptr);
  REQUIRE(listsPtr->getIListStore() != nullptr);
  CHECK(listsPtr->getTupleShape().compareShape(TupleShapeType({4})) == ShapeComparison::Equal);
  for(int32 row = 0; row < 4; ++row)
  {
    CHECK(listsPtr->getList(row).empty());
  }
  const auto* controlPtr = loaded.value().getDataAs<Int32ArrayType>(control);
  REQUIRE(controlPtr != nullptr);
  REQUIRE(controlPtr->getSize() == 2);
  CHECK((*controlPtr)[0] == 42);
  CHECK((*controlPtr)[1] == 99);
}

TEST_CASE("Dream3dLoadingApi: invalid neighbor counts cannot describe packed values", "[simplnx][Dream3dLoadingApi][NeighborList]")
{
  const int32 firstCount = GENERATE(-1, 0, 2);
  const bool selective = GENERATE(false, true);
  CAPTURE(firstCount, selective);
  const auto application = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure source;
  auto* listsPtr = NeighborList<int32>::Create(source, "Lists", ShapeType{2});
  REQUIRE(listsPtr != nullptr);
  listsPtr->setList(0, std::vector<int32>{7});
  const ScopedTempFile file(WriteTestFile(source, "InvalidListCounts.dream3d"));
  {
    const std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
    hdf5::FileIdHandle fileId{H5Fopen(file.path.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileId.isValid());
    hdf5::DatasetIdHandle datasetId{H5Dopen2(fileId.get(), "DataStructure/Lists_NumNeighbors", H5P_DEFAULT)};
    REQUIRE(datasetId.isValid());
    const std::array<int32, 2> counts = {firstCount, 0};
    REQUIRE(H5Dwrite(datasetId.get(), H5T_NATIVE_INT32, H5S_ALL, H5S_ALL, H5P_DEFAULT, counts.data()) >= 0);
    REQUIRE(datasetId.close() >= 0);
    REQUIRE(fileId.close() >= 0);
  }
  auto loaded = selective ? dream3d::LoadDataStructureArrays(file.path, {DataPath({"Lists"})}) : dream3d::ImportDataStructureFromFile(file.path, false);
  SIMPLNX_RESULT_REQUIRE_INVALID(loaded);
  REQUIRE(loaded.errors().size() == 1);
  CHECK(loaded.errors().front().code == (firstCount == 0 ? -150208 : -150205));
}

TEST_CASE("Dream3dLoadingApi: selected NeighborList preserves metadata and values", "[simplnx][Dream3dLoadingApi][SelectiveImport]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const auto source = CreateNonnumericSelectionTestDataStructure();
  const auto filePath = WriteTestFile(source, "Dream3dLoadingApiTest_SelectedNeighborLists.dream3d");
  ScopedTempFile fileGuard(filePath);

  auto metadataResult = dream3d::LoadDataStructureArraysMetadata(filePath, {k_NonnumericNeighborListPath});
  SIMPLNX_RESULT_REQUIRE_VALID(metadataResult);
  const DataStructure& metadata = metadataResult.value();
  const NeighborList<int32>* metadataNeighborListPtr = nullptr;
  REQUIRE_NOTHROW(metadataNeighborListPtr = &metadata.getDataRefAs<NeighborList<int32>>(k_NonnumericNeighborListPath));
  REQUIRE(metadataNeighborListPtr != nullptr);
  CHECK(dynamic_cast<const EmptyListStore<int32>*>(metadataNeighborListPtr->getIListStore()) != nullptr);
  CHECK(metadata.containsData(k_NonnumericGroupPath));
  CHECK(metadata.containsData(k_NonnumericAttrMatPath));
  CHECK_FALSE(metadata.containsData(k_NonnumericNumericArrayPath));
  CHECK_FALSE(metadata.containsData(k_NonnumericRecoverySiblingPath));
  CHECK_FALSE(metadata.containsData(k_NonnumericStringArrayPath));

  auto loadResult = dream3d::LoadDataStructureArrays(filePath, {k_NonnumericNeighborListPath});
  SIMPLNX_RESULT_REQUIRE_VALID(loadResult);
  DataStructure loaded = std::move(loadResult.value());
  NeighborList<int32>* loadedNeighborListPtr = nullptr;
  REQUIRE_NOTHROW(loadedNeighborListPtr = &loaded.getDataRefAs<NeighborList<int32>>(k_NonnumericNeighborListPath));
  REQUIRE(loadedNeighborListPtr != nullptr);
  CHECK(loadedNeighborListPtr->getList(0).empty());
  CHECK(loadedNeighborListPtr->getList(1) == std::vector<int32>{7, 11});
  CHECK(loadedNeighborListPtr->getList(2) == std::vector<int32>{13});
  CHECK(loaded.containsData(k_NonnumericGroupPath));
  CHECK(loaded.containsData(k_NonnumericAttrMatPath));
  CHECK_FALSE(loaded.containsData(k_NonnumericNumericArrayPath));
  CHECK_FALSE(loaded.containsData(k_NonnumericRecoverySiblingPath));
  CHECK_FALSE(loaded.containsData(k_NonnumericStringArrayPath));
  unit_test::CheckArraysInheritTupleDims(loaded);

  const ImportH5ObjectPathsAction action(filePath, {k_NonnumericGroupPath, k_NonnumericAttrMatPath, k_NonnumericNeighborListPath});
  DataStructure preflightDestination;
  auto preflightResult = action.apply(preflightDestination, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult);
  NeighborList<int32>* preflightNeighborListPtr = nullptr;
  REQUIRE_NOTHROW(preflightNeighborListPtr = &preflightDestination.getDataRefAs<NeighborList<int32>>(k_NonnumericNeighborListPath));
  REQUIRE(preflightNeighborListPtr != nullptr);
  CHECK(dynamic_cast<const EmptyListStore<int32>*>(preflightNeighborListPtr->getIListStore()) != nullptr);
  CHECK_FALSE(preflightDestination.containsData(k_NonnumericNumericArrayPath));
  CHECK_FALSE(preflightDestination.containsData(k_NonnumericRecoverySiblingPath));
  CHECK_FALSE(preflightDestination.containsData(k_NonnumericStringArrayPath));
  unit_test::CheckArraysInheritTupleDims(preflightDestination);

  DataStructure executeDestination;
  auto executeResult = action.apply(executeDestination, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult);
  NeighborList<int32>* executeNeighborListPtr = nullptr;
  REQUIRE_NOTHROW(executeNeighborListPtr = &executeDestination.getDataRefAs<NeighborList<int32>>(k_NonnumericNeighborListPath));
  REQUIRE(executeNeighborListPtr != nullptr);
  CHECK(executeNeighborListPtr->getList(0).empty());
  CHECK(executeNeighborListPtr->getList(1) == std::vector<int32>{7, 11});
  CHECK(executeNeighborListPtr->getList(2) == std::vector<int32>{13});
  CHECK(executeDestination.containsData(k_NonnumericGroupPath));
  CHECK(executeDestination.containsData(k_NonnumericAttrMatPath));
  CHECK_FALSE(executeDestination.containsData(k_NonnumericNumericArrayPath));
  CHECK_FALSE(executeDestination.containsData(k_NonnumericRecoverySiblingPath));
  CHECK_FALSE(executeDestination.containsData(k_NonnumericStringArrayPath));
  unit_test::CheckArraysInheritTupleDims(executeDestination);
}

TEST_CASE("Dream3dLoadingApi: a NeighborList keeps its tuple axes", "[simplnx][Dream3dLoadingApi][NeighborList]")
{
  const auto app = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const ShapeType dims = GENERATE(ShapeType{2, 3}, ShapeType{6});
  CAPTURE(dims);
  DataStructure source;
  auto* rowsPtr = NeighborList<int32>::Create(source, "Rows", dims);
  REQUIRE(rowsPtr != nullptr);
  const bool populated = GENERATE(false, true);
  CAPTURE(populated);
  if(populated)
  {
    rowsPtr->setList(5, std::vector<int32>{8, 13});
  }
  const DataPath path({"Rows"});
  const ScopedTempFile file(WriteTestFile(source, "NeighborListAxes.dream3d"));

  SECTION("The counts remain flat for row-range reads")
  {
    auto reader = hdf5::H5FileIO::ReadFile(file.path);
    auto group = reader.openGroup(constants::k_DataStructureTag);
    CHECK(group.openDataset(rowsPtr->getNumNeighborsArrayName()).getDimensions() == ShapeType{6, 1});
    CHECK(group.openDataset("Rows").hasAttribute("NeighborListTupleDimensions") == (dims.size() > 1));
  }

  SECTION("Metadata preserves the axes without loading values")
  {
    auto preview = dream3d::LoadDataStructureArraysMetadata(file.path, {path});
    SIMPLNX_RESULT_REQUIRE_VALID(preview);
    const auto& rows = preview.value().getDataRefAs<NeighborList<int32>>(path);
    CHECK(rows.getTupleShape().compareShape(TupleShapeType(dims)) == ShapeComparison::Equal);
    CHECK(RequireTupleCount(rows.getNumberOfTuples()) == 6);
    CHECK(dynamic_cast<const EmptyListStore<int32>*>(rows.getIListStore()) != nullptr);
  }

  SECTION("Metadata loads when the counts omit their component shape")
  {
    {
      auto writer = hdf5::H5FileIO::AppendFile(file.path);
      writer.openGroup(constants::k_DataStructureTag).openDataset(rowsPtr->getNumNeighborsArrayName()).deleteAttribute(io_constants::k_ComponentShapeTag);
    }
    auto preview = dream3d::LoadDataStructureArraysMetadata(file.path, {path});
    SIMPLNX_RESULT_REQUIRE_VALID(preview);
    CHECK(preview.value().getDataRefAs<NeighborList<int32>>(path).getTupleShape().compareShape(TupleShapeType(dims)) == ShapeComparison::Equal);
  }

  SECTION("Full and selected imports preserve every row")
  {
    const bool selective = GENERATE(false, true);
    CAPTURE(selective);
    auto loaded = selective ? dream3d::LoadDataStructureArrays(file.path, {path}) : dream3d::ImportDataStructureFromFile(file.path, false);
    SIMPLNX_RESULT_REQUIRE_VALID(loaded);
    const auto& rows = loaded.value().getDataRefAs<NeighborList<int32>>(path);
    CHECK(rows.getTupleShape().compareShape(TupleShapeType(dims)) == ShapeComparison::Equal);
    REQUIRE(RequireTupleCount(rows.getNumberOfTuples()) == 6);
    for(int32 row = 0; row < 5; ++row)
    {
      CHECK(rows.getList(row).empty());
    }
    if(populated)
    {
      CHECK(rows.getList(5) == std::vector<int32>{8, 13});
    }
    else
    {
      CHECK(rows.getList(5).empty());
    }
  }
}

TEST_CASE("Dream3dLoadingApi: empty packed NeighborList values with a nonzero count have a distinct error", "[simplnx][Dream3dLoadingApi][NeighborList]")
{
  const auto app = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure source;
  REQUIRE(NeighborList<int32>::Create(source, "Rows", ShapeType{2, 3}) != nullptr);
  const ScopedTempFile file(WriteTestFile(source, "EmptyNeighborListValues.dream3d"));
  {
    const std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
    hdf5::FileIdHandle fileId{H5Fopen(file.path.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileId.isValid());
    hdf5::DatasetIdHandle datasetId{H5Dopen2(fileId.get(), "DataStructure/Rows_NumNeighbors", H5P_DEFAULT)};
    REQUIRE(datasetId.isValid());
    const std::array<int32, 6> counts = {0, 0, 0, 0, 0, 1};
    REQUIRE(H5Dwrite(datasetId.get(), H5T_NATIVE_INT32, H5S_ALL, H5S_ALL, H5P_DEFAULT, counts.data()) >= 0);
  }
  const bool selective = GENERATE(false, true);
  CAPTURE(selective);
  auto loaded = selective ? dream3d::LoadDataStructureArrays(file.path, {DataPath({"Rows"})}) : dream3d::ImportDataStructureFromFile(file.path, false);
  SIMPLNX_RESULT_REQUIRE_INVALID(loaded);
  REQUIRE(loaded.errors().size() == 1);
  CHECK(loaded.errors().front().code == -150207);
}

TEST_CASE("Dream3dLoadingApi: invalid NeighborList axes cannot fall back to flat counts", "[simplnx][Dream3dLoadingApi][NeighborList]")
{
  const auto app = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure source;
  auto* rowsPtr = NeighborList<int32>::Create(source, "Rows", ShapeType{2, 3});
  REQUIRE(rowsPtr != nullptr);
  rowsPtr->setList(5, std::vector<int32>{8, 13});
  const ScopedTempFile file(WriteTestFile(source, "InvalidNeighborListAxes.dream3d"));
  {
    auto writer = hdf5::H5FileIO::AppendFile(file.path);
    auto group = writer.openGroup(constants::k_DataStructureTag);
    auto dataset = group.openDataset("Rows");
    SECTION("Missing axes or an incorrect row count")
    {
      // The last product wraps to six without checked multiplication.
      const auto dims = GENERATE(ShapeType{}, ShapeType{2, 4}, ShapeType{std::numeric_limits<usize>::max() / 2 + 4, 2});
      const bool changeCounts = GENERATE(false, true);
      CAPTURE(dims, changeCounts);
      const auto result = changeCounts ? group.openDataset(rowsPtr->getNumNeighborsArrayName()).writeVectorAttribute(io_constants::k_TupleShapeTag, dims) :
                                         dataset.writeVectorAttribute("NeighborListTupleDimensions", dims);
      SIMPLNX_RESULT_REQUIRE_VALID(result);
    }
    SECTION("The counts array has multiple components")
    {
      const auto result = group.openDataset(rowsPtr->getNumNeighborsArrayName()).writeVectorAttribute(io_constants::k_ComponentShapeTag, ShapeType{2});
      SIMPLNX_RESULT_REQUIRE_VALID(result);
    }
    SECTION("The dimensions have the wrong type")
    {
      const auto result = dataset.writeVectorAttribute("NeighborListTupleDimensions", std::vector<float64>{2.5, 3.0});
      SIMPLNX_RESULT_REQUIRE_VALID(result);
    }
  }
  auto preview = dream3d::LoadDataStructureMetadata(file.path);
  SIMPLNX_RESULT_REQUIRE_INVALID(preview);
  auto full = dream3d::ImportDataStructureFromFile(file.path, false);
  SIMPLNX_RESULT_REQUIRE_INVALID(full);
  auto selected = dream3d::LoadDataStructureArrays(file.path, {DataPath({"Rows"})});
  SIMPLNX_RESULT_REQUIRE_INVALID(selected);
}

TEST_CASE("ImportH5ObjectPathsAction rejects a selected child without a parent", "[simplnx][Dream3dLoadingApi][SelectiveImport]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const auto source = CreateNonnumericSelectionTestDataStructure();
  const auto filePath = WriteTestFile(source, "Dream3dLoadingApiTest_ActionMissingParent.dream3d");
  ScopedTempFile fileGuard(filePath);

  const ImportH5ObjectPathsAction action(filePath, {k_NonnumericStringArrayPath});
  DataStructure destination;
  auto importResult = action.apply(destination, IDataAction::Mode::Execute);
  REQUIRE(importResult.invalid());
  REQUIRE_FALSE(importResult.errors().empty());
  CHECK(importResult.errors()[0].code == -6202);
  CHECK_FALSE(destination.containsData(k_NonnumericStringArrayPath));
}

TEST_CASE("Dream3dLoadingApi: in-memory recovery placeholder warning skips only the malformed array", "[simplnx][Dream3dLoadingApi][Recovery]")
{
  const auto source = CreateNonnumericSelectionTestDataStructure();
  const auto filePath = WriteTestFile(source, "Dream3dLoadingApiTest_InMemoryRecoveryPlaceholder.dream3d");
  ScopedTempFile fileGuard(filePath);
  SetRecoveryPlaceholderComponentShape(filePath);

  auto fileReader = hdf5::H5FileIO::ReadFile(filePath);
  REQUIRE(fileReader.isValid());
  auto dataStructureGroup = fileReader.openGroup("DataStructure");
  REQUIRE(dataStructureGroup.isValid());
  auto group = dataStructureGroup.openGroup(k_NonnumericGroupName.str());
  REQUIRE(group.isValid());
  auto attrMat = group.openGroup(k_NonnumericAttrMatName.str());
  REQUIRE(attrMat.isValid());

  hdf5::DataStructureReader fullReader;
  const auto fullReaderResult = fullReader.readGroup(dataStructureGroup);
  REQUIRE(fullReaderResult.valid());
  REQUIRE(ContainsWarning(fullReaderResult, -89200));
  CHECK_FALSE(fullReaderResult.value().containsData(k_NonnumericNumericArrayPath));
  CHECK(fullReader.getDataStructure().containsData(k_NonnumericRecoverySiblingPath));

  // The local manager bypasses global optional I/O registrations. This keeps
  // the test on the same core in-memory import path in both build variants.
  hdf5::DataStructureReader coreReader(new hdf5::DataIOManager());
  const auto malformedResult = coreReader.readObjectFromGroup(attrMat, k_NonnumericNumericArrayName.str());
  REQUIRE(malformedResult.valid());
  REQUIRE(ContainsWarning(malformedResult, -89200));
  CHECK_FALSE(coreReader.getDataStructure().containsData(DataPath({k_NonnumericNumericArrayName})));

  const auto siblingResult = coreReader.readObjectFromGroup(attrMat, k_NonnumericRecoverySiblingName.str());
  REQUIRE(siblingResult.valid());
  CHECK(siblingResult.warnings().empty());
  Int32ArrayType* siblingArrayPtr = nullptr;
  const DataPath siblingPath({k_NonnumericRecoverySiblingName});
  REQUIRE_NOTHROW(siblingArrayPtr = &coreReader.getDataStructure().getDataRefAs<Int32ArrayType>(siblingPath));
  REQUIRE(siblingArrayPtr != nullptr);
  CHECK(siblingArrayPtr->getDataStoreRef().getValue(0) == 3);
  CHECK(siblingArrayPtr->getDataStoreRef().getValue(1) == 6);
  CHECK(siblingArrayPtr->getDataStoreRef().getValue(2) == 9);
}

TEST_CASE("Dream3dLoadingApi: public full load preserves an in-memory recovery warning", "[simplnx][Dream3dLoadingApi][Recovery]")
{
  const auto application = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const auto source = CreateNonnumericSelectionTestDataStructure();
  const auto filePath = WriteTestFile(source, "Dream3dLoadingApiTest_PublicFullRecoveryWarning.dream3d");
  ScopedTempFile fileGuard(filePath);
  SetRecoveryPlaceholderComponentShape(filePath);

  auto& collection = application->getIOCollection();
  ScopedCoreImportManagers coreManagersGuard(collection);
  auto loadResult = dream3d::LoadDataStructure(filePath);
  REQUIRE(loadResult.valid());
  REQUIRE(ContainsWarning(loadResult, -89200));

  Int32ArrayType* malformedArrayPtr = nullptr;
  REQUIRE_NOTHROW(malformedArrayPtr = &loadResult.value().getDataRefAs<Int32ArrayType>(k_NonnumericNumericArrayPath));
  REQUIRE(malformedArrayPtr != nullptr);
  CHECK(malformedArrayPtr->getStoreType() == IDataStore::StoreType::Empty);

  Int32ArrayType* siblingArrayPtr = nullptr;
  REQUIRE_NOTHROW(siblingArrayPtr = &loadResult.value().getDataRefAs<Int32ArrayType>(k_NonnumericRecoverySiblingPath));
  REQUIRE(siblingArrayPtr != nullptr);
  CHECK(siblingArrayPtr->getDataStoreRef().getValue(0) == 3);
  CHECK(siblingArrayPtr->getDataStoreRef().getValue(1) == 6);
  CHECK(siblingArrayPtr->getDataStoreRef().getValue(2) == 9);
}

TEST_CASE("Dream3dLoadingApi: public selected load preserves an in-memory recovery warning", "[simplnx][Dream3dLoadingApi][Recovery]")
{
  const auto application = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const auto source = CreateNonnumericSelectionTestDataStructure();
  const auto filePath = WriteTestFile(source, "Dream3dLoadingApiTest_PublicSelectedRecoveryWarning.dream3d");
  ScopedTempFile fileGuard(filePath);
  SetRecoveryPlaceholderComponentShape(filePath);

  auto& collection = application->getIOCollection();
  ScopedCoreImportManagers coreManagersGuard(collection);
  auto loadResult = dream3d::LoadDataStructureArrays(filePath, {k_NonnumericNumericArrayPath, k_NonnumericRecoverySiblingPath});
  REQUIRE(loadResult.valid());
  REQUIRE(ContainsWarning(loadResult, -89200));
  CHECK(loadResult.value().containsData(k_NonnumericGroupPath));
  CHECK(loadResult.value().containsData(k_NonnumericAttrMatPath));

  Int32ArrayType* malformedArrayPtr = nullptr;
  REQUIRE_NOTHROW(malformedArrayPtr = &loadResult.value().getDataRefAs<Int32ArrayType>(k_NonnumericNumericArrayPath));
  REQUIRE(malformedArrayPtr != nullptr);
  CHECK(malformedArrayPtr->getStoreType() == IDataStore::StoreType::Empty);

  Int32ArrayType* siblingArrayPtr = nullptr;
  REQUIRE_NOTHROW(siblingArrayPtr = &loadResult.value().getDataRefAs<Int32ArrayType>(k_NonnumericRecoverySiblingPath));
  REQUIRE(siblingArrayPtr != nullptr);
  CHECK(siblingArrayPtr->getDataStoreRef().getValue(0) == 3);
  CHECK(siblingArrayPtr->getDataStoreRef().getValue(1) == 6);
  CHECK(siblingArrayPtr->getDataStoreRef().getValue(2) == 9);
}

TEST_CASE("Dream3dLoadingApi: public load preserves finalizer and core recovery warnings", "[simplnx][Dream3dLoadingApi][Recovery]")
{
  const auto application = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const auto source = CreateNonnumericSelectionTestDataStructure();
  const auto filePath = WriteTestFile(source, "Dream3dLoadingApiTest_FinalizerAndSweepWarnings.dream3d");
  ScopedTempFile fileGuard(filePath);
  SetRecoveryPlaceholderComponentShape(filePath);

  auto& collection = application->getIOCollection();
  ScopedCoreImportManagers coreManagersGuard(collection);
  ScopedWarningImportFinalizerManager finalizerManagerGuard(collection);
  auto loadResult = dream3d::LoadDataStructure(filePath);
  REQUIRE(loadResult.valid());
  REQUIRE(ContainsWarning(loadResult, -89201));
  REQUIRE(ContainsWarning(loadResult, -89200));
}

TEST_CASE("ImportH5ObjectPathsAction preserves recovery warnings through merging", "[simplnx][Dream3dLoadingApi][Recovery]")
{
  const auto application = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const int mergeCase = GENERATE(0, 1, 2);
  CAPTURE(mergeCase);
  const auto source = CreateNonnumericSelectionTestDataStructure();
  const auto fileName = std::string("Dream3dLoadingApiTest_ActionWarning_") + std::to_string(mergeCase) + ".dream3d";
  const auto filePath = WriteTestFile(source, fileName);
  ScopedTempFile fileGuard(filePath);
  SetRecoveryPlaceholderComponentShape(filePath);
  ScopedCoreImportManagers coreManagersGuard(application->getIOCollection());

  DataStructure destination;
  if(mergeCase == 1)
  {
    REQUIRE(DataGroup::Create(destination, k_NonnumericGroupName) != nullptr);
  }
  const auto originalPaths = destination.getAllDataPaths();
  const auto originalIds = destination.getAllDataObjectIds();
  const auto originalNextId = destination.getNextId();
  const auto originalGroup = destination.getSharedData(k_NonnumericGroupPath);
  const std::vector<DataPath> paths = mergeCase == 2 ? std::vector<DataPath>{k_NonnumericNumericArrayPath} :
                                                       std::vector<DataPath>{k_NonnumericGroupPath, k_NonnumericAttrMatPath, k_NonnumericNumericArrayPath, k_NonnumericRecoverySiblingPath};
  const ImportH5ObjectPathsAction action(filePath, paths);
  const auto result = action.apply(destination, IDataAction::Mode::Execute);
  if(mergeCase != 0)
  {
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == (mergeCase == 1 ? -6203 : -6202));
    // Destination validation rejects these imports before the malformed array is read.
    CHECK_FALSE(ContainsWarning(result, -89200));
    CHECK(destination.getAllDataPaths() == originalPaths);
    CHECK(destination.getAllDataObjectIds() == originalIds);
    CHECK(destination.getNextId() == originalNextId);
    CHECK(destination.getSharedData(k_NonnumericGroupPath) == originalGroup);
  }
  else
  {
    REQUIRE(result.valid());
    REQUIRE(ContainsWarning(result, -89200));
    REQUIRE_NOTHROW(destination.getDataRefAs<Int32ArrayType>(k_NonnumericRecoverySiblingPath));
    const auto& sibling = destination.getDataRefAs<Int32ArrayType>(k_NonnumericRecoverySiblingPath);
    CHECK(sibling.getValue(0) == 3);
    CHECK(sibling.getValue(1) == 6);
    CHECK(sibling.getValue(2) == 9);
    REQUIRE_NOTHROW(destination.getDataRefAs<Int32ArrayType>(k_NonnumericNumericArrayPath));
    CHECK(destination.getDataRefAs<Int32ArrayType>(k_NonnumericNumericArrayPath).getStoreType() == IDataStore::StoreType::Empty);
  }
  unit_test::CheckArraysInheritTupleDims(destination);
}

TEST_CASE("ImportH5ObjectPathsAction avoids excluded materialization", "[simplnx][Dream3dLoadingApi][SelectiveImport]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  auto source = CreateSimpleTestDataStructure();
  const auto filePath = WriteTestFile(source, "Dream3dLoadingApiTest_ActionSelection.dream3d");
  ScopedTempFile fileGuard(filePath);
  auto& collection = Application::GetOrCreateInstance()->getIOCollection();
  const auto originalManager = collection.getManager("HDF5");
  {
    ScopedImportSelectionManager managerGuard(collection);
    GExcludedMaterializations = 0;
    auto fullLoad = dream3d::LoadDataStructure(filePath);
    SIMPLNX_RESULT_REQUIRE_VALID(fullLoad);
    REQUIRE(GExcludedMaterializations.load() > 0);
    GExcludedMaterializations = 0;

    const ImportH5ObjectPathsAction action(filePath, {k_GroupPath, k_SmallAMPath, k_SmallArrayPath});
    DataStructure destination;
    auto importResult = action.apply(destination, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(importResult);
    CHECK(GExcludedMaterializations.load() == 0);
    REQUIRE(destination.containsData(k_SmallArrayPath));
    CHECK_FALSE(destination.containsData(k_LargeArrayPath));
    CHECK_FALSE(destination.containsData(k_LargeAMPath));
    Int32ArrayType* selectedArrayPtr = nullptr;
    REQUIRE_NOTHROW(selectedArrayPtr = &destination.getDataRefAs<Int32ArrayType>(k_SmallArrayPath));
    REQUIRE(selectedArrayPtr != nullptr);
    for(usize valueIndex = 0; valueIndex < k_SmallArraySize; ++valueIndex)
    {
      CHECK(selectedArrayPtr->getDataStoreRef().getValue(valueIndex) == static_cast<int32>(valueIndex * 3));
    }
    unit_test::CheckArraysInheritTupleDims(destination);
  }
  CHECK(collection.getManager("HDF5") == originalManager);
}

TEST_CASE("ImportH5ObjectPathsAction selection semantics", "[simplnx][Dream3dLoadingApi][SelectiveImport]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  auto source = CreateSimpleTestDataStructure();
  const auto filePath = WriteTestFile(source, "Dream3dLoadingApiTest_ActionSelectionSemantics.dream3d");
  ScopedTempFile fileGuard(filePath);
  auto& collection = Application::GetOrCreateInstance()->getIOCollection();
  const auto originalManager = collection.getManager("HDF5");
  {
    ScopedImportSelectionManager managerGuard(collection);
    GExcludedMaterializations = 0;

    SECTION("Preflight")
    {
      const ImportH5ObjectPathsAction action(filePath, {k_GroupPath, k_SmallAMPath, k_SmallArrayPath});
      DataStructure destination;
      auto importResult = action.apply(destination, IDataAction::Mode::Preflight);
      SIMPLNX_RESULT_REQUIRE_VALID(importResult);
      CHECK(GExcludedMaterializations.load() == 0);
      REQUIRE(destination.containsData(k_SmallArrayPath));
      IDataArray* selectedArrayPtr = nullptr;
      REQUIRE_NOTHROW(selectedArrayPtr = &destination.getDataRefAs<IDataArray>(k_SmallArrayPath));
      REQUIRE(selectedArrayPtr != nullptr);
      CHECK(selectedArrayPtr->getStoreType() == IDataStore::StoreType::Empty);
      unit_test::CheckArraysInheritTupleDims(destination);
    }

    SECTION("Group shell")
    {
      const ImportH5ObjectPathsAction action(filePath, {k_GroupPath});
      DataStructure destination;
      auto importResult = action.apply(destination, IDataAction::Mode::Execute);
      SIMPLNX_RESULT_REQUIRE_VALID(importResult);
      CHECK(GExcludedMaterializations.load() == 0);
      REQUIRE(destination.containsData(k_GroupPath));
      CHECK_FALSE(destination.containsData(k_SmallAMPath));
      CHECK_FALSE(destination.containsData(k_LargeAMPath));
      unit_test::CheckArraysInheritTupleDims(destination);
    }

    SECTION("Missing path")
    {
      const DataPath missingPath({"Missing"});
      const ImportH5ObjectPathsAction action(filePath, {k_GroupPath, k_SmallAMPath, k_SmallArrayPath, missingPath});
      DataStructure destination;
      auto importResult = action.apply(destination, IDataAction::Mode::Execute);
      SIMPLNX_RESULT_REQUIRE_VALID(importResult);
      CHECK(GExcludedMaterializations.load() == 0);
      REQUIRE(destination.containsData(k_SmallArrayPath));
      CHECK_FALSE(destination.containsData(missingPath));
      unit_test::CheckArraysInheritTupleDims(destination);
    }

    SECTION("Empty selection")
    {
      const ImportH5ObjectPathsAction action(filePath, {});
      DataStructure destination;
      auto importResult = action.apply(destination, IDataAction::Mode::Execute);
      SIMPLNX_RESULT_REQUIRE_VALID(importResult);
      CHECK(destination.getAllDataPaths().empty());
      CHECK(GExcludedMaterializations.load() == 0);
      unit_test::CheckArraysInheritTupleDims(destination);
    }

    SECTION("Existing target")
    {
      DataStructure destination;
      REQUIRE(DataGroup::Create(destination, k_GroupName) != nullptr);
      const ImportH5ObjectPathsAction action(filePath, {k_GroupPath, k_SmallAMPath, k_SmallArrayPath});
      auto importResult = action.apply(destination, IDataAction::Mode::Execute);
      REQUIRE(importResult.invalid());
      REQUIRE_FALSE(importResult.errors().empty());
      CHECK(importResult.errors()[0].code == -6203);
      unit_test::CheckArraysInheritTupleDims(destination);
    }

    SECTION("Duplicate selection")
    {
      const ImportH5ObjectPathsAction action(filePath, {k_GroupPath, k_GroupPath});
      DataStructure destination;
      auto importResult = action.apply(destination, IDataAction::Mode::Execute);
      REQUIRE(importResult.invalid());
      REQUIRE_FALSE(importResult.errors().empty());
      CHECK(importResult.errors()[0].code == -6203);
      unit_test::CheckArraysInheritTupleDims(destination);
    }

    SECTION("Full selection")
    {
      const ImportH5ObjectPathsAction action(filePath, source.getAllDataPaths());
      DataStructure destination;
      auto importResult = action.apply(destination, IDataAction::Mode::Execute);
      SIMPLNX_RESULT_REQUIRE_VALID(importResult);
      REQUIRE(destination.containsData(k_SmallArrayPath));
      REQUIRE(destination.containsData(k_LargeArrayPath));

      Int32ArrayType* smallArrayPtr = nullptr;
      REQUIRE_NOTHROW(smallArrayPtr = &destination.getDataRefAs<Int32ArrayType>(k_SmallArrayPath));
      REQUIRE(smallArrayPtr != nullptr);
      for(usize valueIndex = 0; valueIndex < k_SmallArraySize; ++valueIndex)
      {
        CHECK(smallArrayPtr->getDataStoreRef().getValue(valueIndex) == static_cast<int32>(valueIndex * 3));
      }

      Float32ArrayType* largeArrayPtr = nullptr;
      REQUIRE_NOTHROW(largeArrayPtr = &destination.getDataRefAs<Float32ArrayType>(k_LargeArrayPath));
      REQUIRE(largeArrayPtr != nullptr);
      for(usize valueIndex = 0; valueIndex < k_LargeArraySize; ++valueIndex)
      {
        CHECK(largeArrayPtr->getDataStoreRef().getValue(valueIndex) == Approx(static_cast<float32>(valueIndex) * 1.5f));
      }
      unit_test::CheckArraysInheritTupleDims(destination);
    }

    SECTION("Parent supplied by destination")
    {
      DataStructure destination;
      auto* destinationGroupPtr = DataGroup::Create(destination, k_GroupName);
      REQUIRE(destinationGroupPtr != nullptr);
      const auto destinationGroupId = destinationGroupPtr->getId();
      const ImportH5ObjectPathsAction action(filePath, {k_SmallAMPath, k_SmallArrayPath});
      auto importResult = action.apply(destination, IDataAction::Mode::Execute);
      SIMPLNX_RESULT_REQUIRE_VALID(importResult);
      CHECK(GExcludedMaterializations.load() == 0);
      REQUIRE(destination.containsData(k_SmallAMPath));
      REQUIRE(destination.containsData(k_SmallArrayPath));
      CHECK_FALSE(destination.containsData(k_LargeAMPath));
      CHECK(destination.getAllDataPaths().size() == 3);
      DataGroup* retainedGroupPtr = nullptr;
      REQUIRE_NOTHROW(retainedGroupPtr = &destination.getDataRefAs<DataGroup>(k_GroupPath));
      REQUIRE(retainedGroupPtr != nullptr);
      CHECK(retainedGroupPtr->getId() == destinationGroupId);
      unit_test::CheckArraysInheritTupleDims(destination);
    }
  }
  CHECK(collection.getManager("HDF5") == originalManager);
}

TEST_CASE("Dream3dLoadingApi: reject unresolved tuple shapes before writing", "[simplnx][Dream3dLoadingApi][TupleShape]")
{
  const bool writePipeline = GENERATE(false, true);
  DataStructure source;
  const auto* groupPtr = DataGroup::Create(source, k_GroupName);
  REQUIRE(groupPtr != nullptr);
  REQUIRE(AttributeMatrix::Create(source, k_SmallAttrMatName, TupleShapeType::ExecutionDependent(), groupPtr->getId()) != nullptr);

  ScopedTempFile file{GetTestOutputDir() / "Dream3dLoadingApiTest_Pending.dream3d"};
  SECTION("A path-based writer preserves the existing file")
  {
    DataStructure original;
    REQUIRE(AttributeMatrix::Create(original, "Empty", TupleShapeType({2, 0})) != nullptr);
    const auto saved = dream3d::WriteFile(file.path, original);
    SIMPLNX_RESULT_REQUIRE_VALID(saved);

    const auto rejected = writePipeline ? dream3d::WriteFile(file.path, source) : hdf5::DataStructureWriter::WriteFile(source, file.path);
    CheckUnresolvedShape(rejected, k_SmallAMPath);

    const auto loaded = dream3d::LoadDataStructure(file.path);
    SIMPLNX_RESULT_REQUIRE_VALID(loaded);
    const auto* emptyPtr = loaded.value().getDataAs<AttributeMatrix>(DataPath({"Empty"}));
    REQUIRE(emptyPtr != nullptr);
    CHECK(emptyPtr->getShape().compareShape(TupleShapeType({2, 0})) == ShapeComparison::Equal);
  }

  SECTION("A caller-owned file receives no groups or version attribute")
  {
    auto writer = hdf5::H5FileIO::WriteFile(file.path);
    REQUIRE(writer.isValid());
    const auto rejected = writePipeline ? dream3d::WriteFile(writer, {}, source) : hdf5::DataStructureWriter::WriteFile(source, writer);
    CheckUnresolvedShape(rejected, k_SmallAMPath);
    CHECK(writer.getNumChildren() == 0);
    CHECK_FALSE(writer.hasAttribute("FileVersion"));
  }
}

TEST_CASE("Dream3dLoadingApi: validate only the tuple shapes being persisted", "[simplnx][Dream3dLoadingApi][TupleShape]")
{
  DataStructure source;
  const DataPath path({"Names"});
  const CreateStringArrayAction names(TupleShapeType::ExecutionDependent(), path, "sample");
  const auto created = names.apply(source, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const auto ids = source.getAllDataObjectIds();
  const auto check = source.validateResolvedTupleShapes(ids);
  CheckUnresolvedShape(check, path);

  SECTION("Full recovery and XDMF exports reject unresolved arrays before file creation")
  {
    ScopedTempFile recovery{GetTestOutputDir() / "Dream3dLoadingApiTest_RecoveryPending.dream3d"};
    const auto rejected = dream3d::WriteRecoveryFile(recovery.path, source);
    CheckUnresolvedShape(rejected, path);
    CHECK_FALSE(fs::exists(recovery.path));
    ScopedTempFile xdmf{GetTestOutputDir() / "Dream3dLoadingApiTest_Pending.xdmf"};
    const auto sidecar = dream3d::WriteXdmf(xdmf.path, source, recovery.path.string());
    CheckUnresolvedShape(sidecar, path);
    CHECK_FALSE(fs::exists(xdmf.path));
  }

  SECTION("Direct object writes do not access pending values")
  {
    ScopedTempFile file{GetTestOutputDir() / "Dream3dLoadingApiTest_ObjectPending.dream3d"};
    auto destination = hdf5::H5FileIO::WriteFile(file.path);
    REQUIRE(destination.isValid());
    hdf5::DataStructureWriter writer;
    const auto rejected = writer.writeDataObject(&source.getDataRef(path), destination);
    CheckUnresolvedShape(rejected, path);
    CHECK(destination.getNumChildren() == 0);
  }

  SECTION("Only the subtree selected for append must be resolved")
  {
    ScopedTempFile file{WriteTestFile({}, "Dream3dLoadingApiTest_AppendPending.dream3d")};
    REQUIRE(DataGroup::Create(source, k_GroupName) != nullptr);
    const auto appendGroup = dream3d::AppendFile(file.path, source, k_GroupPath);
    SIMPLNX_RESULT_REQUIRE_VALID(appendGroup);
    const auto rejected = dream3d::AppendFile(file.path, source, path);
    CheckUnresolvedShape(rejected, path);

    auto& strings = source.getDataRefAs<StringArray>(path);
    const auto resized = strings.resizeTuples({1});
    SIMPLNX_RESULT_REQUIRE_VALID(resized);
    const auto appendArray = dream3d::AppendFile(file.path, source, path);
    SIMPLNX_RESULT_REQUIRE_VALID(appendArray);
    const auto loaded = dream3d::LoadDataStructure(file.path);
    SIMPLNX_RESULT_REQUIRE_VALID(loaded);
    CHECK(loaded.value().containsData(k_GroupPath));
    const auto& restored = loaded.value().getDataRefAs<StringArray>(path);
    REQUIRE(restored.getTupleShape().compareShape(TupleShapeType({1})) == ShapeComparison::Equal);
    CHECK(restored.at(0) == "sample");
  }

  SECTION("An object kept alive outside the hierarchy is no longer an output")
  {
    const auto retained = source.getSharedData(path);
    REQUIRE(source.removeData(path));
    REQUIRE(retained != nullptr);
    const auto removed = source.validateResolvedTupleShapes(ids);
    SIMPLNX_RESULT_REQUIRE_VALID(removed);
  }
}

TEST_CASE("Dream3dLoadingApi: Recovery file with user data path redirect")
{
  // RAII guards ensure cleanup even when a REQUIRE throws on failure.
  ScopedTempFile filePathGuard{GetTestOutputDir() / "Dream3dLoadingApiTest_RecoveryRedirect.dream3d"};
  const fs::path& filePath = filePathGuard.path;
  const fs::path userDataPath = GetTestOutputDir() / "my_user_output.dream3d";

  // Write the minimal redirect variant — dataStructure/pipeline ignored.
  DataStructure emptyDs;
  Result<> writeResult = dream3d::WriteRecoveryFile(filePath, emptyDs, {}, userDataPath);
  REQUIRE(writeResult.valid());

  // File exists and is small (minimal variant is kilobytes, full variant is
  // MB-GB with real data). The sanity check is "< 64 KB" to catch a
  // regression where WriteRecoveryFile silently falls through to the full
  // path despite userDataFilePath being set.
  REQUIRE(fs::exists(filePath));
  REQUIRE(fs::file_size(filePath) < 64ULL * 1024);

  // Read back: attribute should contain the ABSOLUTE form of userDataPath.
  auto readResult = dream3d::ReadUserDataFilePathAttribute(filePath);
  REQUIRE(readResult.valid());
  REQUIRE(unit_test::RequireValue(readResult.value()) == fs::absolute(userDataPath));

  // A standard recovery file (no redirect) should return nullopt.
  ScopedTempFile standardFilePathGuard{GetTestOutputDir() / "Dream3dLoadingApiTest_RecoveryStandard.dream3d"};
  const fs::path& standardFilePath = standardFilePathGuard.path;
  DataStructure simpleDs = CreateSimpleTestDataStructure();
  REQUIRE(dream3d::WriteRecoveryFile(standardFilePath, simpleDs).valid());

  auto readStandard = dream3d::ReadUserDataFilePathAttribute(standardFilePath);
  REQUIRE(readStandard.valid());
  REQUIRE_FALSE(readStandard.value().has_value());
}

TEST_CASE("Dream3dLoadingApi: Recovery file with all in-core data")
{
  DataStructure srcDs = CreateSimpleTestDataStructure();
  fs::path filePath = GetTestOutputDir() / "Dream3dLoadingApiTest_Recovery.dream3d";

  // WriteRecoveryFile writes in-core stores' full data inline (only OOC stores
  // are written as lightweight placeholders pointing at their backing files).
  // This DataStructure is entirely in-core, so all array data is stored inline
  // in the recovery file.
  Result<> writeResult = dream3d::WriteRecoveryFile(filePath, srcDs);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  REQUIRE(fs::exists(filePath));

  Result<DataStructure> result = dream3d::LoadDataStructure(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  const DataStructure& dataStructure = result.value();

  const auto& smallPath = k_SmallArrayPath;

  // Verify data integrity through the recovery round-trip
  const auto& smallStore = dataStructure.getDataRefAs<Int32ArrayType>(smallPath).getDataStoreRef();
  for(usize i = 0; i < k_SmallArraySize; ++i)
  {
    CHECK(smallStore[i] == static_cast<int32>(i * 3));
  }
}

TEST_CASE("Dream3dLoadingApi: legacy StringArray rejects Attribute Matrix count mismatch with preflight", "[simplnx][Dream3dLoadingApi][LegacyStringArray]")
{
  unit_test::LoadPlugins();
  ScopedTempFile fileGuard{CreateLegacyStringCountFile("LegacyStringCount_Preflight.dream3d", {"alpha", "beta", "gamma"})};
  auto loaded = dream3d::LoadDataStructure(fileGuard.path);
  if(loaded.valid())
  {
    auto* arrayPtr = loaded.value().getDataAs<StringArray>(DataPath({"StringContainer", "StringAM", "Strings"}));
    REQUIRE(arrayPtr != nullptr);
    INFO("Import incorrectly succeeded with " << RequireTupleCount(arrayPtr->getNumberOfTuples()) << " string tuples in a 2-tuple Attribute Matrix");
    FAIL("Expected legacy string count mismatch error -4210430");
  }
  SIMPLNX_RESULT_REQUIRE_INVALID(loaded);
  REQUIRE(loaded.errors().front().code == -4210430);
  REQUIRE(loaded.errors().front().message ==
          "Cannot import legacy string array 'Strings'. The file has 3 strings, but the Attribute Matrix has 2 tuples. Correct the file so the string count equals the Attribute Matrix tuple count.");
}

TEST_CASE("Dream3dLoadingApi: legacy StringArray rejects Attribute Matrix count mismatch without preflight", "[simplnx][Dream3dLoadingApi][LegacyStringArray]")
{
  unit_test::LoadPlugins();
  ScopedTempFile fileGuard{CreateLegacyStringCountFile("LegacyStringCount_NoPreflight.dream3d", {"alpha", "beta", "gamma"})};
  auto loaded = dream3d::ImportDataStructureFromFile(fileGuard.path, false);
  if(loaded.valid())
  {
    INFO("Import incorrectly succeeded; array present: " << loaded.value().containsData(DataPath({"StringContainer", "StringAM", "Strings"})));
    FAIL("Expected legacy string count mismatch error -4210430");
  }
  SIMPLNX_RESULT_REQUIRE_INVALID(loaded);
  REQUIRE(loaded.errors().front().code == -4210430);
  REQUIRE(loaded.errors().front().message ==
          "Cannot import legacy string array 'Strings'. The file has 3 strings, but the Attribute Matrix has 2 tuples. Correct the file so the string count equals the Attribute Matrix tuple count.");
}

TEST_CASE("Dream3dLoadingApi: legacy StringArray matching Attribute Matrix count loads in both modes", "[simplnx][Dream3dLoadingApi][LegacyStringArray]")
{
  unit_test::LoadPlugins();
  ScopedTempFile fileGuard{CreateLegacyStringCountFile("LegacyStringCount_Matching.dream3d", {"alpha", "beta"})};
  const bool preflight = GENERATE(true, false);
  auto loaded = preflight ? dream3d::LoadDataStructure(fileGuard.path) : dream3d::ImportDataStructureFromFile(fileGuard.path, false);
  SIMPLNX_RESULT_REQUIRE_VALID(loaded);
  auto* arrayPtr = loaded.value().getDataAs<StringArray>(DataPath({"StringContainer", "StringAM", "Strings"}));
  REQUIRE(arrayPtr != nullptr);
  REQUIRE(RequireTupleCount(arrayPtr->getNumberOfTuples()) == 2);
  REQUIRE(arrayPtr->getTupleShape().copyDimensions() == ShapeType{2});
  REQUIRE(arrayPtr->values() == std::vector<std::string>{"alpha", "beta"});
  unit_test::CheckArraysInheritTupleDims(loaded.value());
}

TEST_CASE("Dream3dLoadingApi: legacy StringArray under a DataGroup retains string-count reshape", "[simplnx][Dream3dLoadingApi][LegacyStringArray]")
{
  unit_test::LoadPlugins();
  ScopedTempFile fileGuard{CreateLegacyStringCountFile("LegacyStringCount_DataGroup.dream3d", {"alpha", "beta", "gamma"})};
  DataStructure dataStructure;
  auto* containerPtr = DataGroup::Create(dataStructure, "StringContainer");
  REQUIRE(containerPtr != nullptr);
  auto* groupPtr = DataGroup::Create(dataStructure, "StringAM", containerPtr->getId());
  REQUIRE(groupPtr != nullptr);
  REQUIRE(StringArray::CreateWithStore(dataStructure, "Strings", std::make_shared<EmptyStringStore>(ShapeType{2}), std::nullopt, groupPtr->getId()) != nullptr);
  auto reader = hdf5::H5FileIO::ReadFile(fileGuard.path);
  REQUIRE(reader.isValid());
  const DataPath path({"StringContainer", "StringAM", "Strings"});
  auto result = dream3d::detail::MaterializeImportedPaths(dataStructure, reader, {path});
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  auto* arrayPtr = dataStructure.getDataAs<StringArray>(path);
  REQUIRE(arrayPtr != nullptr);
  REQUIRE(arrayPtr->getTupleShape().copyDimensions() == ShapeType{3});
  REQUIRE(arrayPtr->values() == std::vector<std::string>{"alpha", "beta", "gamma"});
}
