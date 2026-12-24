// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_ENGINE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_ENGINE_H_

#import <memory>
#import <optional>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "components/actor/public/mojom/actor_types.mojom-forward.h"
#import "components/origin_gating/core/checker_id.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_origin_gating_checker_delegate_ios.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/tool_delegate.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state_id.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/origin.h"

class GURL;
struct PageContextEligibilityCheckResult;
class PrefService;

namespace origin_gating {
class OriginGatingChecker;
class OriginGatingConfiguration;
class OriginGatingRegistration;
}  // namespace origin_gating

namespace web {
class WebState;
}  // namespace web

namespace actor {

class ActorTask;
class ActorTaskFormFillingHandler;
class ActorTool;
class ActorToolFactory;
class ActorToolRequest;
class ToolController;

// Executes a sequence of actions moving through the state machine.
//
// Note on terminology: A "tool" (represented by `ActorTool`) is the capability
// (e.g., click or type), while an "action" is a specific instance of that
// capability being executed with specific parameters.
//
// Each action execution includes checks, UI updates, and the core work which is
// the tool invocation.
class ActorEngine : public ToolDelegate {
 public:
  // Delegate interface to receive granular tool execution progress updates
  // from the engine. This allows the owning `ActorTask` to track which specific
  // tool is currently being executed.
  class ExecutionUpdatesDelegate {
   public:
    virtual ~ExecutionUpdatesDelegate() = default;

    // Called immediately before a tool is executed.
    // `tool_type` is the type of the tool to be executed, and `web_state_id` is
    // the identifier of the target WebState.
    virtual void OnWillExecuteTool(ToolType tool_type,
                                   web::WebStateID web_state_id) = 0;
  };

  // Represents the current execution stage of the engine for the active
  // actions.
  enum class State {
    // Default value.
    kUnknown = 0,
    // Engine is waiting to begin.
    kInit,
    // Safety and verification checks.
    kPreExecutionChecks,
    // Creates and validates the tool before execution.
    kToolVerify,
    // Invokes UI updates or prompts prior to tool execution.
    kUiPreInvoke,
    // Executes the tool or handles its result, including a validation error
    // deferred while the task waits for user input.
    kToolInvoke,
    // Invokes UI updates after tool execution.
    kUiPostInvoke,
    // Action execution finished successfully.
    kCompleted,
    // Action execution hit a terminal failure.
    kFailed
  };

  // Indicates the terminal outcome of the engine's overall execution sequence.
  enum class EngineResult {
    // Default value.
    kUnknown = 0,
    // All requested actions completed successfully.
    kSuccess,
    // An action failed or could not be verified, aborting the remaining
    // sequence.
    kFailed,
    // An action tool invocation or prompt timed out.
    kTimeout,
    // The engine's execution was manually aborted.
    kCancelled,
  };

  ActorEngine(ExecutionUpdatesDelegate* execution_updates_delegate,
              ActorTask* owner_task);

  ~ActorEngine() override;
  ActorEngine(const ActorEngine&) = delete;
  ActorEngine& operator=(const ActorEngine&) = delete;

  // Performs the given sequence of actions and invokes the callback when
  // completed.
  void Act(std::vector<std::unique_ptr<ActorToolRequest>> actions,
           ActCallback callback);

  // Cancels any ongoing and pending actions.
  void CancelOngoingAndPendingActions(EngineResult reason);

  // Asynchronously fails the current in-flight tool with `reason` and
  // completes the action.
  void FailCurrentTool(mojom::ActionResultCode reason);

  // Stops the active batch with a non-`kOk` `reason`. Preserves execution
  // results queued for delivery or deferred pending user input, failing the
  // next action if any. Otherwise fails the current action, including during
  // validation. No-op without an active batch.
  void FailActiveBatch(mojom::ActionResultCode reason);

  // Pauses any ongoing actions being executed by the engine.
  void PauseOngoingActions();

  // Notifies the engine that the task was uninterrupted.
  void DidUninterruptTask();

  // ToolDelegate:
  ActorTaskId GetTaskId() const override;
  AggregatedJournal& GetJournal() const override;
  ActorToolFactory& GetToolFactory() const override;
  ActorTaskFormFillingHandler* GetActorTaskFormFillingHandler() override;
  void InterruptFromTool() override;
  void UninterruptFromTool() override;
  bool IsWindowIdValid(int32_t window_id) override;
  web::WebState* InsertWebState(
      int32_t window_id,
      const web::NavigationManager::WebLoadParams& load_params,
      bool in_background) override;
  void EnqueueFollowupAction(std::unique_ptr<ActorToolRequest> action) override;

  // Returns the origin gating checker ID used for evaluating navigation
  // and actuation policies.
  origin_gating::CheckerId GetOriginGatingCheckerId() const;

  // Returns the OriginGatingChecker instance for gating navigation actions.
  origin_gating::OriginGatingChecker* GetOriginGatingChecker();

  // Pre-approves `added_writable_mainframe_origins` as non-user-confirmed
  // allowed main-frame navigation destinations for the task.
  void AddWritableMainframeOrigins(
      const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins);

  void IsAcceptableNavigationDestination(
      const GURL& url,
      ToolExecutionCallback callback) override;

 private:
  friend class ActorEngineTest;

  // Helper to build the configuration and custom predicates for the checker.
  static origin_gating::OriginGatingConfiguration CreateOriginGatingConfig(
      const PrefService* prefs);

  // Executes the next action.
  void ExecuteNextAction();

  // Triggers the UI pre-invoke phase.
  void UiPreInvoke();

  // Sets the engine state and logs the transition.
  void SetState(State new_state);

  // Callback for when UI pre-invoke is finished.
  void FinishedUiPreInvoke(ActionResult result);

  // Callback invoked when tool validation is complete.
  void OnToolValidationComplete(ToolExecutionResult result);

  // Callback invoked when a tool completes execution, which bridges the tool's
  // `ToolExecutionResult` into an `ActionResult`.
  void OnToolExecutionComplete(ToolExecutionResult result);

  // Callback for when tool execution is finished.
  void FinishedToolInvoke(ActionResult result);

  // Callback for when UI post-invoke is finished.
  void FinishedUiPostInvoke(ActionResult result);

  // Completes the current sequence of actions, handling success or failure.
  // This method should be called when the execution of the tool sequence is
  // finished or when a terminal failure occurs in the action. It updates the
  // engine state and runs the completion callback. If a failure occurs, it
  // records the failure result, potentially overwriting a previous success
  // result for the same actions if it failed in a post-tool-invoke step.
  void CompleteActions(ActionResult result);

  // Returns the index of the action currently in progress.
  size_t InProgressActionIndex() const;

  // Returns the index into `action_results_` corresponding to `action_index`
  // in `action_sequence_`, excluding any preceding follow-up actions.
  size_t GetResultIndexForAction(size_t action_index) const;

  // Callback invoked when the pre-execution origin gating check completes.
  void OnPreExecutionGatingDecision(
      base::WeakPtr<web::WebState> web_state,
      const GURL& gated_url,
      std::unique_ptr<origin_gating::GatingDecisionContext> context,
      origin_gating::GatingDecision decision);

  // Proceeds to UI pre-invoke after pre-execution checks pass.
  void OnPreExecutionChecksComplete();

  // Completes pre-execution checks after re-evaluating protected page content
  // following an async confirmation prompt or frame/URL transition.
  void OnPreExecutionContentRecheckComplete(
      base::WeakPtr<web::WebState> web_state,
      const GURL& gated_url,
      PageContextEligibilityCheckResult result);

  // Interrupts the owner task on behalf of a tool. Posted by
  // `InterruptFromTool()`.
  void DoInterruptFromTool();

  // Uninterrupts the owner task on behalf of a tool. Posted by
  // `UninterruptFromTool()`.
  void DoUninterruptFromTool();

  // Runs `deferred_finish_tool_invoke_` if it is still pending and
  // `owner_task_` is in `kActing`.
  void FlushDeferredFinishToolInvoke();

  // Marks any in-flight `kPageAction` origin-gating evaluation cancelled so it
  // stops without querying Optimization Guide, prompting, or seeding the cache.
  void CancelInFlightPageActionGating();

  // The current state of the execution engine.
  State state_;

  // The sequence of actions to be executed.
  std::vector<std::unique_ptr<ActorToolRequest>> action_sequence_;

  // The index of the *next* action that will be invoked. Prefer to use
  // `InProgressActionIndex()` to get the index of the action currently being
  // executed.
  size_t next_action_index_ = 0;

  // Invoked when all actions complete or a terminal error occurs.
  ActCallback completion_callback_;

  // Accumulated results of executed actions. Results are added here in
  // `FinishedToolInvoke` on successful tool execution. If a subsequent step
  // (like UI post-invoke) fails, the result at the corresponding index is
  // overwritten with the failure. If a failure occurs before tool execution,
  // the failure result is added here by `CompleteActions`. Aligns with Desktop
  // implementation.
  std::vector<ActionResult> action_results_;

  // The delegate to notify of execution milestones.
  raw_ptr<ExecutionUpdatesDelegate> execution_updates_delegate_ = nullptr;

  // The ActorTask that owns this ActorEngine.
  raw_ptr<ActorTask> owner_task_ = nullptr;

  // Delegate and registration for origin gating.
  ActorOriginGatingCheckerDelegateIOS origin_gating_delegate_;
  std::unique_ptr<origin_gating::OriginGatingRegistration>
      origin_gating_registration_;

  // Handles the asynchronous gating decision for navigation destination checks.
  void OnNavigationDestinationGatingDecision(
      ToolExecutionCallback callback,
      std::unique_ptr<origin_gating::GatingDecisionContext> context,
      origin_gating::GatingDecision decision);

  // The handler for form filling and login tasks.
  const std::unique_ptr<ActorTaskFormFillingHandler> form_filling_handler_;

  // The state machine responsible for validating, creating, invoking and
  // post-invocation of the current tool. Reused for every action so that it is
  // never destroyed while one of its methods is on the stack. Declared after
  // the members its tools reach through `ToolDelegate` so that it is destroyed
  // first.
  const std::unique_ptr<ToolController> tool_controller_;

  // Holds a deferred `FinishedToolInvoke` call if a tool finishes while
  // `owner_task_` is in `kWaitingOnUser`.
  base::OnceClosure deferred_finish_tool_invoke_;

  // Tracks the active `kPageAction` gating context so
  // `CancelInFlightPageActionGating()` can cancel in-flight evaluations.
  base::WeakPtr<PageActionGatingContext> in_flight_page_action_gating_context_;

  // Failure set by `FailActiveBatch()` while a tool is in flight, reported for
  // the next action of the batch if the tool's own result comes first.
  std::optional<mojom::ActionResultCode> pending_batch_failure_;

  // Weak pointer factory.
  base::WeakPtrFactory<ActorEngine> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_ENGINE_H_
