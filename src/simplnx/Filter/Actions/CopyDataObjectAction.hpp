#pragma once

#include "simplnx/Filter/Output.hpp"
#include "simplnx/simplnx_export.hpp"

namespace nx::core
{
/**
 * @brief Copies a data object and its descendants.
 */
class SIMPLNX_EXPORT CopyDataObjectAction : public IDataCreationAction
{
public:
  CopyDataObjectAction() = delete;

  /**
   * @brief Constructs a CopyDataObjectAction.
   * @param path The path to the source DataObject to copy
   * @param newPath The path where the copied DataObject will be created
   * @param allCreatedPaths All DataPaths that will be created by this action
   */
  CopyDataObjectAction(DataPath path, const DataPath& newPath, const std::vector<DataPath>& allCreatedPaths);

  ~CopyDataObjectAction() noexcept override;

  CopyDataObjectAction(const CopyDataObjectAction&) = delete;
  CopyDataObjectAction(CopyDataObjectAction&&) noexcept = delete;
  CopyDataObjectAction& operator=(const CopyDataObjectAction&) = delete;
  CopyDataObjectAction& operator=(CopyDataObjectAction&&) noexcept = delete;

  /**
   * @brief Creates array placeholders during preflight and independent copies of the values during execution.
   * Returns any warnings/errors. On error, DataStructure is not guaranteed to be consistent.
   * @param dataStructure The DataStructure to modify
   * @param mode The mode (Preflight or Execute)
   * @return Result<> Result with any errors or warnings
   */
  Result<> apply(DataStructure& dataStructure, Mode mode) const override;

  /**
   * @brief Returns a copy of the action.
   * @return UniquePointer A unique pointer to the cloned action
   */
  UniquePointerType clone() const override;

  /**
   * @brief Returns the path of the DataObject to be copied.
   * @return const DataPath&
   */
  const DataPath& path() const;

  /**
   * @brief Returns the new DataPath of the DataObject to be created.
   * @return const DataPath&
   */
  const DataPath& newPath() const;

  /**
   * @brief Returns all of the DataPaths to be created.
   * @return std::vector<DataPath>
   */
  std::vector<DataPath> getAllCreatedPaths() const override;

private:
  DataPath m_Path;
  DataPath m_NewPath;
  std::vector<DataPath> m_AllCreatedPaths;
};
} // namespace nx::core
