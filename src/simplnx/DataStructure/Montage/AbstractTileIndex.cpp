#include "AbstractTileIndex.hpp"

using namespace nx::core;

AbstractTileIndex::AbstractTileIndex()

    = default;

AbstractTileIndex::AbstractTileIndex(const AbstractMontage* montage)
: m_Montage(montage)
{
}

AbstractTileIndex::AbstractTileIndex(const AbstractTileIndex& other) = default;

AbstractTileIndex::AbstractTileIndex(AbstractTileIndex&& other) noexcept
: m_Montage(other.m_Montage)
{
}

AbstractTileIndex::~AbstractTileIndex() = default;

const AbstractMontage* AbstractTileIndex::getMontage() const
{
  return m_Montage;
}

bool AbstractTileIndex::isValid() const
{
  return getMontage() != nullptr;
}
