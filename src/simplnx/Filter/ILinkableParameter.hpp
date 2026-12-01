#pragma once

#include "simplnx/simplnx_export.hpp"

#include <any>

namespace nx::core
{
/**
 * @class ILinkableParameter
 * @brief Interface of a parameter that can control whether other parameters are active.
 *
 * Parameters::insertLinkableParameter() accepts only parameters that implement this interface. A linked child
 * parameter is active when checkActive() returns true for the parent's current value and the value that the child
 * was linked with.
 */
class SIMPLNX_EXPORT ILinkableParameter
{
public:
  virtual ~ILinkableParameter() noexcept;

  /**
   * @brief Checks whether a linked parameter is active when this parameter has the given value.
   * @param parameterValue The current value of this parameter.
   * @param associatedValue The value of this parameter under which the linked parameter is active.
   * @return True when the linked parameter is active.
   */
  virtual bool checkActive(const std::any& parameterValue, const std::any& associatedValue) const = 0;

protected:
  ILinkableParameter() = default;

  // Protected so that only derived parameters copy or move this part of themselves; each derived class decides
  // whether it is copyable.
  ILinkableParameter(const ILinkableParameter&) = default;
  ILinkableParameter(ILinkableParameter&&) noexcept = default;

  ILinkableParameter& operator=(const ILinkableParameter&) = default;
  ILinkableParameter& operator=(ILinkableParameter&&) noexcept = default;
};
} // namespace nx::core
