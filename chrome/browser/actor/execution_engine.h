// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_EXECUTION_ENGINE_H_
#define CHROME_BROWSER_ACTOR_EXECUTION_ENGINE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/stack.h"
#include "base/functional/callback.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/safe_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/timer/timer.h"
#include "base/types/id_type.h"
#include "base/types/optional_ref.h"
#include "base/types/pass_key.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/site_policy.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/browser/actor/tools/tool_controller.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/buildflags.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/origin_gating/core/client_tool.h"
#include "components/origin_gating/core/origin_gating_checker.h"
#include "components/origin_gating/core/origin_gating_registration.h"
#include "components/origin_gating/core/origin_gating_service.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "components/password_manager/core/browser/actor_login/actor_login_service.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/web_contents_observer.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "url/gurl.h"

class Profile;

namespace affiliations {
struct Facet;
}  // namespace affiliations

namespace autofill {
class ActorOneTimeTokenFillingService;
}  // namespace autofill

namespace base {
class ScopedUmaHistogramTimer;
}

namespace content {
class NavigationHandle;
class RenderFrameHost;
class WeakDocumentPtr;
class WebContents;
}  // namespace content

namespace origin_gating {
class OriginGatingService;
class TaskPolicyConfig;
}  // namespace origin_gating

namespace url {
class Origin;
}  // namespace url

namespace actor {

class ActorSurface;
class ActorTask;
class AutofillSelectionDialogEventHandler;
class ExecutionEngineDispatcher;
class ToolRequest;
namespace ui {
class UiEventDispatcher;
}

// Coordinates the execution of a multi-step task.
class ExecutionEngine : public ToolDelegate,
                        public actor_login::ActionSequenceDelegate,
                        public origin_gating::OriginGatingChecker::Delegate {
 public:
  // State machine (success case)
  //
  //    Init
  //     |
  //     v
  // StartAction -> ToolCreateAndVerify ->
  //     ^          UiPreInvoke -> ToolInvoke -> UiPostInvoke -> Complete
  //     |                                           |              |
  //     |___________________________________________|______________|
  //
  // Complete may also be reached directly from other states in case of error.
  // Nested dispatchers (i.e. composite tools) can recover from a failed tool
  // call so all states can return to StartAction for that case.
  // LINT.IfChange(State)
  enum class State {
    kInit = 0,
    kStartAction,
    kToolCreateAndVerify,
    kUiPreInvoke,
    kToolInvoke,
    kUiPostInvoke,
    kComplete,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:ActorEngineState)

  // This enum represents the possible outcomes of the synchronous part of the
  // navigation gating logic.
  // LINT.IfChange(GatingDecision)
  // These enum values are persisted to logs.  Do not renumber or reuse numeric
  // values.
  enum class GatingDecision {
    // The source origin and navigation origin are the same and should not be
    // gated.
    kAllowSameOrigin = 0,
    // The navigation is allowed by the static allowlist or enterprise policy
    // allowlist.
    kAllowByStaticList = 1,
    // The navigation is blocked by the static blocklist or enterprise policy
    // blocklist. The user will not be prompted for confirmation.
    kBlockByStaticList = 2,
    // The navigation is not on any allowlist or blocklist and requires an
    // asynchronous check to determine the final outcome.
    kNeedsAsyncCheck = 3,
    // AgentContainerConfig was provided and did not block this site. In this
    // case navigation is allowed.
    kAllowByContainerConfig = 4,
    // AgentContainerConfig was provided and blocked this site.
    kBlockByContainerConfig = 5,
    // The navigation was blocked due to a dangerous MIME type in the response.
    kBlockByDangerousMimeType = 6,
    // Blocked by the Lookalike URL service.
    kBlockByLookalikeUrl = 7,
    // Blocked by SafeBrowsing.
    kBlockBySafeBrowsing = 8,
    // Allowed because safety checks are disabled.
    kAllowBySafetyChecksDisabled = 9,
    // Blocked because the destination was an error document.
    kBlockByTabErrorDocument = 10,
    // Deprecated: Blocked by SafeBrowsing tab observer.
    kDeprecatedBlockByTabSafeBrowsingObserver = 11,
    kMaxValue = kDeprecatedBlockByTabSafeBrowsingObserver,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:GatingDecision)

  class StateObserver : public base::CheckedObserver {
   public:
    ~StateObserver() override = default;
    virtual void OnStateChanged(State old_state, State new_state) = 0;
  };

  // This enum is used for a UKM metric for recording how often actor
  // navigations require server confirmation.
  // LINT.IfChange(ActorServerConfirmationResult)
  enum class ActorServerConfirmationResult {
    // Server confirmation is not required. This is emitted when the actor
    // navigates to an origin not on a allow-/block-/confirm-list that does not
    // require server confirmation because it was already evaluated.
    kNotRequired = 0,
    // Server confirmation accepted the origin for navigation.
    kAccepted = 1,
    // Server confirmation rejected the origin for navigation.
    kRejected = 2,
    kMaxValue = kRejected
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:ActorServerConfirmationResult)

  // Tests can provide a factory function which will be used to create
  // test-instrumented ExecutionEngine instances. See the
  // ScopedExecutionEngineFactory helper.
  using FactoryFunction =
      base::RepeatingCallback<std::unique_ptr<ExecutionEngine>(ActorTask&)>;
  static FactoryFunction& GetFactoryFunctionForTesting();

  // Defines the allowed navigation schemes / origin gating policy.
  enum class AllowedSchemes {
    kRequireHttpsOrHttp,
    kRequireHttpsOrHttpOrNtp,
  };

  static std::unique_ptr<ExecutionEngine> Create(
      ActorTask& owner_task,
      AllowedSchemes allowed_schemes = AllowedSchemes::kRequireHttpsOrHttp);

  // Constructor public for std::make_unique but only usable via static Create
  // method.
  explicit ExecutionEngine(
      base::PassKey<ExecutionEngine>,
      ActorTask& owner_task,
      AllowedSchemes allowed_schemes = AllowedSchemes::kRequireHttpsOrHttp);

  AllowedSchemes allowed_schemes() const { return allowed_schemes_; }

  ExecutionEngine(const ExecutionEngine&) = delete;
  ExecutionEngine& operator=(const ExecutionEngine&) = delete;
  ~ExecutionEngine() override;

  // Cancels a call to Act. Immediately ends any in progress ToolRequests and
  // calls the ActCallback. No-op if no Act is in progress.
  void CancelOngoingAct(mojom::ActionResultCode reason);

  // Notifies an in progress tool invoke that it is paused.
  // CAUTION: The name here is misleading, this method only sends a
  // notification to the tool that a pause has occurred, it doesn't actually
  // pause anything by itself.
  void PauseOngoingAct();

  // If there is an ongoing tool request, treat it as having failed with the
  // given reason.
  void FailCurrentTool(mojom::ActionResultCode reason) override;

  // Performs the given tool requests and invokes the callback when completed.
  // `on_tools_accepted`, which may be null, runs once `requests` are accepted,
  // right before the first of them starts. It doesn't run if `requests` are
  // rejected because an act sequence is already in progress. If it stops or
  // pauses the task, or destroys this engine, `requests` don't start.
  using ActCallback =
      base::OnceCallback<void(std::vector<ToolResultWithLatencyInfo>,
                              TabObservationStrategy)>;
  void Act(std::vector<std::unique_ptr<ToolRequest>>&& requests,
           base::OnceClosure on_tools_accepted,
           ActCallback callback);

  // Invalidated anytime an in-progress Act call is completed (success or
  // failure).
  base::WeakPtr<ExecutionEngine> GetActSequenceWeakPtr();

  // This returns true from when a call to Act is made until the caller
  // receives a reply.
  bool IsExecutingActCall() const;

  // ToolDelegate:
  Profile& GetProfile() override;
  AggregatedJournal& GetJournal() override;
  favicon::FaviconService* GetFaviconService() override;
  const EnterprisePolicyChecker& GetEnterprisePolicyChecker() const override;
  void IsAcceptableNavigationDestination(
      const GURL& url,
      DecisionCallbackWithReason callback) override;
  autofill::ActorFormFillingService& GetActorFormFillingService() override;
  autofill::ActorOneTimeTokenFillingService&
  GetActorOneTimeTokenFillingService() override;
  actor_login::ActorLoginService& GetActorLoginService() override;
  void PromptToSelectCredential(
      const std::vector<actor_login::Credential>& credentials,
      const base::flat_map<std::string, gfx::Image>& icons,
      ToolDelegate::CredentialSelectedCallback callback) override;
  void SetUserSelectedCredential(
      const CredentialWithPermission& credential,
      base::OnceClosure affiliations_fetched) override;
  const std::optional<CredentialWithPermission> GetUserSelectedCredential(
      const url::Origin& request_origin) const override;
  void RequestToShowAutofillSuggestions(
      std::vector<autofill::ActorFormFillingRequest> requests,
      base::WeakPtr<AutofillSelectionDialogEventHandler> event_handler,
      AutofillSuggestionSelectedCallback callback) override;
  void RequestToShowGmailOtpOptInDialog(
      GmailOtpOptInCallback callback) override;
  void RequestToShowGmailOtpConfirmationDialog(
      const std::string& verification_code,
      const std::string& sender_address,
      GmailOtpConfirmationCallback callback) override;
  bool CanInterruptForFocus() const override;
  void InterruptFromTool() override;
  void InterruptFromTool(bool retain_user_control) override;
  void UninterruptFromTool() override;
  void EnqueueFollowupAction(std::unique_ptr<ToolRequest> action) override;
  void AddActorSurface(
      ActorSurfaceHandle actor_surface_handle,
      bool stop_task_on_detach,
      base::OnceCallback<void(mojom::ActionResultPtr)> callback) override;
  bool HasActorSurface(ActorSurfaceHandle actor_surface_handle) override;
  void RemoveActorSurface(ActorSurfaceHandle actor_surface_handle) override;
  base::WeakPtr<actor_login::ActionSequenceDelegate> GetActionSequenceDelegate()
      override;
  BeginDeferredActionCompletionCallback
  GetBeginDeferredActionCompletionCallback() override;
  void OnActionTargetFrameResolved(
      content::RenderFrameHost& target_frame) override;
  bool SupportsOffscreenTabCreation() const override;
  base::optional_ref<const origin_gating::TaskPolicyConfig>
  GetTaskPolicyConfig() const override;

  // actor_login::ActionSequenceDelegate:
  base::CallbackListSubscription RegisterActionSequenceEnded(
      base::OnceCallback<void(bool /*success*/)> callback) override;
  void OnFederatedLoginOutcome(actor_login::LoginStatusResult result) override;

  void AddWritableMainframeOrigins(
      const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins);

  // Callback invoked when ConfirmCrossOriginNavigation, which spawns an IPC to
  // the web client, receives its response.
  using NavigationDecisionCallback =
      base::OnceCallback<void(MayActOnUrlBlockReason)>;

  // Invokes `callback` with a value indicating how the given navigation should
  // be handled (proceed, cancel and ignore). This method must only be called on
  // the primary main frame or a prerendered main frame. `callback` will be
  // invoked after this function returns.
  void ShouldNavigationCommit(content::NavigationHandle& navigation_handle,
                              NavigationDecisionCallback callback);

  // Cancels all pending navigation gating checks, resolving their callbacks
  // with a negative decision (e.g., false or kTaskWentAway).
  void CancelPendingNavigations();

  static std::string StateToString(State state);

  void UserTakeover(mojom::ActionResultCode takeover_response_code,
                    base::OnceCallback<void(bool)> callback);

  void RunUserTakeoverCallbackIfExists(bool should_cancel);

  void set_user_take_over_result(
      std::optional<mojom::ActionResultCode> user_takeover_result) {
    user_takeover_result_ = user_takeover_result;
  }

  std::optional<mojom::ActionResultCode> user_take_over_result() const {
    return user_takeover_result_;
  }

  const base::flat_map<url::Origin, url::Origin>&
  GetAffiliatedOriginMapForTesting() const {
    return affiliated_origin_map_;
  }

  void AddObserver(StateObserver* observer);

  void RemoveObserver(StateObserver* observer);

  void DidUninterruptTask();

  void set_tool_invoke_callback_for_testing(base::OnceClosure callback) {
    tool_invoke_callback_for_testing_ = std::move(callback);
  }

  void set_tool_invoke_complete_callback_for_testing(
      base::OnceClosure callback) {
    tool_invoke_complete_callback_for_testing_ = std::move(callback);
  }

  State state() const { return state_; }

  const origin_gating::OriginGatingChecker& GetOriginGatingChecker() const;
  origin_gating::OriginGatingChecker& GetOriginGatingChecker();

  // Currently, navigations are generally forced to happen in the same tab (see
  // https://crbug.com/420669167 ). In some cases we need to drop this
  // restriction for certain tools to function.
  bool TabsCanOpenNewWebContents() const;

  // Returns true if this engine is currently invoking a tool request that
  // intercepts JavaScript dialogs on `web_contents`. Callers must still verify
  // the owning task is under actor control and check
  // `kActorInterceptJavaScriptDialogs`.
  bool IsInterceptingJavaScriptDialogs(
      const content::WebContents& web_contents) const;

  // origin_gating::OriginGatingChecker::Delegate
  void DoesOriginRequireUserConfirmation(
      origin_gating::GatingDecisionContext* context,
      const origin_gating::GateableEvent& event,
      DoesOriginRequireUserConfirmationCallback callback) const override;
  void EvaluateEnterprisePolicy(
      const GURL& destination,
      EvaluateEnterprisePolicyCallback callback) const override;
  void OnNoVerdict(origin_gating::GatingDecisionContext* context,
                   const origin_gating::GateableEvent& event,
                   bool requires_user_confirmation,
                   base::OnceCallback<void(NoVerdictResult)> callback) override;

  // Invalidated when `this` is destroyed.
  base::WeakPtr<ExecutionEngine> GetWeakPtr();

 protected:
  // Allow derived classes to use the natural constructors.
  explicit ExecutionEngine(
      ActorTask& owner_task,
      AllowedSchemes allowed_schemes = AllowedSchemes::kRequireHttpsOrHttp);

 private:
  class NewTabWebContentsObserver;

  origin_gating::OriginGatingService& GetOriginGatingService() const;
  origin_gating::OriginGatingChecker& GetOriginGatingCheckerInternal() const;

  void SetState(State state);

  // Performs safety checks for the current tool request. This is asynchronous.
  void SafetyChecksForExecutingTool();

  // Performs synchronous safety checks for the current ToolRequest. If
  // everything passes calls tool_controller_.Invoke().
  void DidFinishAsyncSafetyChecks(const url::Origin& committed_origin,
                                  mojom::ActionResultCode result_code);

  // Synchronously invokes the currently executing tool_request
  void InvokeCurrentToolRequest();

  // Called each time a new Tool is created and finishes Validate
  void PostToolCreate(mojom::ActionResultPtr result);
  // Called when the task delegate finishes `DidToolValidation()`.
  void PostDelegateToolValidation(
      std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry,
      mojom::ActionResultPtr result);
  void FinishedUiPreInvoke(mojom::ActionResultPtr result);
  void FinishedToolInvoke(ToolResult tool_result);
  void FinishToolInvokeWithDialogs(
      ToolResult tool_result,
      std::vector<InterceptedJavaScriptDialog> javascript_dialogs);
  void FinishedUiPostInvoke(ToolResultWithLatencyInfo execute_result,
                            mojom::ActionResultPtr ui_result);
  // Reports the completed request and starts the next one after the
  // `kActorBundleInterActionDelay` between bundled requests.
  void FinishedInterActionDelay(ToolResultWithLatencyInfo execute_result);

  ExecutionEngineDispatcher& CurrentDispatcher();
  const ExecutionEngineDispatcher& CurrentDispatcher() const;
  bool IsExecutingBaseDispatcher() const;
  bool IsExecutingNestedDispatcher() const;
  void ProcessNextFromDispatcher();
  // Starts the next ToolRequest by calling SafetyChecksForExecutingTool(). Must
  // only be called if there is a next ToolRequest.
  void StartExecutingNewRequest();
  // Records the per-action result metrics for the in-progress ToolRequest:
  // Action.ResultCode.PerAction always, and Action.ResultCode.AfterSkippedWait
  // if it started while a skipped stabilization wait was pending. Called
  // wherever a ToolRequest's result is reported to the dispatcher.
  void RecordToolRequestResultMetrics(const ToolResult& tool_result);
  void ReportResultAndStartNext(
      ToolResult tool_result,
      std::vector<InterceptedJavaScriptDialog> javascript_dialogs = {});
  void CompleteActCall(std::vector<ToolResultWithLatencyInfo> results);
  void RetryCompleteActCallWhenObservationSettled();

  // Processes the affiliation service results for the given `source_origin`.
  // and saves it into `affiliated_origin_map_`.
  void OnAffiliationsReceived(const url::Origin& source_origin,
                              base::OnceClosure affiliations_fetched,
                              const std::vector<affiliations::Facet>& results,
                              bool success);

  // Returns the ToolRequest that was last executed and is still in progress. It
  // is an error to call this when a ToolRequest is not in progress.
  const ToolRequest& GetInProgressToolRequest() const;

  // Returns the surface `request` validates against, looked up in this task's
  // profile. Returns null if the surface is gone or belongs to another profile.
  // `ActorSurfaceHandle::Get()` is profile-agnostic, so it must not be used to
  // resolve a handle from the client before the target has been validated.
  ActorSurface* GetSurfaceForValidation(const ToolRequest& request);

  // Returns the WebContents whose JavaScriptDialogInterceptor corresponds to
  // `request` when `request.InterceptsJavaScriptDialogs()` is true (its
  // explicit validation surface, or the task's most recently actuated surface
  // when `request` has no target surface), or nullptr otherwise.
  content::WebContents* GetWebContentsForDialogAttachment(
      const ToolRequest& request);

  // Clears `javascript_dialog_interception_contents_` and drains and returns
  // any JavaScript dialogs intercepted on it during the finishing request.
  std::vector<InterceptedJavaScriptDialog> TakeInterceptedJavaScriptDialogs();

  // Returns the deferred observation config and bundle-continuation callback
  // for the currently executing ToolRequest when `kActorStabilizeOncePerBundle`
  // is enabled, it can start or extend a bundle and another ToolRequest is
  // queued; returns `std::nullopt` if the current ToolRequest must wait
  // immediately.
  std::optional<ToolController::DeferredObservation> GetDeferredObservation()
      const;
  // Returns why the next queued tool request can't continue the observation
  // bundle for the given actor surface and target document, or `std::nullopt`
  // if it can. Returns `invoke_boundary_reason`, the reason found when the tool
  // was invoked, if set.
  std::optional<ActorBundleBoundaryReason> GetNextRequestBundleBoundaryReason(
      ActorSurfaceHandle actor_surface,
      content::WeakDocumentPtr target_document,
      std::optional<ActorBundleBoundaryReason> invoke_boundary_reason) const;

  void LogNavigationGating(const url::Origin& source,
                           base::optional_ref<const url::Origin> initiator,
                           const url::Origin& destination,
                           bool applied_gate) const;

  void OnComputedGatingDecision(
      NavigationDecisionCallback callback,
      std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry,
      const url::Origin& source_origin,
      const url::Origin& destination_origin,
      State initial_state,
      std::optional<url::Origin> initiator,
      origin_gating::GateableEvent::Type event_type,
      std::unique_ptr<origin_gating::GatingDecisionContext> context,
      origin_gating::GatingDecision decision);

  // Evaluates page-action gating on each of `origins` (the distinct origins of
  // a page action's ancestor frames that differ from the main frame's) as a dry
  // run, without blocking the action or prompting the user, and records the
  // outcome to UMA. `tool` is the tool performing the page action.
  void RunSubframeGatingDryRun(base::WeakPtr<content::WebContents> web_contents,
                               origin_gating::ClientTool tool,
                               std::set<url::Origin> origins);

  DeferredActionCompletionCallback BeginDeferredActionCompletion();
  void OnDeferredActionCompletionFinished(
      uint64_t expected_request_id,
      std::optional<mojom::ActionResultCode> failure_reason);

  // Called when the browser detects the actor needs to confirm a
  // client-side-initiated navigation to a novel origin.
  void HandleNavigationToNewOrigin(
      const url::Origin& destination,
      ukm::SourceId ukm_source_id,
      base::ScopedUmaHistogramTimer timer,
      base::OnceCallback<
          void(origin_gating::OriginGatingChecker::Delegate::NoVerdictResult)>
          callback);

  using NavigationConfirmationCallback =
      base::OnceCallback<void(webui::mojom::NavigationConfirmationResponsePtr)>;
  void SendNavigationConfirmationRequest(
      const url::Origin& destination,
      NavigationConfirmationCallback callback);

  void OnNavigationConfirmationDecision(
      const url::Origin& destination,
      ukm::SourceId ukm_source_id,
      base::ScopedUmaHistogramTimer timer,
      State engine_state,
      base::OnceCallback<void(bool)> callback,
      webui::mojom::NavigationConfirmationResponsePtr response);

  // Makes the web client confirm with the user that the actor is allowed to
  // navigate to this origin.
  void SendUserConfirmationDialogRequest(
      const url::Origin& destination,
      bool for_sensitive_origin,
      std::optional<base::ScopedUmaHistogramTimer> timer,
      base::OnceCallback<void(NoVerdictResult)> callback);
  void OnPromptUserToConfirmNavigationDecision(
      const url::Origin& destination,
      base::OnceCallback<void(bool)> callback,
      webui::mojom::UserConfirmationDialogResponsePtr response);

  ui::UiEventDispatcher& GetUiEventDispatcher();

  State state_ = State::kInit;

  // Owns `this`.
  const base::raw_ref<ActorTask> task_;

  // Allowed navigation schemes / origin gating policy.
  const AllowedSchemes allowed_schemes_ = AllowedSchemes::kRequireHttpsOrHttp;

  base::SafeRef<AggregatedJournal> journal_;

  // Created when task_ is set. Handles execution details for an individual tool
  // request.
  std::unique_ptr<ToolController> tool_controller_;
  std::unique_ptr<actor_login::ActorLoginService> actor_login_service_;
  std::unique_ptr<autofill::ActorFormFillingService>
      actor_form_filling_service_;
  std::unique_ptr<autofill::ActorOneTimeTokenFillingService>
      actor_one_time_token_filling_service_;

  base::flat_map<url::Origin, url::Origin> affiliated_origin_map_;

  // ExecutionEngine gets the next ToolRequest to run from a Dispatcher. This
  // allows bundling multiple ToolRequests into a single call to Act. A
  // dispatcher is simply a source of ToolRequests from which ExecutionEngine
  // can request GetNext (and feed back the invocation result before requesting
  // the next ToolRequest).
  //
  // Dispatchers are kept on a stack so that they can be nested. Certain
  // "composite" tools are implemented as a dispatcher, bundling together
  // multiple simple ToolRequests to implement more complex behaviors. When a
  // composite tool is executed its dispatcher is pushed onto the stack so it
  // becomes the new source of ToolRequests. When it completes it is popped off
  // the stack.
  //
  // The bottom of the stack is special: it is always a BaseDispatcher type
  // implemented by ExecutionEngine itself. It is used to wrap the incoming
  // vector<ToolRequests> that's provided to Act. When it is popped the call to
  // Act is completed.
  base::stack<std::unique_ptr<ExecutionEngineDispatcher>> dispatchers_;
  std::unique_ptr<ToolRequest> executing_request_;
  // Monotonically incremented whenever `executing_request_` changes, used to
  // associate deferred completions with the request that started them.
  uint64_t executing_request_id_ = 0;
  // Only set after `CompleteActCall` is invoked; needed because async
  // observation deferral there can require re-calling `CompleteActCall` on
  // completion or from cancellation.
  std::optional<std::vector<ToolResultWithLatencyInfo>> completed_results_;
  ActCallback act_callback_;

  base::TimeTicks current_request_start_time_;

  // The raw navigation ID of the page before the tool was invoked.
  int64_t pre_invoke_navigation_id_ = 0;

  // If set, the currently executing tool should be considered failed once it
  // completes.
  std::optional<mojom::ActionResultCode> external_tool_failure_reason_;

  // True while `CompleteActCall()` is draining a pending deferred observation.
  // Prevents `TabsCanOpenNewWebContents()` and `FailCurrentTool()` from
  // treating a tool as still in progress.
  bool is_settling_pending_observation_ = false;

  // Target WebContents of the in-progress tool request when it intercepts
  // JavaScript dialogs, pinned just before `tool_controller_->Invoke()` and
  // cleared when draining in `FinishedToolInvoke()` or cancelling in
  // `CancelOngoingAct()`. Interception is only active while this matches the
  // queried WebContents and `tool_controller_->IsInvoking()` is true.
  base::WeakPtr<content::WebContents> javascript_dialog_interception_contents_;

  // True if a skipped page-stabilization wait from an earlier ToolRequest in
  // the bundle was still pending when the in-progress ToolRequest started.
  bool tool_request_started_after_skipped_wait_ = false;

  // Number of ToolRequests in the current `Act()` call, including enqueued
  // follow-ups.
  size_t act_action_count_ = 0;

  // Manages the registration lifetime of this engine's OriginGatingChecker with
  // the OriginGatingService. Automatically unregisters the checker upon
  // destruction.
  std::unique_ptr<origin_gating::OriginGatingRegistration>
      origin_gating_registration_;

  TabObservationStrategy observation_strategy_;

  // For multi-step login, this is the credential that the user has chosen to
  // allow the actor to use. The key is the
  // `Credential::request_origin`.
  base::flat_map<url::Origin, CredentialWithPermission>
      user_selected_credentials_;

  base::OnceCallback<void(bool /*should_cancel*/)> user_takeover_callback_;
  std::optional<mojom::ActionResultCode> user_takeover_result_;

  base::ObserverList<StateObserver> observers_;

  base::OnceCallbackList<void(bool /*success*/)> act_sequence_ended_callbacks_;

  // If a tool finishes while the task is in a waiting state or while async
  // chooser content analysis is in flight, the finish callback and processing
  // are deferred until ready.
  base::OnceClosure deferred_finish_tool_invoke_;
  size_t pending_async_completions_ = 0;

  // Delays starting the next request in a bundle by
  // `kActorBundleInterActionDelay`.
  base::OneShotTimer inter_action_delay_timer_;

  // Run right after the current tool is invoked.
  base::OnceClosure tool_invoke_callback_for_testing_;

  base::OnceClosure tool_invoke_complete_callback_for_testing_;

  // Stores cancellation closures for all currently deferred navigations.
  base::OnceCallbackList<void()> pending_navigation_cancellations_;

  SEQUENCE_CHECKER(sequence_checker_);

  // Normally, a WeakPtrFactory only invalidates its WeakPtrs when the object is
  // destroyed. However, this class can invalidate WeakPtrs any time a new set
  // of ToolRequests is passed in. This effectively cancels any ongoing async
  // ToolRequests.
  base::WeakPtrFactory<ExecutionEngine> act_sequence_weak_ptr_factory_{this};

  // WeakPtrFactory for consumers that care about the lifetime of this instance,
  // rather than of a particular act sequence.
  base::WeakPtrFactory<ExecutionEngine> weak_ptr_factory_{this};
};

std::ostream& operator<<(std::ostream& o, const ExecutionEngine::State& s);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_EXECUTION_ENGINE_H_
