#pragma once

#include "simplnx/Common/Types.hpp"
#include "simplnx/Filter/ILinkableParameter.hpp"
#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/simplnx_export.hpp"

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>

namespace nx::core
{
namespace detail
{
using IsActiveFuncType = bool (*)(const IParameter&, const std::any&, const std::any&);

/**
 * @brief Returns the function that asks a linkable parameter whether a linked parameter is active.
 * @return Function that casts the parameter to ILinkableParameter and calls checkActive().
 */
inline IsActiveFuncType CreateIsActiveFunc()
{
  return [](const IParameter& param, const std::any& value, const std::any& associatedValue) { return dynamic_cast<const ILinkableParameter&>(param).checkActive(value, associatedValue); };
}
} // namespace detail

/**
 * @brief Parameters stores a map of strings to IParameter. Preserves insertion order.
 */
class SIMPLNX_EXPORT Parameters
{
public:
  /**
   * @brief Represents a visual separator in the parameter layout.
   */
  struct SIMPLNX_EXPORT Separator
  {
    std::string name;
  };

  /**
   * @brief Represents a parameter key in the parameter layout.
   */
  struct SIMPLNX_EXPORT ParameterKey
  {
    std::string key;
  };

  using LayoutObjectType = std::variant<ParameterKey, Separator>;
  using LayoutVectorType = std::vector<LayoutObjectType>;
  using GroupListType = std::vector<std::pair<std::string, std::any>>;

  using IsActiveFuncType = detail::IsActiveFuncType;

  Parameters() = default;
  ~Parameters() noexcept = default;

  Parameters(const Parameters& rhs) = default;
  Parameters(Parameters&&) noexcept = default;

  Parameters& operator=(const Parameters& rhs) = default;
  Parameters& operator=(Parameters&&) noexcept = default;

  /**
   * @brief Returns true if contains a parameter with the given name.
   * @param name The parameter name to check
   * @return bool True if the parameter exists
   */
  bool contains(std::string_view name) const;

  /**
   * @brief Returns the size of the collection.
   * @return usize The number of parameters
   */
  usize size() const;

  /**
   * @brief Returns true if empty, otherwise false.
   * @return bool True if no parameters are stored
   */
  bool empty() const;

  /**
   * @brief Inserts the given parameter.
   * @param parameter The parameter to insert
   */
  void insert(IParameter::UniquePointerType parameter);

  /**
   * @brief Inserts a separator.
   * @param separator The separator to insert
   */
  void insert(Separator separator);

  /**
   * @brief Inserts a separator.
   * @param separator The separator to insert
   */
  void insertSeparator(Separator separator);

  /**
   * @brief Returns the parameter with the given key. Throws if not found.
   * @param key The parameter key
   * @return AnyParameter& Reference to the parameter
   */
  AnyParameterType& at(std::string_view key);

  /**
   * @brief Returns the parameter with the given key. Throws if not found.
   * @param key The parameter key
   * @return const AnyParameter& Const reference to the parameter
   */
  const AnyParameterType& at(std::string_view key) const;

  /**
   * @brief Inserts the given parameter and makes it available as a group for other parameters.
   * ILinkableParameter::checkActive() decides whether a linked parameter is active.
   * @tparam ParameterT A parameter type that derives from IParameter and ILinkableParameter
   * @param parameter The parameter to insert
   */
  template <class ParameterT>
  void insertLinkableParameter(std::unique_ptr<ParameterT> parameter)
  requires(std::is_base_of_v<IParameter, ParameterT> && std::is_base_of_v<ILinkableParameter, ParameterT>)
  {
    insertLinkableParameter(std::move(parameter), detail::CreateIsActiveFunc());
  }

  /**
   * @brief Inserts the given parameter and makes it available as a group for other parameters.
   * The function determines whether a group is active.
   * @param parameter The parameter to insert
   * @param func Function to determine if the group is active
   */
  void insertLinkableParameter(IParameter::UniquePointerType parameter, IsActiveFuncType func);

  /**
   * @brief Adds child parameter to an existing group with the value that indicates it's active.
   * @param groupKey The key of the parent group parameter
   * @param childKey The key of the child parameter
   * @param associatedValue The value that activates this child parameter
   */
  void linkParameters(std::string groupKey, std::string_view childKey, std::any associatedValue);

  /**
   * @brief Returns true if the parameter with the given is active for the given value.
   * @param key The parameter key
   * @param args The arguments to check against
   * @return bool True if the parameter is active
   */
  bool isParameterActive(std::string_view key, const Arguments& args) const;

  /**
   * @brief Returns the number of groups that the given parameter belongs to.
   * @param key The parameter key
   * @return usize The number of groups
   */
  usize getNumberOfLinkedGroups(std::string_view key) const;

  /**
   * @brief Returns the list of groups that the parameter belongs to.
   * @param key The parameter key
   * @return const GroupList& Reference to the list of groups
   */
  const GroupListType& getLinkedGroups(std::string_view key) const;

  /**
   * @brief Returns true if a group with the given key exists.
   * @param key The group key
   * @return bool True if the group exists
   */
  bool containsGroup(std::string_view key) const;

  /**
   * @brief Returns the list of keys in the given group.
   * @param groupKey The group key
   * @return std::vector<std::string> Vector of parameter keys in the group
   */
  std::vector<std::string> getKeysInGroup(std::string_view groupKey) const;

  /**
   * @brief Returns a list of the keys (in insertion order) that represent the accepted keys for this Parameters object
   * @return std::vector<std::string> A vector of std::string objects
   */
  std::vector<std::string> getKeys() const;

  /**
   * @brief Returns a list of the keys for parameters that are a group (i.e. control the active state of other parameters)
   * @return std::vector<std::string> Vector of group parameter keys
   */
  std::vector<std::string> getGroupKeys() const;

  /**
   * @brief Returns the layout of stored parameters (e.g. for display in a GUI). Each element can be a parameter or a separator.
   * @return const LayoutVector& Reference to the layout vector
   */
  const LayoutVectorType& getLayout() const;

  /**
   * @brief Returns an iterator to the beginning of the parameters map.
   * @return auto Iterator to the first element
   */
  auto begin()
  {
    return m_Params.begin();
  }

  /**
   * @brief Returns a const iterator to the beginning of the parameters map.
   * @return auto Const iterator to the first element
   */
  auto begin() const
  {
    return m_Params.begin();
  }

  /**
   * @brief Returns an iterator to the end of the parameters map.
   * @return auto Iterator to past-the-end element
   */
  auto end()
  {
    return m_Params.end();
  }

  /**
   * @brief Returns a const iterator to the end of the parameters map.
   * @return auto Const iterator to past-the-end element
   */
  auto end() const
  {
    return m_Params.end();
  }

private:
  std::map<std::string, AnyParameterType, std::less<>> m_Params;
  std::vector<LayoutObjectType> m_LayoutVector;
  std::map<std::string, GroupListType, std::less<>> m_ParamGroups;
  std::map<std::string, IsActiveFuncType, std::less<>> m_Groups;
};
} // namespace nx::core
