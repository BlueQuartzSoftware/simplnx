#pragma once

#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Pipeline/AbstractPipelineFilter.hpp"

#include <nod/nod.hpp>

namespace nx::core
{
class FilterHandle;
class FilterList;

/**
 * @class PipelineFilter
 * @brief The PipelineFilter class is a pipeline node specialized for wrapping an
 * IFilter object. The node keeps track of the resulting DataStructure as well
 * as error and warning messages.
 */
class SIMPLNX_EXPORT PipelineFilter : public AbstractPipelineFilter
{
public:
  using WarningsChangedSignalType = nod::signal<void(std::vector<nx::core::Warning>)>;
  using ErrorsChangedSignalType = nod::signal<void(std::vector<nx::core::Error>)>;

  /**
   * @brief Attempts to construct a PipelineFilter based on the specified
   * FilterHandle. Returns nullptr if the corresponding filter could not be
   * created. Otherwise, this method returns a pointer to the created
   * PipelineFilter.
   * @param handle
   * @param args = {}
   * @param filterList = nullptr
   * @return std::unique_ptr<PipelineFilter>
   */
  static std::unique_ptr<PipelineFilter> Create(const FilterHandle& handle, const Arguments& args = {}, FilterList* filterList = nullptr);

  /**
   * @brief Constructs a PipelineFilter from json. Returns nullptr on failure.
   * @param json
   * @return std::unique_ptr<PipelineFilter>
   */
  static Result<std::unique_ptr<PipelineFilter>> FromJson(const nlohmann::json& json);

  /**
   * @brief Constructs a PipelineFilter from json using the given filter list. Returns nullptr on failure.
   * @param json
   * @param filterList
   * @return std::unique_ptr<PipelineFilter>
   */
  static Result<std::unique_ptr<PipelineFilter>> FromJson(const nlohmann::json& json, const FilterList& filterList);

  /**
   * @brief Constructs a PipelineFilter from SIMPL json using the given filter list. Returns nullptr on failure.
   * @param json
   * @param filterList
   * @return std::unique_ptr<PipelineFilter>
   */
  static Result<std::unique_ptr<PipelineFilter>> FromSIMPLJson(const nlohmann::json& json, const FilterList& filterList);

  /**
   * @brief Creates a comment string from the errors collection
   * @param errors The errors to convert to strings for storing in a comment
   * @param prefix The comment string prefix for each of the errors
   * @return The converted comment string containing all of the errors
   */
  static std::string CreateErrorComments(const nx::core::ErrorCollectionType& errors, const std::string& prefix);

  /**
   * @brief Constructs a PipelineFilter with the provided filter and arguments.
   * If no Arguments are provided, a default empty value will be used instead.
   *
   * The PipelineFilter takes ownership of the std::unique_ptr<IFilter>.
   * @param filter
   * @param args = {}
   */
  PipelineFilter(IFilter::UniquePointerType&& filter, Arguments args = {});

  ~PipelineFilter() noexcept override;
  PipelineFilter(const PipelineFilter&) = delete;
  PipelineFilter(PipelineFilter&&) = delete;
  PipelineFilter& operator=(const PipelineFilter&) = delete;
  PipelineFilter& operator=(PipelineFilter&&) = delete;

  /**
   * @brief Returns the filter's human label.
   * @return std::string
   */
  std::string getName() const override;

  /**
   * @brief Returns a pointer to the wrapped filter.
   * @return IFilter*
   */
  IFilter* getFilter() const;

  /**
   * @brief Returns a collection of the filter's parameters.
   * @return Parameters
   */
  Parameters getParameters() const;

  /**
   * @brief Returns a collection of the node's filter arguments.
   * @return Arguments
   */
  Arguments getArguments() const;

  /**
   * @brief Sets the node's filter arguments and marks the node as dirty.
   * @param args
   */
  void setArguments(const Arguments& args);

  /**
   * @brief Gets the node's filter comments.
   */
  const std::string& getComments() const;

  /**
   * @brief Sets the node's filter comments.
   * @param comments
   */
  void setComments(const std::string& comments);

  /**
   * @brief Attempts to preflight the node using the provided DataStructure.
   * Returns true if preflighting succeeded. Otherwise, this returns false.
   * @param data
   * @param renamedPaths Collection of renamed output paths.
   * @return bool
   */
  bool preflight(DataStructure& dataStructure, const std::atomic_bool& shouldCancel) override;

  /**
   * @brief Attempts to preflight the node using the provided DataStructure.
   * Returns true if preflighting succeeded. Otherwise, this returns false.
   * @param data
   * @param renamedPaths Collection of renamed output paths.
   * @return bool
   */
  bool preflight(DataStructure& dataStructure, RenamedPathsType& renamedPaths, const std::atomic_bool& shouldCancel, bool allowRenaming) override;

  /**
   * @brief Attempts to execute the node using the provided DataStructure.
   * Returns true if execution succeeded. Otherwise, this returns false.
   * @param data
   * @return bool
   */
  bool execute(DataStructure& dataStructure, const std::atomic_bool& shouldCancel) override;

  /**
   * @brief Returns a vector of DataPaths created when preflighting the node.
   * @return std::vector<DataPath>
   */
  std::vector<DataPath> getCreatedPaths() const;

  /**
   * @brief Returns a vector of DataPaths that would be modified when executing the node
   * @return std::vector<DataPath>
   */
  std::vector<DataObjectModification> getDataObjectModificationNotifications() const;

  /**
   * @brief Returns a collection of warnings returned by the target filter.
   * This collection is cleared when the node is preflighted or executed.
   * @return std::vector<nx::core::Warning>
   */
  std::vector<nx::core::Warning> getWarnings() const;

  /**
   * @brief Returns a collection of errors emitted by the target filter.
   * This collection is cleared when the node is preflighted or executed.
   * @return std::vector<nx::core::Error>
   */
  std::vector<nx::core::Error> getErrors() const;

  /**
   * @brief Returns a collection of preflight values emitted by the target filter.
   * This collection is cleared when the node is preflighted or executed.
   * @return std::vector<nx::core::Error>
   */
  const std::vector<IFilter::PreflightValue>& getPreflightValues() const;

  /**
   * @brief Copies the wrapped filter, arguments, comments and disabled state into an independent node.
   * A null wrapped filter remains null. The copy starts with fresh execution state and signals.
   * @return Independent filter node without a parent pipeline.
   */
  std::unique_ptr<AbstractPipelineNode> deepCopy() const override;

  /**
   * @brief Adjusts arguments for renamed DataPaths.
   * @param renamedPaths
   */
  void renamePathArgs(const RenamedPathsType& renamedPaths);

  /**
   * @brief Returns the type of filter of this node (filter or placeholder)
   * @return AbstractPipelineFilter::FilterType
   */
  FilterType getFilterType() const override;

protected:
  /**
   * @brief Returns implementation-specific json value for the node.
   * This method should only be called from toJson().
   * @return
   */
  nlohmann::json toJsonImpl() const override;

  /**
   * @brief Notifies observers to an IFilter::Message emitted by the IFilter
   * during preflight or execute.
   * @param message
   */
  void notifyFilterMessage(const IFilter::Message& message);

  /**
   * @brief Notifies observers to a set of renamed DataPaths.
   * @param renamedPathPairs
   */
  void notifyRenamedPaths(const RenamedPathsType& renamedPathPairs);

  /**
   * @brief Checks for the renaming of created DataPaths.
   * Emits notifications when a renaming is detected.
   *
   * This method does nothing if the number of created paths does not match
   * the current count.
   * @param oldCreatedPaths
   * @return RenamedTypes
   */
  RenamedPathsType checkForRenamedPaths(std::vector<DataPath> oldCreatedPaths) const;

private:
  IFilter::UniquePointerType m_Filter;
  Arguments m_Arguments;
  std::string m_Comments;
  std::vector<nx::core::Warning> m_Warnings;
  std::vector<nx::core::Error> m_Errors;
  std::vector<IFilter::PreflightValue> m_PreflightValues;
  std::vector<DataPath> m_CreatedPaths;
  std::vector<DataObjectModification> m_DataModifiedActions;
};
} // namespace nx::core
