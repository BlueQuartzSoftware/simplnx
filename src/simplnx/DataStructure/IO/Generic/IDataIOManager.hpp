#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/DataStructure/IListStore.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataFactory.hpp"
#include "simplnx/DataStructure/IO/Generic/IExternalSort.hpp"
#include "simplnx/DataStructure/IO/Generic/ITemporaryRecordStore.hpp"
#include "simplnx/DataStructure/IO/Generic/WrittenObjectPaths.hpp"
#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Types.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace nx::core::hdf5
{
class DataStructureWriter;
class H5FileIO;
class H5ContainerIO;
} // namespace nx::core::hdf5

namespace nx::core
{
class AbstractStringStore;
class DataStructure;
class IDataFactory;
struct FileIdentity;

/**
 * @brief Selects the initial physical-storage policy for a new DataStore.
 *
 * DeferredZeroFill preserves logical zero reads. A storage provider can defer
 * physical zero writes until a caller overwrites a chunk.
 */
enum class DataStoreInitializationMode : uint8
{
  Default,
  DeferredZeroFill
};

/**
 * @class IDataIOManager
 * @brief Defines factories and lifecycle hooks for one storage format.
 *
 * DataIOCollection holds managers by format name. Each manager retains shared DataObject factories and owning store-creation callbacks.
 * Derived managers register factories during application setup.
 *
 * Registration and lifecycle changes are not synchronized with factory lookup. Complete manager configuration before concurrent store creation or import.
 * The collection shares this manager by pointer, so it is neither copied nor moved.
 */
class SIMPLNX_EXPORT IDataIOManager
{
public:
  /**
   * @brief Names a DataObject factory identifier.
   */
  using FactoryIdType = std::string;

  /**
   * @brief Shares ownership of a registered DataObject factory.
   */
  using FactoryPtrType = std::shared_ptr<IDataFactory>;

  /**
   * @brief Maps factory identifiers to shared factories.
   */
  using FactoryCollectionType = std::map<FactoryIdType, FactoryPtrType>;

  /**
   * @brief Names a callback that creates a writable numeric store.
   *
   * The callback takes the numeric type, shapes, optional chunk-shape hint, and initialization policy.
   * The callback transfers store ownership to its caller.
   */
  using DataStoreCreateFncType = std::function<std::unique_ptr<IDataStore>(DataType, const ShapeType&, const ShapeType&, const std::optional<ShapeType>&, DataStoreInitializationMode)>;

  /**
   * @brief Names a callback that creates a writable NeighborList store.
   *
   * The callback transfers ownership to its caller.
   */
  using ListStoreCreateFncType = std::function<std::unique_ptr<IListStore>(DataType, const ShapeType&)>;

  /**
   * @brief Names a callback that creates a StringArray backing store.
   *
   * The callback transfers ownership to its caller.
   */
  using StringStoreCreateFncType = std::function<std::unique_ptr<AbstractStringStore>(const ShapeType& tupleShape)>;

  /**
   * @brief Maps format names to numeric-store factories.
   */
  using DataStoreCreationMapType = std::map<std::string, DataStoreCreateFncType>;

  /**
   * @brief Maps format names to NeighborList-store factories.
   */
  using ListStoreCreationMapType = std::map<std::string, ListStoreCreateFncType>;

  /**
   * @brief Maps format names to StringArray-store factories.
   */
  using StringStoreCreationMapType = std::map<std::string, StringStoreCreateFncType>;

  IDataIOManager(const IDataIOManager&) = delete;
  IDataIOManager& operator=(const IDataIOManager&) = delete;
  IDataIOManager(IDataIOManager&&) = delete;
  IDataIOManager& operator=(IDataIOManager&&) = delete;

  /**
   * @brief Destroys the I/O manager.
   */
  virtual ~IDataIOManager() noexcept;

  /**
   * @brief Returns the manager's format identifier.
   * @return Identifier used by DataIOCollection registration and factory lookup.
   *
   * The built-in CoreDataIOManager owns the reserved in-memory identifier.
   */
  virtual std::string formatName() const = 0;

  /**
   * @brief Returns a snapshot of registered DataObject factories.
   * @return Factory map that shares ownership with this manager.
   */
  FactoryCollectionType getFactories() const;

  /**
   * @brief Returns a factory for one DataObject type.
   * @param typeName DataObject factory identifier.
   * @return Shared factory, or null when typeName is not registered.
   */
  FactoryPtrType getFactory(const FactoryIdType& typeName) const;

  /**
   * @brief Returns a registered factory cast to a selected type.
   * @tparam T Expected IDataFactory subclass.
   * @param typeName DataObject factory identifier.
   * @return Shared factory cast to T, or null when the factory is absent or incompatible.
   */
  template <typename T>
  std::shared_ptr<T> getFactoryAs(const FactoryIdType& typeName) const
  {
    return std::dynamic_pointer_cast<T>(getFactory(typeName));
  }

  /**
   * @brief Default-constructs and registers a DataObject factory.
   * @tparam T Default-constructible IDataFactory subclass.
   *
   * A factory with the same type name is replaced.
   */
  template <typename T>
  void addFactory()
  {
    auto sharedIO = std::make_shared<T>();
    const auto key = sharedIO->getTypeName();
    m_FactoryCollection[key] = sharedIO;
  }

  /**
   * @brief Returns a snapshot of numeric-store factories.
   * @return Factory map that copies callback ownership.
   */
  DataStoreCreationMapType getDataStoreCreationFunctions();

  bool hasDataStoreCreationFnc(const std::string& type) const;

  /**
   * @brief Returns a numeric-store creation callback.
   * @param type Format identifier to look up.
   * @return Registered callback for type.
   * @throws std::out_of_range if type is not registered.
   */
  DataStoreCreateFncType dataStoreCreationFnc(const std::string& type) const;

  bool hasListStoreCreationFnc(const std::string& type) const;

  /**
   * @brief Returns a NeighborList-store creation callback.
   * @param type Format identifier to look up.
   * @return Registered callback for type.
   * @throws std::out_of_range if type is not registered.
   */
  ListStoreCreateFncType listStoreCreationFnc(const std::string& type) const;

  bool hasStringStoreCreationFnc(const std::string& type) const;

  /**
   * @brief Returns a StringArray-store creation callback.
   * @param type Format identifier to look up.
   * @return Registered callback, or an empty callback when type is not registered.
   */
  StringStoreCreateFncType stringStoreCreationFnc(const std::string& type) const;

  /**
   * @brief Prepare readers of the identified file for replacement. An error stops the save.
   * Keep any locks until onReplacementEnd(), which also runs if this method fails.
   * The path is absolute. On volumes without stable IDs, match readers by canonical path.
   *
   * This runs on the thread that commits the save. A manager that must keep the file, for example a recovery file
   * that its own readers still read, refuses by returning an error; the save then leaves the file unchanged.
   * @pre No replacement hook may start another atomic commit.
   */
  virtual Result<> onReplacementBegin(const std::filesystem::path& /*path*/, const FileIdentity& /*target*/)
  {
    return {};
  }

  /**
   * @brief Release readers after a replacement attempt. The flag reports whether the rename succeeded.
   *
   * After a failed rename the old file is unchanged, but this method cannot report an error. A reader that was closed
   * in onReplacementBegin() reopens the file when it next reads, compares the identity of the file it opened with the
   * target, and reports a stale-file error on a mismatch.
   */
  virtual void onReplacementEnd(bool /*renamed*/) noexcept
  {
  }

  /**
   * @brief Update readers of the previous file to use the written objects in the verified file.
   * Only update held readers whose recorded identity and contents match the target.
   * All arguments are borrowed until return. Report each object that could not be updated as a warning.
   *
   * The caller identifies the installed file by path and closes it again before this call, so another program could
   * replace it in between. Compare the identity of the handle you open for reading with finalIdentity, using
   * FileIdentity::FromHdf5() and FileIdentity::sameFileAndContents(), before you read any layout or dataset from it.
   * On a mismatch, leave the readers detached and report a warning.
   *
   * paths lists the importable objects of a normal DREAM3D save. Find a NeighborList's counts dataset through the
   * list dataset's "Linked NumNeighbors Dataset" attribute, as the importer does: a DREAM3D 6 file or a copied list
   * can share one counts dataset with another object. Compare those counts with the counts the reader holds, and on
   * a mismatch leave the reader detached and report a warning. Recovery files are never reattached, because their
   * out-of-core datasets are placeholders.
   *
   * An exception from this method is reported as warning -93815, and the save goes on.
   */
  virtual WarningCollectionType onReattach(const DataStructure& /*data*/, const WrittenObjectPathsType& /*paths*/, const std::filesystem::path& /*file*/, const FileIdentity& /*target*/,
                                           const FileIdentity& /*finalIdentity*/)
  {
    return {};
  }

  /**
   * @brief Reports whether this manager finalizes deferred DREAM3D imports.
   * @return True when onImportFinalize() replaces placeholder stores.
   *
   * The base returns false. Import configuration must provide at most one
   * finalizing manager.
   */
  virtual bool finalizesImport() const
  {
    return false;
  }

  /**
   * @brief Replaces this manager's placeholder stores after a deferred import.
   * @param dataStructure DataStructure that owns imported placeholders and resolver policy.
   * @param paths Selected top-level imported paths. The manager can walk their descendants.
   * @param fileReader Source DREAM3D reader borrowed for this call.
   * @return Valid result, warnings, or an import-finalization error.
   *
   * The manager must leave placeholders that it does not own. The core import
   * sweep eagerly loads those remaining placeholders in memory. The manager must
   * not retain fileReader after this call.
   */
  virtual Result<> onImportFinalize([[maybe_unused]] DataStructure& dataStructure, [[maybe_unused]] const std::vector<DataPath>& paths, [[maybe_unused]] const hdf5::H5FileIO& fileReader)
  {
    return {};
  }

  /**
   * @brief Optionally writes a recovery representation for one DataObject.
   * @param writer Active DREAM3D writer borrowed for this call.
   * @param dataObject DataObject to write.
   * @param parentGroup Destination file or group, borrowed for this call.
   * @return Write result when handled, or std::nullopt to use normal serialization.
   */
  virtual std::optional<Result<>> onRecoveryWrite([[maybe_unused]] hdf5::DataStructureWriter& writer, [[maybe_unused]] const DataObject* dataObject, [[maybe_unused]] hdf5::H5ContainerIO& parentGroup)
  {
    return std::nullopt;
  }

  /**
   * @brief Finalizes this manager's stores after pipeline execution.
   * @param dataStructure DataStructure that owns the stores.
   *
   * @return Warnings or a failure preparing stores for reading. The default succeeds without changing any stores.
   *
   * A retry can revisit stores that already succeeded. Preserve those results and report any
   * unrecoverable write failure on every attempt.
   */
  [[nodiscard]] virtual Result<> onFinalizeStores([[maybe_unused]] DataStructure& dataStructure)
  {
    return {};
  }

  /**
   * @brief Sets the working-file base directory.
   * @param path Directory for manager-specific session files.
   *
   * The base implementation is a no-op.
   */
  virtual void setBaseDirectory([[maybe_unused]] const std::filesystem::path& path)
  {
  }

  /**
   * @brief Flushes manager state before temporary-file cleanup.
   *
   * The base implementation is a no-op.
   */
  virtual void shutdownManager()
  {
  }

  /**
   * @brief Reports whether this manager provides bounded external sorting.
   * @return True when createExternalSort() can create a sorter.
   */
  virtual bool supportsExternalSort() const
  {
    return false;
  }

  /**
   * @brief Creates an owned bounded external sorter.
   * @param config Sort configuration.
   * @return Owned sorter or an unsupported-capability error.
   */
  virtual Result<std::unique_ptr<IExternalSort>> createExternalSort([[maybe_unused]] const ExternalSortConfig& config) const
  {
    return MakeErrorResult<std::unique_ptr<IExternalSort>>(-6012, "This I/O manager does not provide external sorting");
  }

  /**
   * @brief Reports whether this manager provides temporary fixed-record storage.
   * @return True when createTemporaryRecordStore() can create a store.
   */
  virtual bool supportsTemporaryRecordStore() const
  {
    return false;
  }

  /**
   * @brief Creates owned temporary fixed-record storage.
   * @param config Record-store configuration.
   * @return Owned record store or an unsupported-capability error.
   */
  virtual Result<std::unique_ptr<ITemporaryRecordStore>> createTemporaryRecordStore([[maybe_unused]] const TemporaryRecordStoreConfig& config) const
  {
    return MakeErrorResult<std::unique_ptr<ITemporaryRecordStore>>(-6014, "This I/O manager does not provide temporary record storage");
  }

protected:
  /**
   * @brief Creates an empty I/O manager.
   */
  IDataIOManager();

  /**
   * @brief Registers a numeric-store creation callback.
   * @param type Format identifier to register.
   * @param creationFnc Callback that replaces any existing callback for type.
   */
  void addDataStoreCreationFnc(const std::string& type, DataStoreCreateFncType creationFnc);

  /**
   * @brief Registers a NeighborList-store creation callback.
   * @param type Format identifier to register.
   * @param creationFnc Callback that replaces any existing callback for type.
   */
  void addListStoreCreationFnc(const std::string& type, ListStoreCreateFncType creationFnc);

  /**
   * @brief Registers a StringArray-store creation callback.
   * @param type Format identifier to register.
   * @param creationFnc Callback that replaces any existing callback for type.
   */
  void addStringStoreCreationFnc(const std::string& type, StringStoreCreateFncType creationFnc);

private:
  FactoryCollectionType m_FactoryCollection;
  DataStoreCreationMapType m_DataStoreCreationMap;
  ListStoreCreationMapType m_ListStoreCreationMap;
  StringStoreCreationMapType m_StringStoreCreationMap;
};
} // namespace nx::core
