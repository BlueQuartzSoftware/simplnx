#include "DataRenamedMessage.hpp"

#include <utility>

#include "simplnx/DataStructure/DataStructure.hpp"

using namespace nx::core;

DataRenamedMessage::DataRenamedMessage(const DataStructure* dataStructure, DataObject::IdType identifier, std::string oldName, std::string newName)
: AbstractDataStructureMessage(dataStructure)
, m_Id(identifier)
, m_OldName(std::move(oldName))
, m_NewName(std::move(newName))
{
}

DataRenamedMessage::DataRenamedMessage(const DataRenamedMessage& other) = default;

DataRenamedMessage::DataRenamedMessage(DataRenamedMessage&& other) noexcept = default;

DataRenamedMessage::~DataRenamedMessage() = default;

AbstractDataStructureMessage::MessageType DataRenamedMessage::getMsgType() const
{
  return k_MsgType;
}

DataObject::IdType DataRenamedMessage::getDataId() const
{
  return m_Id;
}

const DataObject* DataRenamedMessage::getData() const
{
  return getDataStructure()->getData(m_Id);
}

std::string DataRenamedMessage::getPreviousName() const
{
  return m_OldName;
}

std::string DataRenamedMessage::getNewName() const
{
  return m_NewName;
}
