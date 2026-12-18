#pragma once

#include "simplnx/Filter/Output.hpp"
#include "simplnx/simplnx_export.hpp"

namespace nx::core
{
/**
 * @brief Creates a StringArray in a DataStructure.
 */
class SIMPLNX_EXPORT CreateStringArrayAction : public IDataCreationAction
{
public:
  CreateStringArrayAction() = delete;

  /**
   * @brief Constructs a CreateStringArrayAction.
   * @param tDims The tuple dimensions
   * @param path The path where the StringArray will be created
   * @param initializeValue The initial value for all strings
   */
  CreateStringArrayAction(const std::vector<usize>& tDims, const DataPath& path, std::string initializeValue = "");

  ~CreateStringArrayAction() noexcept override;

  CreateStringArrayAction(const CreateStringArrayAction&) = delete;
  CreateStringArrayAction(CreateStringArrayAction&&) noexcept = delete;
  CreateStringArrayAction& operator=(const CreateStringArrayAction&) = delete;
  CreateStringArrayAction& operator=(CreateStringArrayAction&&) noexcept = delete;

  /**
   * @brief Creates a placeholder with the requested tuple shape during preflight.
   * Execution initializes every tuple with the supplied string.
   * On error, the DataStructure is not guaranteed to be consistent.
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
   * @brief Returns the tuple dimensions of the StringArray to be created.
   * @return const std::vector<usize>&
   */
  const std::vector<usize>& dims() const;

  /**
   * @brief Returns the path of the StringArray to be created.
   * @return const DataPath&
   */
  DataPath path() const;

  /**
   * @brief Returns all of the DataPaths to be created.
   * @return std::vector<DataPath>
   */
  std::vector<DataPath> getAllCreatedPaths() const override;

private:
  std::vector<usize> m_Dims;
  std::string m_InitializeValue;
};
} // namespace nx::core
