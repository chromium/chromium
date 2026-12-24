// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_engine.h"

#import <algorithm>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/check_deref.h"
#import "base/check_op.h"
#import "base/containers/fixed_flat_set.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/strings/string_util.h"
#import "base/strings/stringprintf.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "base/types/pass_key.h"
#import "components/actor/core/safety_list_manager.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/core/filters/optimization_hints_component_update_listener.h"
#import "components/origin_gating/core/decision_source.h"
#import "components/origin_gating/core/gateable_event.h"
#import "components/origin_gating/core/origin_gating_checker.h"
#import "components/origin_gating/core/origin_gating_configuration.h"
#import "components/origin_gating/core/origin_gating_registration.h"
#import "components/origin_gating/core/origin_gating_service.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_web_state_policy_decider.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_task_form_filling_handler.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_factory.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/tool_controller.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/metrics.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/actor_tool_utils.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/logging_util.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/profile_context_resolver.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_eligibility_utils.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"
#import "ios/web/public/web_state.h"
#import "net/base/mime_util.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace actor {

namespace {

constexpr origin_gating::GateableEventSet kRequestsAndPageActions = {
    origin_gating::GateableEvent::kNavigationRequest,
    origin_gating::GateableEvent::kPageAction};

// Returns whether the Optimization Hints component has finished loading.
bool IsOptimizationHintsComponentLoaded() {
  return optimization_guide::OptimizationHintsComponentUpdateListener::
      GetInstance()
          ->hints_component_info()
          .has_value();
}

// Blocks the event if Safe Browsing is disabled in `prefs`.
origin_gating::Decision BlockIfSafeBrowsingDisabled(
    const PrefService* prefs,
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event) {
  CHECK(prefs);
  return safe_browsing::IsSafeBrowsingEnabled(*prefs)
             ? origin_gating::Decision::kNoDecision
             : origin_gating::Decision::kBlocked;
}

// Returns whether `mime_type` is a structured data or script MIME type (JSON,
// XML, JavaScript, CSV/TSV) that the actor should not navigate to.
bool IsDangerousMimeType(std::string_view mime_type) {
  std::string parsed_mime;
  if (!net::ParseMimeType(mime_type, &parsed_mime, /*params=*/nullptr)) {
    return false;
  }
  const std::string mime_lower = base::ToLowerASCII(parsed_mime);

  static constexpr auto kBlockedTabularTypes =
      base::MakeFixedFlatSet<std::string_view>({
          "text/csv",
          "text/comma-separated-values",
          "text/tsv",
          "text/tab-separated-values",
      });

  // Matches WHATWG JavaScript MIME types
  // (https://html.spec.whatwg.org/#javascript-mime-type).
  static constexpr auto kJavascriptMimeTypes =
      base::MakeFixedFlatSet<std::string_view>({
          "application/ecmascript",
          "application/javascript",
          "application/x-ecmascript",
          "application/x-javascript",
          "text/ecmascript",
          "text/javascript",
          "text/javascript1.0",
          "text/javascript1.1",
          "text/javascript1.2",
          "text/javascript1.3",
          "text/javascript1.4",
          "text/javascript1.5",
          "text/jscript",
          "text/livescript",
          "text/x-ecmascript",
          "text/x-javascript",
      });

  if (kBlockedTabularTypes.contains(mime_lower) ||
      kJavascriptMimeTypes.contains(mime_lower)) {
    return true;
  }

  // Matches WHATWG JSON and XML MIME types
  // (https://mimesniff.spec.whatwg.org/#json-mime-type,
  // https://mimesniff.spec.whatwg.org/#xml-mime-type).
  return mime_lower == "application/json" || mime_lower == "text/json" ||
         mime_lower == "text/xml" || mime_lower == "application/xml" ||
         net::MatchesMimeType(
             "*+json", mime_lower,
             net::MimeTypeValidationLevel::kWildcardSlashAndTokens) ||
         net::MatchesMimeType(
             "*+xml", mime_lower,
             net::MimeTypeValidationLevel::kWildcardSlashAndTokens);
}

// Blocks page actions on a tab currently showing a security interstitial or
// network error page.
origin_gating::Decision BlockTabErrorDocument(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event) {
  // Context may be null in callers/tests that do not attach a target
  // `WebState`.
  if (!context) {
    return origin_gating::Decision::kNoDecision;
  }
  web::WebState* web_state =
      static_cast<const PageActionGatingContext*>(context)->web_state.get();
  if (!web_state) {
    return origin_gating::Decision::kNoDecision;
  }
  security_interstitials::IOSBlockingPageTabHelper* blocking_page_helper =
      security_interstitials::IOSBlockingPageTabHelper::FromWebState(web_state);
  if (blocking_page_helper && blocking_page_helper->GetCurrentBlockingPage()) {
    return origin_gating::Decision::kBlocked;
  }
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(web_state);
  if (actor_tab_helper && actor_tab_helper->is_showing_error_page()) {
    return origin_gating::Decision::kBlocked;
  }
  return origin_gating::Decision::kNoDecision;
}

// Timeout for per-frame DOM eligibility inspection during pre-execution checks.
constexpr base::TimeDelta kProtectedContentCheckTimeout = base::Seconds(1);

// Blocks navigations and page actions targeting provider-designated protected
// URLs or tabs with protected subframes.
origin_gating::Decision BlockProtectedUrl(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event) {
  if (ios::provider::IsProtectedUrl(event.destination())) {
    return origin_gating::Decision::kBlocked;
  }
  if (event.is_page_action() && context) {
    web::WebState* web_state =
        static_cast<const PageActionGatingContext*>(context)->web_state.get();
    if (HasProtectedUrlInWebState(web_state)) {
      return origin_gating::Decision::kBlocked;
    }
  }
  return origin_gating::Decision::kNoDecision;
}

// Stores `result.snapshot` on `page_context` and translates `result` into an
// origin-gating decision, failing closed if the context expired or was
// cancelled.
origin_gating::Decision OnProtectedPageContentEligibilityChecked(
    base::WeakPtr<PageActionGatingContext> page_context,
    PageContextEligibilityCheckResult result) {
  if (!page_context || page_context->is_cancelled) {
    return origin_gating::Decision::kBlocked;
  }
  page_context->eligibility_snapshot = std::move(result.snapshot);
  return result.is_eligible ? origin_gating::Decision::kNoDecision
                            : origin_gating::Decision::kBlocked;
}

// Blocks page actions when any frame in the target tab signals detachment
// during DOM inspection or fails native page-context eligibility for the
// active account.
void BlockProtectedPageContent(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event,
    base::OnceCallback<void(origin_gating::Decision)> callback) {
  if (!context) {
    std::move(callback).Run(origin_gating::Decision::kNoDecision);
    return;
  }
  auto* page_context = static_cast<PageActionGatingContext*>(context);
  if (page_context->is_cancelled) {
    std::move(callback).Run(origin_gating::Decision::kBlocked);
    return;
  }
  web::WebState* web_state = page_context->web_state.get();
  if (!web_state) {
    std::move(callback).Run(origin_gating::Decision::kNoDecision);
    return;
  }
  CheckWebStatePageContextEligibility(
      web_state, kProtectedContentCheckTimeout,
      base::BindOnce(&OnProtectedPageContentEligibilityChecked,
                     page_context->weak_ptr_factory.GetWeakPtr())
          .Then(std::move(callback)));
}

// Blocks navigation responses with dangerous MIME types (e.g., JSON, XML,
// JavaScript, CSV/TSV).
origin_gating::Decision BlockDangerousMimeType(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event) {
  // Context may be null in callers/tests that do not attach response metadata.
  if (!context) {
    return origin_gating::Decision::kNoDecision;
  }
  const auto* response_context =
      static_cast<const NavigationResponseGatingContext*>(context);
  return response_context->response_mime_type.transform(&IsDangerousMimeType)
                 .value_or(false)
             ? origin_gating::Decision::kBlocked
             : origin_gating::Decision::kNoDecision;
}

// Evaluates the destination against the Actor Safety List component data.
void EvaluateSafetyListPredicate(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event,
    base::OnceCallback<void(origin_gating::Decision)> callback) {
  actor::SafetyListManager* safety_list_manager =
      actor::SafetyListManager::GetInstance();
  if (!safety_list_manager) {
    std::move(callback).Run(origin_gating::Decision::kNoDecision);
    return;
  }

  const GURL& destination = event.destination();
  const GURL& effective_source = event.source() && !event.source()->is_empty()
                                     ? *event.source()
                                     : destination;
  safety_list_manager->Find(
      effective_source, destination,
      base::BindOnce([](actor::SafetyListManager::Decision decision) {
        switch (decision) {
          case actor::SafetyListManager::Decision::kAllow:
            return origin_gating::Decision::kAllowed;
          case actor::SafetyListManager::Decision::kBlock:
            return origin_gating::Decision::kBlocked;
          case actor::SafetyListManager::Decision::kNone:
            return origin_gating::Decision::kNoDecision;
        }
      }).Then(std::move(callback)));
}

// Returns the string representation of the ActorEngine::State.
std::string ActorEngineStateToString(ActorEngine::State state) {
  switch (state) {
    case ActorEngine::State::kUnknown:
      return "Unknown";
    case ActorEngine::State::kInit:
      return "Init";
    case ActorEngine::State::kPreExecutionChecks:
      return "PreExecutionChecks";
    case ActorEngine::State::kToolVerify:
      return "ToolVerify";
    case ActorEngine::State::kUiPreInvoke:
      return "UiPreInvoke";
    case ActorEngine::State::kToolInvoke:
      return "ToolInvoke";
    case ActorEngine::State::kUiPostInvoke:
      return "UiPostInvoke";
    case ActorEngine::State::kCompleted:
      return "Completed";
    case ActorEngine::State::kFailed:
      return "Failed";
  }
}

// Returns the string representation of the ActorEngine::EngineResult.
std::string EngineResultToString(ActorEngine::EngineResult result) {
  switch (result) {
    case ActorEngine::EngineResult::kUnknown:
      return "Unknown";
    case ActorEngine::EngineResult::kSuccess:
      return "Success";
    case ActorEngine::EngineResult::kFailed:
      return "Failed";
    case ActorEngine::EngineResult::kTimeout:
      return "Timeout";
    case ActorEngine::EngineResult::kCancelled:
      return "Cancelled";
  }
}

// TODO(crbug.com/503841160): Log the proper WebState URLs.
// Logs the start of the Act sequence to the journal.
void LogActStart(
    AggregatedJournal& journal,
    ActorTaskId task_id,
    const std::vector<std::unique_ptr<ActorToolRequest>>& actions) {
  std::vector<std::pair<std::string, std::string>> details;
  for (size_t i = 0; i < actions.size(); ++i) {
    std::string tool_name =
        actions[i] ? std::string(ActorActionCaseToToolName(
                                     actions[i]->action().action_case())
                                     .value_or("unknown tool"))
                   : "null tool";
    details.push_back({base::StringPrintf("Actions[%zu]", i), tool_name});
  }
  LogJournalEvent(journal, GURL(), task_id, "ExecutionEngine::Act", details);
}
// Returns the WebStateID for the target WebState of `action`, or an invalid
// WebStateID if `action` is null or has no target WebState.
web::WebStateID GetWebStateIDForAction(const ActorToolRequest* action) {
  if (!action) {
    return web::WebStateID();
  }
  return action->GetTargetWebStateId();
}

// Pre-approves explicit target origins (e.g. `NavigateAction` destinations) in
// `checker` before tool execution begins. `checker` may be null if
// `OriginGatingService` has already shut down.
void GrantAssociatedOrigins(
    origin_gating::OriginGatingChecker* checker,
    const std::vector<std::unique_ptr<ActorToolRequest>>& actions) {
  if (!checker) {
    return;
  }
  for (const std::unique_ptr<ActorToolRequest>& action : actions) {
    if (!action) {
      continue;
    }
    std::optional<url::Origin> maybe_origin = action->AssociatedOriginGrant();
    if (maybe_origin.has_value()) {
      checker->AllowNavigationTo(*maybe_origin, /*is_user_confirmed=*/false);
    }
  }
}

// Merges `followup`'s result into `target`. Preserves
// `requires_page_stabilization` via OR and keeps `target`'s message if
// `followup` succeeded without a non-empty message. A follow-up takeover
// request replaces `target`'s result directly without requiring stabilization.
void MergeActionResult(ActionResult& target, ActionResult followup) {
  if (followup.tool_result.requests_takeover()) {
    target.tool_result = std::move(followup.tool_result);
    return;
  }
  const ToolExecutionResult& followup_result = followup.tool_result;
  bool requires_page_stabilization =
      target.tool_result.requires_page_stabilization() ||
      followup_result.requires_page_stabilization();
  std::optional<std::string> message = target.tool_result.message();
  std::optional<std::string> followup_message = followup_result.message();
  if (!followup_result.IsOk() ||
      (followup_message.has_value() && !followup_message->empty())) {
    message = std::move(followup_message);
  }
  std::optional<InternalToolErrorCode> internal_code =
      followup_result.internal_code();
  if (internal_code.has_value()) {
    target.tool_result =
        ToolExecutionResult(followup_result.code(), *internal_code,
                            requires_page_stabilization, std::move(message));
  } else {
    target.tool_result =
        ToolExecutionResult(followup_result.code(), requires_page_stabilization,
                            std::move(message));
  }
}

// Returns whether `current_url` has the same origins as `gated_url`.
// `about:blank` is handled explicitly because `url::Origin::Create` generates
// a distinct opaque origin nonce on every call.
bool HasSameCommittedOrigin(const GURL& gated_url, const GURL& current_url) {
  if (gated_url.IsAboutBlank() && current_url.IsAboutBlank()) {
    return true;
  }
  return url::Origin::Create(gated_url).IsSameOriginWith(
      url::Origin::Create(current_url));
}

// Validates that `web_state` remained live on `gated_url`'s committed origin
// with no protected URLs, returning the failure code if execution must abort.
std::optional<mojom::ActionResultCode> ValidatePreExecutionWebState(
    web::WebState* web_state,
    const GURL& gated_url) {
  if (!web_state || web_state->IsBeingDestroyed()) {
    return mojom::ActionResultCode::kTabWentAway;
  }
  if (!HasSameCommittedOrigin(gated_url, web_state->GetLastCommittedURL())) {
    return mojom::ActionResultCode::kCrossOriginNavigation;
  }
  if (HasProtectedUrlInWebState(web_state)) {
    return mojom::ActionResultCode::kUrlBlocked;
  }
  return std::nullopt;
}

}  // namespace

ActorEngine::ActorEngine(ExecutionUpdatesDelegate* execution_updates_delegate,
                         ActorTask* owner_task)
    : state_(State::kInit),
      execution_updates_delegate_(execution_updates_delegate),
      owner_task_(&CHECK_DEREF(owner_task)),
      // `base::Unretained(owner_task_)` is safe because `owner_task_` owns
      // `this` (`ActorEngine`) and `origin_gating_delegate_`, so `owner_task_`
      // strictly outlives `origin_gating_delegate_`.
      origin_gating_delegate_(
          owner_task_->policy_checker(),
          owner_task_->profile_context_resolver().GetOptimizationGuideDecider(),
          base::BindRepeating(&IsOptimizationHintsComponentLoaded),
          base::BindRepeating(&ActorTask::ConfirmNavigationToOrigin,
                              base::Unretained(owner_task_)),
          base::BindRepeating(&ActorTask::RequestUserConfirmationForNavigation,
                              base::Unretained(owner_task_))),
      form_filling_handler_(ActorTaskFormFillingHandler::Create(
          base::PassKey<ActorEngine>(),
          owner_task_->GetJournal(),
          owner_task_->task_id(),
          owner_task_->profile_context_resolver().GetFaviconLoader())),
      tool_controller_(
          std::make_unique<ToolController>(/*tool_delegate=*/this)) {
  CHECK(execution_updates_delegate_);
  origin_gating::OriginGatingService* origin_gating_service =
      owner_task_->profile_context_resolver().GetOriginGatingService();
  CHECK(origin_gating_service);
  origin_gating_registration_ = origin_gating_service->CreateAndRegisterChecker(
      origin_gating_delegate_.GetWeakPtr(),
      CreateOriginGatingConfig(
          owner_task_->profile_context_resolver().GetPrefs()));
  CHECK(origin_gating_registration_);
}

ActorEngine::~ActorEngine() = default;

void ActorEngine::Act(std::vector<std::unique_ptr<ActorToolRequest>> actions,
                      ActCallback callback) {
  // TODO(crbug.com/503054406): Add guards for invalid start states.
  action_sequence_ = std::move(actions);
  completion_callback_ = std::move(callback);
  next_action_index_ = 0;
  action_results_.clear();
  pending_batch_failure_.reset();

  LogActStart(GetJournal(), GetTaskId(), action_sequence_);

  if (!action_sequence_.empty() && IsActorOriginGatingEnabled()) {
    GrantAssociatedOrigins(GetOriginGatingChecker(), action_sequence_);
  }

  ExecuteNextAction();
}

void ActorEngine::CancelOngoingAndPendingActions(
    ActorEngine::EngineResult reason) {
  weak_ptr_factory_.InvalidateWeakPtrs();
  CancelInFlightPageActionGating();
  deferred_finish_tool_invoke_.Reset();
  pending_batch_failure_.reset();
  action_sequence_.clear();

  tool_controller_->Cancel();

  SetState(State::kFailed);

  LogJournalEvent(GetJournal(), GURL(), GetTaskId(), "ExecutionEngine::Cancel",
                  {{"reason", EngineResultToString(reason)}});

  if (completion_callback_) {
    std::move(completion_callback_).Run(std::move(action_results_));
  }
}

void ActorEngine::FailCurrentTool(mojom::ActionResultCode reason) {
  CHECK_NE(reason, mojom::ActionResultCode::kOk);
  if (state_ != State::kToolInvoke) {
    return;
  }

  if (deferred_finish_tool_invoke_) {
    deferred_finish_tool_invoke_ = base::BindOnce(
        &ActorEngine::FinishedToolInvoke, weak_ptr_factory_.GetWeakPtr(),
        ActionResult(ToolExecutionResult(reason)));
    return;
  }

  tool_controller_->FailCurrentTool(reason);
}

void ActorEngine::FailActiveBatch(mojom::ActionResultCode reason) {
  CHECK_NE(reason, mojom::ActionResultCode::kOk);
  switch (state_) {
    case State::kUnknown:
    case State::kInit:
    case State::kCompleted:
    case State::kFailed:
      return;
    case State::kToolInvoke:
      // A tool result already queued or held for user input wins over a batch
      // failure. In that case only the next action, if any, should fail.
      pending_batch_failure_ = reason;
      if (!deferred_finish_tool_invoke_) {
        // TODO(crbug.com/587358758): Preserve the tool's result if execution
        // finished and `ToolController` is only waiting for page stability.
        tool_controller_->FailCurrentTool(reason);
      }
      return;
    case State::kPreExecutionChecks:
    case State::kToolVerify:
    case State::kUiPreInvoke:
    case State::kUiPostInvoke:
      break;
  }

  weak_ptr_factory_.InvalidateWeakPtrs();
  CancelInFlightPageActionGating();
  tool_controller_->Cancel();
  CompleteActions(ActionResult(ToolExecutionResult(reason)));
}

void ActorEngine::PauseOngoingActions() {
  tool_controller_->Pause();
}

void ActorEngine::DidUninterruptTask() {
  tool_controller_->Resume();
  if (deferred_finish_tool_invoke_) {
    // Post asynchronously rather than running inline so earlier queued tasks on
    // this sequence (such as delivering a navigation policy decision to WebKit)
    // execute before advancing to the next action.
    // `FlushDeferredFinishToolInvoke` re-checks that `owner_task_` is in
    // `kActing` in case another confirmation begins first.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActorEngine::FlushDeferredFinishToolInvoke,
                                  weak_ptr_factory_.GetWeakPtr()));
  }
}

void ActorEngine::FlushDeferredFinishToolInvoke() {
  if (deferred_finish_tool_invoke_ &&
      owner_task_->GetState() == ActorTaskState::kActing) {
    std::move(deferred_finish_tool_invoke_).Run();
  }
}

void ActorEngine::CancelInFlightPageActionGating() {
  if (in_flight_page_action_gating_context_) {
    in_flight_page_action_gating_context_->is_cancelled = true;
    in_flight_page_action_gating_context_.reset();
  }
}

#pragma mark - ToolDelegate

ActorTaskId ActorEngine::GetTaskId() const {
  CHECK(owner_task_);
  return owner_task_->task_id();
}

AggregatedJournal& ActorEngine::GetJournal() const {
  CHECK(owner_task_);
  return owner_task_->GetJournal();
}

ActorToolFactory& ActorEngine::GetToolFactory() const {
  CHECK(owner_task_);
  return owner_task_->GetToolFactory();
}

ActorTaskFormFillingHandler* ActorEngine::GetActorTaskFormFillingHandler() {
  return form_filling_handler_.get();
}

void ActorEngine::InterruptFromTool() {
  tool_controller_->PostTaskForActiveTool(base::BindOnce(
      &ActorEngine::DoInterruptFromTool, weak_ptr_factory_.GetWeakPtr()));
}

void ActorEngine::UninterruptFromTool() {
  tool_controller_->PostTaskForActiveTool(base::BindOnce(
      &ActorEngine::DoUninterruptFromTool, weak_ptr_factory_.GetWeakPtr()));
}

bool ActorEngine::IsWindowIdValid(int32_t window_id) {
  CHECK(owner_task_);
  return owner_task_->IsWindowIdValid(window_id);
}

web::WebState* ActorEngine::InsertWebState(
    int32_t window_id,
    const web::NavigationManager::WebLoadParams& load_params,
    bool in_background) {
  CHECK(owner_task_);
  return owner_task_->InsertWebState(window_id, load_params, in_background);
}

void ActorEngine::EnqueueFollowupAction(
    std::unique_ptr<ActorToolRequest> action) {
  CHECK(action);
  CHECK(state_ == State::kToolVerify || state_ == State::kUiPreInvoke ||
        state_ == State::kToolInvoke || state_ == State::kUiPostInvoke);
  CHECK_GT(next_action_index_, 0ul);
  CHECK_LE(next_action_index_, action_sequence_.size());
  action->SetAsFollowup(base::PassKey<ActorEngine>());
  action_sequence_.insert(action_sequence_.begin() + next_action_index_,
                          std::move(action));
}

origin_gating::CheckerId ActorEngine::GetOriginGatingCheckerId() const {
  return origin_gating_registration_->id();
}

origin_gating::OriginGatingChecker* ActorEngine::GetOriginGatingChecker() {
  return origin_gating_registration_->service().GetChecker(
      origin_gating_registration_->id());
}

#pragma mark - Private

// static
origin_gating::OriginGatingConfiguration ActorEngine::CreateOriginGatingConfig(
    const PrefService* prefs) {
  CHECK(prefs);
  return origin_gating::OriginGatingConfiguration(
      /*predicates=*/
      {
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::CustomPredicate(
                  base::BindRepeating(&BlockTabErrorDocument),
                  ActorCustomPredicate::kTabErrorDocument),
              /*applicable_events=*/
              {origin_gating::GateableEvent::kPageAction}),
          // Evaluate protected URL and page-content checks ahead of
          // `kAllowAboutBlank` and `kCacheWithUserConfirmation` so
          // `about:blank` frames inheriting protected origins or cached origins
          // cannot bypass them.
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::CustomPredicate(
                  base::BindRepeating(&BlockProtectedUrl),
                  ActorCustomPredicate::kProtectedUrl),
              /*applicable_events=*/origin_gating::GateableEventSet::All()),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::CustomPredicate(
                  base::BindRepeating(&BlockProtectedPageContent),
                  ActorCustomPredicate::kProtectedPageContent),
              /*applicable_events=*/
              {origin_gating::GateableEvent::kPageAction}),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::DecisionSource::kAllowHttpLocalhost,
              /*applicable_events=*/
              {origin_gating::GateableEvent::kNavigationRequest}),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::DecisionSource::kAllowAboutBlank,
              kRequestsAndPageActions),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::DecisionSource::kRequireHttpsOrHttp,
              /*applicable_events=*/
              {origin_gating::GateableEvent::kNavigationRequest}),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::DecisionSource::
                  kRequireHttpsOrLocalhost,
              /*applicable_events=*/
              {origin_gating::GateableEvent::kPageAction}),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::DecisionSource::
                  kForbidNonLocalhostIpAddress,
              kRequestsAndPageActions),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::CustomPredicate(
                  // `prefs` is owned by `ProfileIOS` and outlives the
                  // checker, which is unregistered in `~ActorEngine()`.
                  base::BindRepeating(&BlockIfSafeBrowsingDisabled,
                                      base::Unretained(prefs)),
                  ActorCustomPredicate::kSafeBrowsing),
              kRequestsAndPageActions),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::CustomPredicate(
                  base::BindRepeating(&BlockDangerousMimeType),
                  ActorCustomPredicate::kDangerousMimeType),
              /*applicable_events=*/
              {origin_gating::GateableEvent::kNavigationResponse}),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::DecisionSource::kEnterprisePolicy,
              /*events=*/
              {origin_gating::GateableEvent::kNavigationResponse,
               origin_gating::GateableEvent::kPageAction}),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::CustomPredicate(
                  base::BindRepeating(&EvaluateSafetyListPredicate),
                  ActorCustomPredicate::kSafetyList),
              /*events=*/
              {// Gate navigations to prevent the actor from navigating to
               // unapproved or dangerous destinations.
               origin_gating::GateableEvent::kNavigationResponse,
               // Gate user/actor page interactions (clicks, from inputs,
               // etc.) within the loaded page.
               origin_gating::GateableEvent::kPageAction}),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::DecisionSource::
                  kCacheWithUserConfirmation,
              /*events=*/origin_gating::GateableEventSet::All()),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::DecisionSource::kAllowSameOrigin,
              /*events=*/
              {origin_gating::GateableEvent::kNavigationResponse}),
          origin_gating::PredicateConfiguration(
              /*predicate=*/origin_gating::DecisionSource::
                  kCacheWithoutUserConfirmation,
              /*events=*/
              {origin_gating::GateableEvent::kNavigationResponse}),
      },
      origin_gating::OriginGatingConfiguration::CacheScope::kOrigin);
}

void ActorEngine::IsAcceptableNavigationDestination(
    const GURL& url,
    ToolExecutionCallback callback) {
  if (!IsActorOriginGatingForExplicitNavigationEnabled()) {
    std::move(callback).Run(ToolExecutionResult::Ok());
    return;
  }

  origin_gating::OriginGatingChecker* checker = GetOriginGatingChecker();
  if (!checker) {
    std::move(callback).Run(ToolExecutionResult(
        InternalToolErrorCode::kExecutionMissingDependencies));
    return;
  }

  checker->ComputeGatingDecision(
      std::make_unique<origin_gating::GatingDecisionContext>(),
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL(), .destination = url}),
      base::BindOnce(&ActorEngine::OnNavigationDestinationGatingDecision,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void ActorEngine::OnNavigationDestinationGatingDecision(
    ToolExecutionCallback callback,
    std::unique_ptr<origin_gating::GatingDecisionContext> context,
    origin_gating::GatingDecision decision) {
  if (!decision.is_allowed) {
    std::move(callback).Run(ToolExecutionResult(
        mojom::ActionResultCode::kTriggeredNavigationBlocked));
    return;
  }
  std::move(callback).Run(ToolExecutionResult::Ok());
}

void ActorEngine::ExecuteNextAction() {
  if (next_action_index_ >= action_sequence_.size()) {
    CompleteActions(ActionResult(ToolExecutionResult::Ok()));
    return;
  }

  next_action_index_++;

  if (pending_batch_failure_) {
    CompleteActions(ActionResult(ToolExecutionResult(*pending_batch_failure_)));
    return;
  }

  SetState(State::kPreExecutionChecks);
  const ActorToolRequest* action =
      action_sequence_[InProgressActionIndex()].get();
  if (action && action->RequiresUrlCheckInCurrentTab() &&
      IsActorOriginGatingEnabled()) {
    base::expected<ProfileContextResolver::TabResolutionResult,
                   ToolExecutionResult>
        tab_resolution = owner_task_->profile_context_resolver().ResolveTab(
            action->GetTargetWebStateId().identifier());
    if (!tab_resolution.has_value() || !tab_resolution->web_state) {
      CompleteActions(ActionResult(
          ToolExecutionResult(mojom::ActionResultCode::kTabWentAway)));
      return;
    }

    base::WeakPtr<web::WebState> web_state = tab_resolution->web_state;
    origin_gating::OriginGatingChecker* checker = GetOriginGatingChecker();
    if (!checker) {
      CompleteActions(ActionResult(ToolExecutionResult(
          InternalToolErrorCode::kExecutionMissingDependencies)));
      return;
    }
    const GURL gated_url = web_state->GetLastCommittedURL();
    auto page_context = std::make_unique<PageActionGatingContext>(web_state);
    in_flight_page_action_gating_context_ =
        page_context->weak_ptr_factory.GetWeakPtr();
    checker->ComputeGatingDecision(
        std::move(page_context),
        origin_gating::GateableEvent(origin_gating::PageActionEvent{
            .destination = web_state->GetLastCommittedURL(),
            .tool = origin_gating::ClientTool(action->GetToolType())}),
        base::BindOnce(&ActorEngine::OnPreExecutionGatingDecision,
                       weak_ptr_factory_.GetWeakPtr(), web_state, gated_url));
    return;
  }

  OnPreExecutionChecksComplete();
}

void ActorEngine::UiPreInvoke() {
  SetState(State::kUiPreInvoke);

  const ActorToolRequest* action =
      action_sequence_[InProgressActionIndex()].get();
  if (!action) {
    FinishedUiPreInvoke(ActionResult(
        ToolExecutionResult(mojom::ActionResultCode::kToolUnknown)));
    return;
  }

  execution_updates_delegate_->OnWillExecuteTool(
      action->GetToolType(), GetWebStateIDForAction(action));

  FinishedUiPreInvoke(ActionResult(ToolExecutionResult::Ok()));
}

void ActorEngine::SetState(State new_state) {
  // TODO(crbug.com/503841160): Log the proper WebState URLs.
  LogJournalEvent(GetJournal(), GURL(), GetTaskId(),
                  "ExecutionEngine::StateChange",
                  {{"current_state", ActorEngineStateToString(state_)},
                   {"new_state", ActorEngineStateToString(new_state)}});
  state_ = new_state;
}

void ActorEngine::FinishedUiPreInvoke(ActionResult result) {
  if (!result.tool_result.IsOk()) {
    CompleteActions(std::move(result));
    return;
  }

  SetState(State::kToolVerify);
  const ActorToolRequest* action =
      action_sequence_[InProgressActionIndex()].get();
  tool_controller_->CreateToolAndValidate(
      *action, base::BindOnce(&ActorEngine::OnToolValidationComplete,
                              weak_ptr_factory_.GetWeakPtr()));
}

void ActorEngine::OnToolValidationComplete(ToolExecutionResult result) {
  SetState(State::kToolInvoke);
  if (!result.IsOk()) {
    OnToolExecutionComplete(std::move(result));
    return;
  }
  LogToolExecutionResult(
      GetJournal(), GURL(), GetTaskId(),
      /*event_name=*/
      base::StringPrintf("CreateTool #%zu", InProgressActionIndex()), result,
      /*success_details_key=*/"ActorEngine::FinishedUiPreInvoke");

  tool_controller_->Invoke(base::BindOnce(&ActorEngine::OnToolExecutionComplete,
                                          weak_ptr_factory_.GetWeakPtr()));
}

void ActorEngine::OnToolExecutionComplete(ToolExecutionResult result) {
  // Release any wait on the user still held by the completed tool.
  owner_task_->UninterruptForTool(base::PassKey<ActorEngine>());
  FinishedToolInvoke(ActionResult(result));
}

void ActorEngine::FinishedToolInvoke(ActionResult result) {
  if (owner_task_->GetState() == ActorTaskState::kWaitingOnUser) {
    deferred_finish_tool_invoke_ =
        base::BindOnce(&ActorEngine::FinishedToolInvoke,
                       weak_ptr_factory_.GetWeakPtr(), std::move(result));
    return;
  }

  bool success = result.tool_result.IsOk();

  if (!success) {
    CompleteActions(std::move(result));
    return;
  }

  const ActorToolRequest* current_action =
      action_sequence_[InProgressActionIndex()].get();
  if (current_action && current_action->IsFollowup()) {
    CHECK(!action_results_.empty());
    MergeActionResult(action_results_.back(), std::move(result));
  } else {
    action_results_.push_back(std::move(result));
  }

  SetState(State::kUiPostInvoke);
  FinishedUiPostInvoke(ActionResult(ToolExecutionResult::Ok()));
}

void ActorEngine::FinishedUiPostInvoke(ActionResult result) {
  if (!result.tool_result.IsOk()) {
    CompleteActions(std::move(result));
    return;
  }
  ExecuteNextAction();
}

void ActorEngine::CompleteActions(ActionResult result) {
  bool success = result.tool_result.IsOk();
  if (!success &&
      (state_ == State::kPreExecutionChecks || state_ == State::kUiPreInvoke)) {
    RecordActionResultCode(result.tool_result.code());
  }

  // Successful tool results are already appended in `FinishedToolInvoke`,
  // therefore only record/overwrite the result if it is a failure.
  if (!success) {
    size_t result_index = GetResultIndexForAction(InProgressActionIndex());
    if (action_results_.size() == result_index) {
      // This is the first result for the current action, append to results
      // vector.
      action_results_.push_back(std::move(result));
    } else if (action_results_.size() > result_index) {
      // A result was already recorded for this action (e.g. a post-invoke
      // failure or a follow-up action failure). Merge the failure into it.
      MergeActionResult(action_results_[result_index], std::move(result));
    }
  }

  SetState(success ? State::kCompleted : State::kFailed);

  pending_batch_failure_.reset();
  action_sequence_.clear();

  if (completion_callback_) {
    std::move(completion_callback_).Run(std::move(action_results_));
  }
}

size_t ActorEngine::InProgressActionIndex() const {
  CHECK_GT(next_action_index_, 0ul);
  return next_action_index_ - 1;
}

size_t ActorEngine::GetResultIndexForAction(size_t action_index) const {
  CHECK_LT(action_index, action_sequence_.size());
  size_t original_count = std::count_if(
      action_sequence_.begin(), action_sequence_.begin() + action_index + 1,
      [](const std::unique_ptr<ActorToolRequest>& action) {
        return !action || !action->IsFollowup();
      });
  // At least the first action could not be a follow up.
  CHECK_GT(original_count, 0ul);
  return original_count - 1;
}

void ActorEngine::OnPreExecutionGatingDecision(
    base::WeakPtr<web::WebState> web_state,
    const GURL& gated_url,
    std::unique_ptr<origin_gating::GatingDecisionContext> context,
    origin_gating::GatingDecision decision) {
  in_flight_page_action_gating_context_.reset();

  if (std::optional<mojom::ActionResultCode> error =
          ValidatePreExecutionWebState(web_state.get(), gated_url)) {
    CompleteActions(ActionResult(ToolExecutionResult(*error)));
    return;
  }

  const auto* page_context =
      static_cast<const PageActionGatingContext*>(context.get());
  if (!decision.is_allowed || !page_context ||
      !page_context->eligibility_snapshot.has_value() ||
      GetActiveAccountEmailForWebState(web_state.get()) !=
          page_context->eligibility_snapshot->account_email) {
    CompleteActions(ActionResult(
        ToolExecutionResult(mojom::ActionResultCode::kUrlBlocked)));
    return;
  }

  const PageContextEligibilitySnapshot& snapshot =
      *page_context->eligibility_snapshot;
  if (page_context->did_prompt_user ||
      HasWebStateEligibilitySnapshotChanged(web_state.get(), snapshot)) {
    CheckWebStatePageContextEligibility(
        web_state.get(), kProtectedContentCheckTimeout,
        base::BindOnce(&ActorEngine::OnPreExecutionContentRecheckComplete,
                       weak_ptr_factory_.GetWeakPtr(), web_state, gated_url));
    return;
  }
  if (HasUninspectedIneligibleUrlInWebState(web_state.get(), snapshot)) {
    CompleteActions(ActionResult(
        ToolExecutionResult(mojom::ActionResultCode::kUrlBlocked)));
    return;
  }

  OnPreExecutionChecksComplete();
}

void ActorEngine::OnPreExecutionContentRecheckComplete(
    base::WeakPtr<web::WebState> web_state,
    const GURL& gated_url,
    PageContextEligibilityCheckResult result) {
  if (std::optional<mojom::ActionResultCode> error =
          ValidatePreExecutionWebState(web_state.get(), gated_url)) {
    CompleteActions(ActionResult(ToolExecutionResult(*error)));
    return;
  }

  // Fail closed if recheck blocked or uninspected/shifted state (including
  // account drift) occurred while JS ran.
  if (!result.is_eligible ||
      HasUninspectedIneligibleUrlInWebState(web_state.get(), result.snapshot) ||
      HasWebStateEligibilitySnapshotChanged(web_state.get(), result.snapshot)) {
    CompleteActions(ActionResult(
        ToolExecutionResult(mojom::ActionResultCode::kUrlBlocked)));
    return;
  }

  OnPreExecutionChecksComplete();
}

void ActorEngine::OnPreExecutionChecksComplete() {
  // TODO(crbug.com/503072595): Add tool verification before UI pre-invoke.
  UiPreInvoke();
}

void ActorEngine::DoInterruptFromTool() {
  CHECK(owner_task_);
  owner_task_->InterruptForTool(base::PassKey<ActorEngine>());
}

void ActorEngine::DoUninterruptFromTool() {
  CHECK(owner_task_);
  owner_task_->UninterruptForTool(base::PassKey<ActorEngine>());
}

void ActorEngine::AddWritableMainframeOrigins(
    const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins) {
  if (added_writable_mainframe_origins.empty() ||
      !IsActorOriginGatingEnabled()) {
    return;
  }
  if (origin_gating::OriginGatingChecker* checker = GetOriginGatingChecker()) {
    checker->AllowNavigationTo(added_writable_mainframe_origins);
  }
}

}  // namespace actor
