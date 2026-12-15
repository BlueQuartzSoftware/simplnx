#pragma once

#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Messaging/AbstractDataStructureMessage.hpp"
#include "simplnx/simplnx_export.hpp"

namespace nx::core
{
/**
 * @class DataRenamedMessage
 * @brief The DataRenamedMessage class is a DataStructure message class used
 * to signal that a DataObject's name was changed. The message includes the
 * target DataObject's ID, the previous name, and the name it was changed to.
 */
class SIMPLNX_EXPORT DataRenamedMessage : public AbstractDataStructureMessage
{
public:
  static const MessageType k_MsgType = 3;

  /**
   * @brief Constructs a DataRenamedMessage specifying which DataObject was
   * renamed, its old name, and new name.
   * @param dataStructure
   * @param dataId
   * @param oldName
   * @param newName
   */
  DataRenamedMessage(const DataStructure* dataStructure, DataObject::IdType dataId, std::string oldName, std::string newName);

  ~DataRenamedMessage() override;

  /**
   * @brief Creates a copy of the target DataRenamedMessage.
   * @param other
   */
  DataRenamedMessage(const DataRenamedMessage& other);

  /**
   * @brief Creates a new DataRenamedMessage and moves values from the target.
   * @param other
   */
  DataRenamedMessage(DataRenamedMessage&& other) noexcept;

  DataRenamedMessage& operator=(const DataRenamedMessage&) = delete;
  DataRenamedMessage& operator=(DataRenamedMessage&&) noexcept = delete;

  /**
   * @brief Returns the AbstractDataStructureMessage type.
   * @return MessageType
   */
  MessageType getMsgType() const override;

  /**
   * @brief Returns the renamed object's ID.
   * @return IdType
   */
  DataObject::IdType getDataId() const;

  /**
   * @brief Returns a const pointer to the renamed DataObject.
   * @return DataObject*
   */
  const DataObject* getData() const;

  /**
   * @brief Returns the DataObject's previous name.
   * @return std::string
   */
  std::string getPreviousName() const;

  /**
   * @brief Returns the DataObject's new name.
   * @return std::string
   */
  std::string getNewName() const;

private:
  DataObject::IdType m_Id;
  std::string m_OldName;
  std::string m_NewName;
};
} // namespace nx::core
