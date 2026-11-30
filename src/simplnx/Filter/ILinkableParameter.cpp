#include "ILinkableParameter.hpp"

namespace nx::core
{
// Defined here so that the vtable and type information have a single home in simplnx, which dynamic_cast across
// plugin libraries relies on.
ILinkableParameter::~ILinkableParameter() noexcept = default;
} // namespace nx::core
