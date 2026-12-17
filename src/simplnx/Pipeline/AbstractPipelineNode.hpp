#pragma once

#include "simplnx/Common/StringLiteral.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/ExecutionContext.hpp"
#include "simplnx/simplnx_export.hpp"

#include <nlohmann/json_fwd.hpp>
#include <nod/nod.hpp>

#include <atomic>
#include <memory>
#include <vector>

namespace nx::core
{
class AbstractPipelineMessage;
class Pipeline;

/**
 * @class AbstractPipelineNode
 * @brief The AbstractPipelineNode class serves as the abstract base class for
 * all items that can be contained within a pipeline. Shared API is declared
 * for implementation in derived classes.
 */
class SIMPLNX_EXPORT AbstractPipelineNode
{
public:
  // Making Pipeline a friend class allows Pipelines to set flags of the nodes
  // they contain.
  friend class Pipeline;

  using RenamedPathType = std::pair<DataPath, DataPath>;
  using RenamedPathsType = std::vector<RenamedPathType>;

  using SignalType = nod::signal<void(AbstractPipelineNode*, const std::shared_ptr<AbstractPipelineMessage>&)>;

  using PipelineRunStateSignalType = nod::signal<void(AbstractPipelineNode*, RunState)>;
  const PipelineRunStateSignalType& getPipelineRunStateSignal() const;
  PipelineRunStateSignalType& getPipelineRunStateSignal();
  void sendPipelineRunStateMessage(RunState value);

  using FilterRunStateSignalType = nod::signal<void(AbstractPipelineNode*, int32_t, RunState)>;
  const FilterRunStateSignalType& getFilterRunStateSignal() const;
  FilterRunStateSignalType& getFilterRunStateSignal();
  void sendFilterRunStateMessage(int32_t filterIndex, RunState value);

  using FilterProgressSignalType = nod::signal<void(AbstractPipelineNode*, int32_t, int32_t, const std::string&)>;
  const FilterProgressSignalType& getFilterProgressSignal() const;
  FilterProgressSignalType& getFilterProgressSignal();
  void sendFilterProgressMessage(int32_t filterIndex, int32_t progress, const std::string& message);

  using FilterUpdateSignalType = nod::signal<void(AbstractPipelineNode*, int32_t, const std::string&)>;
  const FilterUpdateSignalType& getFilterUpdateSignal() const;
  FilterUpdateSignalType& getFilterUpdateSignal();
  void sendFilterUpdateMessage(int32_t filterIndex, const std::string& message);

  using PipelineFaultSignalType = nod::signal<void(AbstractPipelineNode*, FaultState)>;
  const PipelineFaultSignalType& getPipelineFaultSignal() const;
  PipelineFaultSignalType& getPipelineFaultSignal();
  void sendPipelineFaultMessage(FaultState state);

  using FilterFaultSignalType = nod::signal<void(AbstractPipelineNode*, int32_t, FaultState)>;
  const FilterFaultSignalType& getFilterFaultSignal() const;
  FilterFaultSignalType& getFilterFaultSignal();
  void sendFilterFaultMessage(int32_t filterIndex, FaultState state);

  using FilterFaultDetailSignalType = nod::signal<void(AbstractPipelineNode*, int32_t, WarningCollectionType, ErrorCollectionType)>;
  const FilterFaultDetailSignalType& getFilterFaultDetailSignal() const;
  FilterFaultDetailSignalType& getFilterFaultDetailSignal();
  /**
   * @brief Sends node diagnostics. Index -1 identifies pipeline completion without a filter row.
   * @param filterIndex Filter row, or -1 for pipeline completion.
   * @param warnings Warning details in execution order.
   * @param errors Error details in execution order.
   */
  void sendFilterFaultDetailMessage(int32_t filterIndex, const WarningCollectionType& warnings, const ErrorCollectionType& errors);

  using CancelledSignalType = nod::signal<void()>;
  const CancelledSignalType& getCancelledSignal() const;
  CancelledSignalType& getCancelledSignal();
  void sendCancelledMessage();

  /**
   * @brief Specific types of pipeline node for quick type checking.
   */
  enum class NodeType
  {
    Pipeline,
    Filter
  };

  virtual ~AbstractPipelineNode() noexcept;
  AbstractPipelineNode(const AbstractPipelineNode&) = delete;
  AbstractPipelineNode(AbstractPipelineNode&&) = delete;
  AbstractPipelineNode& operator=(const AbstractPipelineNode&) = delete;
  AbstractPipelineNode& operator=(AbstractPipelineNode&&) = delete;

  /**
   * @brief Returns the node type for quick type checking.
   * @return NodeType
   */
  virtual NodeType getType() const = 0;

  /**
   * @brief Returns the pipeline node's name.
   * @return std::string
   */
  virtual std::string getName() const = 0;

  /**
   * @brief Returns a pointer to the parent Pipeline. Returns nullptr if no
   * parent could be found.
   * @return Pipeline*
   */
  Pipeline* getParentPipeline() const;

  /**
   * @brief Sets the parent Pipeline pointer.
   * @param parent
   */
  void setParentPipeline(Pipeline* parent);

  /**
   * @brief Returns true if the node has a parent pipeline. Returns false otherwise.
   * @return bool
   */
  bool hasParentPipeline() const;

  /**
   * @brief Attempts to preflight the node using the provided DataStructure.
   * Returns true if preflighting succeeded. Otherwise, this returns false.
   * @param data
   * @return bool
   */
  virtual bool preflight(DataStructure& dataStructure, const std::atomic_bool& shouldCancel) = 0;

  /**
   * @brief Attempts to preflight the node using the provided DataStructure.
   * Returns true if preflighting succeeded. Otherwise, this returns false.
   * @param data
   * @param RenamedPaths& renamedPaths = {} Collection of renamed output paths.
   * Only used for PipelineFilters.
   * @param shouldCancel
   * @param allowRenaming
   * @return bool
   */
  virtual bool preflight(DataStructure& dataStructure, RenamedPathsType& renamedPaths, const std::atomic_bool& shouldCancel, bool allowRenaming) = 0;

  /**
   * @brief Attempts to execute the node using the provided DataStructure.
   * Returns true if execution succeeded. Otherwise, this returns false.
   * @param data
   * @return bool
   */
  virtual bool execute(DataStructure& dataStructure, const std::atomic_bool& shouldCancel) = 0;

  /**
   * @brief Copies the node's persistent settings and disabled state into an independent node.
   * The copy starts without a parent pipeline, cached execution results or connected observers.
   * @return Independent node with the same persistent settings.
   */
  virtual std::unique_ptr<AbstractPipelineNode> deepCopy() const = 0;

  /**
   * @brief Returns the fault state of the node.
   * @return bool
   */
  FaultState getFaultState() const;

  /**
   * @brief Reports completion failure from the last actual execution.
   * @return True if checked persistence or snapshot publication failed.
   * @note Preflight and rejected execution requests do not reset this outcome.
   */
  bool hasCompletionErrors() const;

  /**
   * @brief Returns true if the node has errors. Otherwise, this method returns
   * false.
   * @return bool
   */
  bool hasErrors() const;

  /**
   * @brief Returns true if the node has warnings. Otherwise, this method
   * returns false.
   * @return bool
   */
  bool hasWarnings() const;

  /**
   * @brief Returns true if the node is disabled. Otherwise, this method
   * returns false.
   * @return bool
   */
  bool isDisabled() const;

  /**
   * @brief Returns true if the node is enabled. Otherwise, this method
   * returns false.
   * @return bool
   */
  bool isEnabled() const;

  /**
   * @brief Sets whether the node is disabled.
   * @param disabled = true
   */
  void setDisabled(bool disabled = true);

  /**
   * @brief Sets whether the node is disabled.
   * @param enabled = true
   */
  void setEnabled(bool enabled = true);

  /**
   * @brief Returns a const reference to the executed DataStructure.
   * @return const DataStructure&
   */
  const DataStructure& getDataStructure() const;

  /**
   * @brief Returns a const reference to the preflight DataStructure.
   * @return const DataStructure&
   */
  const DataStructure& getPreflightStructure() const;

  /**
   * @brief Clears the stored DataStructure and marks the node as dirty. The
   * dirty status does not propogate to dependent nodes.
   */
  void clearDataStructure();

  /**
   * @brief Clears the stored preflight and execute DataStructures, marks the
   * node as dirty, and clears the preflighted flag.
   */
  void clearPreflightStructure();

  /**
   * @brief Returns true if the node has been preflighted and contains the
   * resulting DataStructure. Returns false otherwise.
   * @return bool
   */
  bool isPreflighted() const;

  /**
   * @brief Returns a reference to the signal used for messaging.
   * @return SignalType&
   */
  SignalType& getSignal();

  /**
   * @brief Converts the current node to json.
   * @return
   */
  nlohmann::json toJson() const;

  /**
   * @brief Returns a Pipeline containing the entire pipeline up to the current
   * node. This will expand DREAM3D files as their own Pipeline.
   * @return std::unique_ptr<Pipeline>
   */
  std::unique_ptr<Pipeline> getPrecedingPipeline() const;

  /**
   * @brief Gets the executionContext for the pipeline.
   * @return
   */
  ExecutionContext getPipelineExecutionContext() const;

protected:
  /**
   * @brief JSON key that stores the node's disabled state.
   */
  static constexpr StringLiteralType k_IsDisabledKey = "isDisabled";

  /**
   * @brief Attempts to read the disabled state from the provided node's json.
   * If the disabled key is not found, this method returns false.
   * @param json
   * @return
   */
  static bool ReadDisabledState(const nlohmann::json& json);

  /**
   * @brief Returns implementation-specific json value for the node.
   * This method should only be called from toJson().
   * @return
   */
  virtual nlohmann::json toJsonImpl() const = 0;

  /**
   * @brief Notifies known observers of the provided message.
   * @param msg
   */
  void notify(const std::shared_ptr<AbstractPipelineMessage>& msg);

  /**
   * @brief Constructs a new AbstractPipelineNode. If no parent pipeline is specified,
   * then the node is created without one.
   * @param parent = nullptr
   */
  AbstractPipelineNode(Pipeline* parent = nullptr);

  /**
   * @brief Publishes a shallow snapshot after the complete copy succeeds.
   * @param dataStructure Source whose stores remain shared with the snapshot.
   * @note Copy failure preserves the previous snapshot.
   */
  void setDataStructure(const DataStructure& dataStructure);

  /**
   * @brief Checks the DataStructure memory size and moves DataArrays to out-of-core if required.
   * @param dataStructure
   */
  static void CheckDataStructureSize(DataStructure& dataStructure);

  /**
   * @brief Updates the stored DataStructure from preflighting the node. This
   * should only be called from within the preflight(DataStructure&) method.
   * @param dataStructure
   * @param success = true
   */
  void setPreflightStructure(const DataStructure& dataStructure, bool success = true);

  /**
   * @brief Flushes and snapshots data through the legacy completion interface.
   * @param dataStructure Completed execution data.
   * @note Checked pipeline execution calls endExecutionChecked instead of this method.
   */
  virtual void endExecution(DataStructure& dataStructure);

  /**
   * @brief Checks persistence and attempts a shallow snapshot even if persistence fails.
   * @param dataStructure Completed execution data.
   * @return Flush diagnostics followed by snapshot diagnostics, if any.
   * @note Extensions that customize checked completion must override this method.
   * @throws std::bad_alloc If diagnostic allocation fails.
   */
  [[nodiscard]] virtual Result<> endExecutionChecked(DataStructure& dataStructure);

  /**
   * @brief Records checked completion failure independently of execute-stage cancellation.
   * @param value Completion outcome for the current actual execution.
   */
  void setHasCompletionErrors(bool value);

  /**
   * @brief Returns a Pipeline containing the parent pipeline up to the current
   * node. This will expand DREAM3D files as their own Pipeline.
   * @return std::unique_ptr<Pipeline>
   */
  std::unique_ptr<Pipeline> getPrecedingPipelineSegment() const;

  /**
   * @brief Sets or clears the Warning flag.
   * @param value = true
   */
  void setHasWarnings(bool value = true);

  /**
   * @brief Sets or clears the Error flag.
   * @param value = true
   */
  void setHasErrors(bool value = true);

  /**
   * @brief Sets the fault state back to None
   */
  void clearFaultState();

private:
  Pipeline* m_Parent = nullptr;
  DataStructure m_DataStructure;
  DataStructure m_PreflightStructure;
  bool m_IsPreflighted = false;
  bool m_HasCompletionErrors = false;
  SignalType m_Signal;
  FaultState m_FaultState = FaultState::None;
  bool m_IsDisabled = false;

  PipelineRunStateSignalType m_PipelineRunStateSignal;
  FilterRunStateSignalType m_FilterRunStateSignal;

  FilterProgressSignalType m_FilterProgressSignal;
  FilterUpdateSignalType m_FilterUpdateSignal;

  PipelineFaultSignalType m_PipelineFaultSignal;
  FilterFaultSignalType m_FilterFaultSignal;

  FilterFaultDetailSignalType m_FilterFaultDetailSignal;

  CancelledSignalType m_CancelledSignal;
};
} // namespace nx::core
