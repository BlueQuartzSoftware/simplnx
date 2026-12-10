#include "DataRemovedMessage.hpp"

#include <utility>

using namespace nx::core;

DataRemovedMessage::DataRemovedMessage(const DataStructure* dataStructure, DataObject::IdType identifier, std::string name)
: AbstractDataStructureMessage(dataStructure)
, m_Name(std::move(name))
, m_Id(identifier)
{
}

DataRemovedMessage::DataRemovedMessage(const DataRemovedMessage& other) = default;

DataRemovedMessage::DataRemovedMessage(DataRemovedMessage&& other) noexcept = default;

DataRemovedMessage::~DataRemovedMessage() = default;

AbstractDataStructureMessage::MessageType DataRemovedMessage::getMsgType() const
{
  return k_MsgType;
}

DataObject::IdType DataRemovedMessage::getId() const
{
  return m_Id;
}

std::string DataRemovedMessage::getName() const
{
  return m_Name;
}
