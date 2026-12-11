// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ai_prototyping/ttc/model/tools/ttc_actuation_handler.h"

#import <UIKit/UIKit.h>
#import <stdint.h>

#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/sequence_checker.h"
#import "base/strings/strcat.h"
#import "base/strings/string_util.h"
#import "base/strings/to_string.h"
#import "base/types/expected.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/sessions/core/session_id.h"
#import "components/ttc/app/public/tool_types.h"
#import "ios/chrome/browser/ai_prototyping/ttc/model/tools/ttc_actuation_data_types.h"
#import "ios/chrome/browser/ai_prototyping/ttc/model/tools/ttc_tool_definitions.h"
#import "ios/chrome/browser/ai_prototyping/ttc/model/tools/ttc_tool_validator.h"
#import "ios/chrome/browser/ai_prototyping/ttc/model/ttc_journal.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_browser_agent.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_lifecycle_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/actor_browser_utils.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/actor_tool_utils.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/browser_util.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"
#import "url/gurl.h"

namespace {

// Journal event name for tool actuation execution.
constexpr char kActuationExecuteEventName[] = "ActuationExecute";

// Fraction of the active viewport dimension scrolled for `"page"` granularity.
constexpr float kPageScrollViewportFraction = 0.8f;

// Internal title used when creating the session's Actor task; not surfaced in
// user-facing UI.
constexpr char kTtcTaskTitle[] = "TTC Session";

// Argument key for the target URL in `open_url`.
constexpr char kUrlKey[] = "url";

// Returns the regular `Browser` owning `web_state`, or `nullptr` if
// `web_state` is null or not attached to a regular browser.
Browser* GetBrowserForWebState(web::WebState* web_state) {
  if (!web_state) {
    return nullptr;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state->GetBrowserState());
  if (!profile) {
    return nullptr;
  }
  BrowserAndIndex browser_and_index = actor::FindBrowserAndIndexFromProfile(
      profile, web_state->GetUniqueIdentifier(), /*include_incognito=*/false);
  return browser_and_index.browser;
}

// Resolves the regular `Browser` to target from `browser`, falling back to the
// regular `Browser` owning `target_web_state`. Returns `nullptr` if neither
// identifies a regular browser.
Browser* ResolveRegularBrowser(Browser* browser,
                               web::WebState* target_web_state) {
  if (browser && browser->type() == Browser::Type::kRegular) {
    return browser;
  }
  return GetBrowserForWebState(target_web_state);
}

// Returns the `SessionID` of `browser` when it is a regular `Browser` with an
// attached `ActorBrowserAgent`, or an invalid `SessionID` otherwise.
SessionID GetBrowserId(Browser* browser) {
  if (!browser || browser->type() != Browser::Type::kRegular) {
    return SessionID::InvalidValue();
  }
  ActorBrowserAgent* agent = ActorBrowserAgent::FromBrowser(browser);
  return agent ? agent->browser_id() : SessionID::InvalidValue();
}

// Returns whether `action` requires a non-null `target_web_state` when
// dispatched through TTC.
bool ActionRequiresTargetWebState(
    const optimization_guide::proto::Action& action) {
  return action.action_case() != optimization_guide::proto::Action::kCreateTab;
}

// Sets `tab_id` on `sub_action` if not already explicitly populated.
template <typename SubAction>
void SetTabIdIfUnset(SubAction* sub_action, int32_t tab_id) {
  if (!sub_action->has_tab_id()) {
    sub_action->set_tab_id(tab_id);
  }
}

// Injects the current tab ID, window ID, and viewport-derived scroll distance
// into `action` if not already explicitly specified by the action.
void InjectDataIntoAction(optimization_guide::proto::Action& action,
                          web::WebState* web_state,
                          SessionID window_id) {
  web::WebStateID web_state_id =
      web_state ? web_state->GetUniqueIdentifier() : web::WebStateID();
  if (web_state_id.valid()) {
    int32_t tab_id = web_state_id.identifier();
    switch (action.action_case()) {
      case optimization_guide::proto::Action::kNavigate:
        SetTabIdIfUnset(action.mutable_navigate(), tab_id);
        break;
      case optimization_guide::proto::Action::kClick:
        SetTabIdIfUnset(action.mutable_click(), tab_id);
        break;
      case optimization_guide::proto::Action::kBack:
        SetTabIdIfUnset(action.mutable_back(), tab_id);
        break;
      case optimization_guide::proto::Action::kForward:
        SetTabIdIfUnset(action.mutable_forward(), tab_id);
        break;
      case optimization_guide::proto::Action::kSelect:
        SetTabIdIfUnset(action.mutable_select(), tab_id);
        break;
      case optimization_guide::proto::Action::kDragAndRelease:
        SetTabIdIfUnset(action.mutable_drag_and_release(), tab_id);
        break;
      case optimization_guide::proto::Action::kType:
        SetTabIdIfUnset(action.mutable_type(), tab_id);
        break;
      case optimization_guide::proto::Action::kWait:
        if (!action.wait().has_observe_tab_id()) {
          action.mutable_wait()->set_observe_tab_id(tab_id);
        }
        break;
      case optimization_guide::proto::Action::kScroll: {
        optimization_guide::proto::ScrollAction* scroll_action =
            action.mutable_scroll();
        SetTabIdIfUnset(scroll_action, tab_id);
        // When `scroll_page` uses `"page"` granularity, `TtcToolValidator`
        // leaves `distance` unset so it can be computed from 80% of the active
        // viewport dimension. If the view is unattached or zero-sized,
        // `distance` is left unset so `ScrollTool::Validate` rejects the
        // action with `kArgumentsInvalid`.
        if (!scroll_action->has_distance()) {
          const CGSize viewport_size = web_state->GetView().bounds.size;
          const optimization_guide::proto::ScrollAction::ScrollDirection dir =
              scroll_action->direction();
          const CGFloat dimension =
              (dir == optimization_guide::proto::ScrollAction::LEFT ||
               dir == optimization_guide::proto::ScrollAction::RIGHT)
                  ? viewport_size.width
                  : viewport_size.height;
          if (dimension > 0.0) {
            scroll_action->set_distance(static_cast<float>(dimension) *
                                        kPageScrollViewportFraction);
          }
        }
        break;
      }
      case optimization_guide::proto::Action::kScrollTo:
        SetTabIdIfUnset(action.mutable_scroll_to(), tab_id);
        break;
      case optimization_guide::proto::Action::kAttemptLogin:
        SetTabIdIfUnset(action.mutable_attempt_login(), tab_id);
        break;
      case optimization_guide::proto::Action::kAttemptFormFilling:
        SetTabIdIfUnset(action.mutable_attempt_form_filling(), tab_id);
        break;
      case optimization_guide::proto::Action::kCloseTab:
        SetTabIdIfUnset(action.mutable_close_tab(), tab_id);
        break;
      case optimization_guide::proto::Action::kActivateTab:
        SetTabIdIfUnset(action.mutable_activate_tab(), tab_id);
        break;
      default:
        break;
    }
  }

  if (window_id.is_valid() &&
      action.action_case() == optimization_guide::proto::Action::kCreateTab &&
      !action.create_tab().has_window_id()) {
    action.mutable_create_tab()->set_window_id(window_id.id());
  }
}

// Completes `async_entry` with `result_code` and `error_message`.
void EndActuationAsyncEntry(
    std::unique_ptr<TTCJournal::PendingAsyncEntry> async_entry,
    actor::mojom::ActionResultCode result_code,
    std::string_view error_message) {
  if (!async_entry) {
    return;
  }
  TTCJournalDetailsBuilder details;
  details.Add("result_code", static_cast<int64_t>(result_code));
  if (result_code == actor::mojom::ActionResultCode::kOk) {
    details.SetSummary("Tool finished: ok");
  } else {
    std::string error = error_message.empty() ? base::ToString(result_code)
                                              : std::string(error_message);
    details.SetSummary(base::StrCat({"Tool finished: ", error}))
        .AddError(error);
  }
  async_entry->EndEntry(std::move(details).Build());
}

// Completes `async_entry` as cancelled.
void CancelActuationAsyncEntry(
    std::unique_ptr<TTCJournal::PendingAsyncEntry> async_entry) {
  if (!async_entry) {
    return;
  }
  async_entry->EndEntry(TTCJournalDetailsBuilder()
                            .SetSummary("Tool finished: cancelled")
                            .Add("result", "cancelled")
                            .Build());
}

}  // namespace

// Default intervention delegate and task lifecycle observer for TTC tasks.
@interface TtcTaskInterventionHandler
    : NSObject <ActorTaskInterventionDelegate, ActorTaskLifecycleObserver>

- (instancetype)initWithTaskStoppedCallback:
    (base::RepeatingCallback<void(actor::ActorTaskId)>)callback
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@end

#pragma mark - Initializers

TtcActuationHandler::TtcActuationHandler(actor::ActorService* actor_service)
    : actor_service_(actor_service) {
  intervention_delegate_ = [[TtcTaskInterventionHandler alloc]
      initWithTaskStoppedCallback:base::BindRepeating(
                                      &TtcActuationHandler::OnTaskStopped,
                                      weak_ptr_factory_.GetWeakPtr())];
  if (actor_service_) {
    actor_service_->AddTaskLifecycleObserver(intervention_delegate_);
  }
}

TtcActuationHandler::~TtcActuationHandler() {
  Disconnect();
}

#pragma mark - Properties

TTCJournal* TtcActuationHandler::journal() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return journal_.get();
}

void TtcActuationHandler::set_journal(TTCJournal* journal) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  journal_ = journal ? journal->GetWeakPtr() : nullptr;
}

void TtcActuationHandler::SetCloseSessionCallback(
    base::RepeatingClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  close_session_callback_ = std::move(callback);
}

#pragma mark - Teardown

void TtcActuationHandler::Disconnect() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  weak_ptr_factory_.InvalidateWeakPtrs();
  TtcTaskInterventionHandler* intervention_delegate =
      std::exchange(intervention_delegate_, nil);
  close_session_callback_.Reset();

  actor::ActorTaskId task_id = std::exchange(task_id_, actor::ActorTaskId());
  actor::ActorService* actor_service = std::exchange(actor_service_, nullptr);
  ActuationCallback callback = std::move(active_callback_);
  CancelActuationAsyncEntry(std::move(active_async_entry_));
  journal_.reset();

  if (actor_service) {
    actor_service->RemoveTaskLifecycleObserver(intervention_delegate);
    if (!task_id.is_null()) {
      actor_service->StopTask(task_id,
                              actor::ActorTaskStoppedReason::kShutdown);
    }
  }

  if (callback) {
    std::move(callback).Run(ttc::ToolResponse::Error(
        actor::mojom::ActionResultCode::kExecutorDestroyed));
  }
}

#pragma mark - Public Actuation

void TtcActuationHandler::ProcessToolCall(const ttc::ToolRequest& tool_request,
                                          web::WebState* target_web_state,
                                          Browser* browser,
                                          ActuationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);

  if (tool_request.name == ttc::kToolCloseSession) {
    CloseSession(std::move(callback));
    return;
  }

  if (TtcToolValidator::IsOpenUrlInNewTab(tool_request)) {
    OpenUrlInNewTab(tool_request, target_web_state, browser,
                    std::move(callback));
    return;
  }

  auto request = TtcToolValidator::CreateActuationRequest(tool_request);
  if (!request.has_value()) {
    actor::mojom::ActionResultCode code =
        request.error() == ttc::kErrorMessageUnknownTool
            ? actor::mojom::ActionResultCode::kToolUnknown
            : actor::mojom::ActionResultCode::kArgumentsInvalid;
    FailWithError(std::move(callback), code, request.error());
    return;
  }

  DispatchActuationRequest(*request, target_web_state, browser,
                           std::move(callback));
}

void TtcActuationHandler::DispatchActuationRequest(
    const TtcActuationRequest& request,
    web::WebState* target_web_state,
    Browser* browser,
    ActuationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);

  if (!actor_service_) {
    FailWithError(std::move(callback),
                  actor::mojom::ActionResultCode::kTaskWentAway);
    return;
  }

  if (target_web_state) {
    web::BrowserState* browser_state = target_web_state->GetBrowserState();
    if (!browser_state || browser_state->IsOffTheRecord()) {
      FailWithError(std::move(callback),
                    actor::mojom::ActionResultCode::kTabWentAway);
      return;
    }
  }

  if (request.action_protos.empty()) {
    FailWithError(std::move(callback),
                  actor::mojom::ActionResultCode::kEmptyActionSequence);
    return;
  }

  if (active_callback_) {
    FailWithError(
        std::move(callback),
        actor::mojom::ActionResultCode::kExecutionEngineExistingAction);
    return;
  }

  SessionID window_id =
      GetBrowserId(ResolveRegularBrowser(browser, target_web_state));
  std::vector<optimization_guide::proto::Action> actions;
  actions.reserve(request.action_protos.size());

  for (const std::string& proto_bytes : request.action_protos) {
    optimization_guide::proto::Action action;
    if (!action.ParseFromString(proto_bytes)) {
      FailWithError(std::move(callback),
                    actor::mojom::ActionResultCode::kArgumentsInvalid);
      return;
    }
    if (!target_web_state && ActionRequiresTargetWebState(action)) {
      FailWithError(std::move(callback),
                    actor::mojom::ActionResultCode::kTabWentAway);
      return;
    }
    InjectDataIntoAction(action, target_web_state, window_id);
    if (action.action_case() == optimization_guide::proto::Action::kCreateTab &&
        !action.create_tab().has_window_id()) {
      FailWithError(std::move(callback),
                    actor::mojom::ActionResultCode::kWindowWentAway);
      return;
    }
    actions.push_back(std::move(action));
  }

  EnsureTaskCreated();

  active_callback_ = std::move(callback);
  active_async_entry_ = BeginActuationAsyncEntry(actions);

  actor_service_->PerformActions(
      task_id_, std::move(actions), request.task_update,
      /*added_writable_mainframe_origins=*/{},
      base::BindOnce(&TtcActuationHandler::OnPerformActionsFinished,
                     weak_ptr_factory_.GetWeakPtr(), task_id_));
}

void TtcActuationHandler::StopTask(actor::ActorTaskStoppedReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  actor::ActorTaskId task_id = std::exchange(task_id_, actor::ActorTaskId());
  ActuationCallback callback = std::move(active_callback_);
  CancelActuationAsyncEntry(std::move(active_async_entry_));

  if (!task_id.is_null() && actor_service_) {
    actor_service_->StopTask(task_id, reason);
  }

  if (callback) {
    std::move(callback).Run(ttc::ToolResponse::Error(
        actor::mojom::ActionResultCode::kTaskWentAway));
  }
}

#pragma mark - Private

void TtcActuationHandler::EnsureTaskCreated(
    actor::CreateTaskCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(actor_service_);
  CHECK(!callback || task_id_.is_null());
  if (!task_id_.is_null()) {
    return;
  }
  actor::ActorTaskOptions options(
      kTtcTaskTitle,
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kTtc,
                            /*id=*/std::nullopt),
      policy_checker_.GetWeakPtr());
  task_id_ =
      actor_service_->CreateTask(std::move(options), std::move(callback));
  actor_service_->SetTaskInterventionDelegate(task_id_, intervention_delegate_);
}

void TtcActuationHandler::CloseSession(ActuationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!close_session_callback_) {
    FailWithError(std::move(callback),
                  actor::mojom::ActionResultCode::kExecutorDestroyed);
    return;
  }
  std::unique_ptr<TTCJournal::PendingAsyncEntry> async_entry;
  if (journal_) {
    async_entry = journal_->BeginAsyncEvent(
        TTCJournalComponent::kActuation, kActuationExecuteEventName,
        TTCJournalDetailsBuilder()
            .SetSummary(
                base::StrCat({"Tool started: ", ttc::kToolCloseSession}))
            .Build());
  }
  EndActuationAsyncEntry(std::move(async_entry),
                         actor::mojom::ActionResultCode::kOk,
                         /*error_message=*/{});
  // Guard with `weak_this` in case the caller tears down or disconnects
  // `this` during the synchronous tool response.
  base::WeakPtr<TtcActuationHandler> weak_this = weak_ptr_factory_.GetWeakPtr();
  std::move(callback).Run(ttc::ToolResponse::Success());
  if (weak_this && weak_this->close_session_callback_) {
    weak_this->close_session_callback_.Run();
  }
}

void TtcActuationHandler::OpenUrlInNewTab(const ttc::ToolRequest& tool_request,
                                          web::WebState* target_web_state,
                                          Browser* browser,
                                          ActuationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::expected<void, std::string> validation =
      TtcToolValidator::ValidateToolCall(tool_request);
  if (!validation.has_value()) {
    FailWithError(std::move(callback),
                  actor::mojom::ActionResultCode::kArgumentsInvalid,
                  validation.error());
    return;
  }

  if (!actor_service_) {
    FailWithError(std::move(callback),
                  actor::mojom::ActionResultCode::kTaskWentAway);
    return;
  }

  if (target_web_state) {
    web::BrowserState* browser_state = target_web_state->GetBrowserState();
    if (!browser_state || browser_state->IsOffTheRecord()) {
      FailWithError(std::move(callback),
                    actor::mojom::ActionResultCode::kTabWentAway);
      return;
    }
  }

  if (active_callback_) {
    FailWithError(
        std::move(callback),
        actor::mojom::ActionResultCode::kExecutionEngineExistingAction);
    return;
  }

  Browser* resolved_browser = ResolveRegularBrowser(browser, target_web_state);
  TabInsertionBrowserAgent* insertion_agent =
      resolved_browser ? TabInsertionBrowserAgent::FromBrowser(resolved_browser)
                       : nullptr;
  if (!insertion_agent) {
    FailWithError(std::move(callback),
                  actor::mojom::ActionResultCode::kWindowWentAway);
    return;
  }

  std::optional<std::string_view> url_string =
      tool_request.arguments.FindStr(kUrlKey);
  GURL url(url_string.value_or(""));

  const bool creation_pending = task_id_.is_null();
  if (creation_pending) {
    active_callback_ = std::move(callback);
    EnsureTaskCreated(base::BindOnce(
        &TtcActuationHandler::OnOpenUrlTaskCreated,
        weak_ptr_factory_.GetWeakPtr(), resolved_browser->AsWeakPtr(),
        target_web_state ? target_web_state->GetWeakPtr() : nullptr, url));
  }

  std::unique_ptr<TTCJournal::PendingAsyncEntry> async_entry;
  if (journal_) {
    async_entry = journal_->BeginAsyncEvent(
        TTCJournalComponent::kActuation, kActuationExecuteEventName,
        TTCJournalDetailsBuilder()
            .SetSummary(base::StrCat({"Tool started: ", ttc::kToolOpenUrl}))
            .Add("task_id", task_id_.value())
            .Build());
  }

  if (creation_pending) {
    active_async_entry_ = std::move(async_entry);
    return;
  }

  FinishOpenUrlInNewTab(resolved_browser, target_web_state, url,
                        std::move(callback), std::move(async_entry));
}

void TtcActuationHandler::OnOpenUrlTaskCreated(
    base::WeakPtr<Browser> browser,
    base::WeakPtr<web::WebState> parent_web_state,
    const GURL& url,
    actor::ActorTaskId task_id,
    bool created) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (task_id != task_id_ || !active_callback_) {
    return;
  }
  CHECK(actor_service_);
  ActuationCallback callback = std::move(active_callback_);
  std::unique_ptr<TTCJournal::PendingAsyncEntry> async_entry =
      std::move(active_async_entry_);
  if (!created) {
    task_id_ = actor::ActorTaskId();
    EndActuationAsyncEntry(std::move(async_entry),
                           actor::mojom::ActionResultCode::kTaskWentAway,
                           /*error_message=*/{});
    std::move(callback).Run(ttc::ToolResponse::Error(
        actor::mojom::ActionResultCode::kTaskWentAway));
    return;
  }
  FinishOpenUrlInNewTab(browser.get(), parent_web_state.get(), url,
                        std::move(callback), std::move(async_entry));
}

void TtcActuationHandler::FinishOpenUrlInNewTab(
    Browser* browser,
    web::WebState* parent_web_state,
    const GURL& url,
    ActuationCallback callback,
    std::unique_ptr<TTCJournal::PendingAsyncEntry> async_entry) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  TabInsertionBrowserAgent* insertion_agent =
      browser ? TabInsertionBrowserAgent::FromBrowser(browser) : nullptr;
  if (!insertion_agent) {
    EndActuationAsyncEntry(std::move(async_entry),
                           actor::mojom::ActionResultCode::kWindowWentAway,
                           /*error_message=*/{});
    std::move(callback).Run(ttc::ToolResponse::Error(
        actor::mojom::ActionResultCode::kWindowWentAway));
    return;
  }

  web::NavigationManager::WebLoadParams load_params(url);
  TabInsertion::Params insertion_params;
  insertion_params.in_background = false;
  insertion_params.parent = parent_web_state;
  web::WebState* new_web_state =
      insertion_agent->InsertWebState(load_params, insertion_params);
  if (!new_web_state) {
    EndActuationAsyncEntry(
        std::move(async_entry),
        actor::mojom::ActionResultCode::kNewTabCreationFailed,
        /*error_message=*/{});
    std::move(callback).Run(ttc::ToolResponse::Error(
        actor::mojom::ActionResultCode::kNewTabCreationFailed));
    return;
  }

  actor_service_->AddControlledWebState(task_id_, new_web_state);
  EndActuationAsyncEntry(std::move(async_entry),
                         actor::mojom::ActionResultCode::kOk,
                         /*error_message=*/{});
  std::move(callback).Run(ttc::ToolResponse::Success());
}

void TtcActuationHandler::OnPerformActionsFinished(
    actor::ActorTaskId task_id,
    actor::PerformActionsResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (task_id != task_id_ || !active_callback_) {
    return;
  }
  ActuationCallback callback = std::move(active_callback_);
  std::unique_ptr<TTCJournal::PendingAsyncEntry> async_entry =
      std::move(active_async_entry_);

  actor::mojom::ActionResultCode result_code =
      actor::mojom::ActionResultCode::kOk;
  std::string error_message;

  for (const auto& action_result : result.action_results) {
    if (!action_result.tool_result.IsOk()) {
      result_code = action_result.tool_result.code();
      error_message =
          actor::GetToolExecutionResultMessage(action_result.tool_result);
      break;
    }
  }

  // Resets `task_id_` if the task was torn down mid-execution so the next
  // actuation request lazily creates a replacement task.
  if (result_code == actor::mojom::ActionResultCode::kTaskWentAway) {
    task_id_ = actor::ActorTaskId();
  }

  EndActuationAsyncEntry(std::move(async_entry), result_code, error_message);

  std::move(callback).Run(
      result_code == actor::mojom::ActionResultCode::kOk
          ? ttc::ToolResponse::Success()
          : ttc::ToolResponse::Error(result_code, std::move(error_message)));
}

#pragma mark - Journal Logging

void TtcActuationHandler::FailWithError(ActuationCallback callback,
                                        actor::mojom::ActionResultCode code,
                                        std::string_view reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (journal_) {
    std::string error =
        reason.empty() ? base::ToString(code) : std::string(reason);
    journal_->LogError(TTCJournalComponent::kActuation,
                       "ActuationDispatchRejected",
                       TTCJournalDetailsBuilder()
                           .SetSummary(base::StrCat({"Tool rejected: ", error}))
                           .Add("result_code", static_cast<int64_t>(code))
                           .AddError(error)
                           .Build());
  }
  std::move(callback).Run(ttc::ToolResponse::Error(code, std::string(reason)));
}

std::unique_ptr<TTCJournal::PendingAsyncEntry>
TtcActuationHandler::BeginActuationAsyncEntry(
    const std::vector<optimization_guide::proto::Action>& actions) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!journal_) {
    return nullptr;
  }
  std::vector<std::string> action_names;
  action_names.reserve(actions.size());
  for (const optimization_guide::proto::Action& action : actions) {
    action_names.push_back(
        actor::ActorActionCaseToToolName(action.action_case())
            .value_or("unknown"));
  }
  std::string joined_names = base::JoinString(action_names, ", ");
  return journal_->BeginAsyncEvent(
      TTCJournalComponent::kActuation, kActuationExecuteEventName,
      TTCJournalDetailsBuilder()
          .SetSummary(base::StrCat({"Tool started: ", joined_names}))
          .Add("task_id", task_id_.value())
          .Add("actions", actions.size())
          .Build());
}

void TtcActuationHandler::OnTaskStopped(actor::ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (task_id.is_null() || task_id != task_id_) {
    return;
  }
  task_id_ = actor::ActorTaskId();
  CancelActuationAsyncEntry(std::move(active_async_entry_));
  if (active_callback_) {
    std::move(active_callback_)
        .Run(ttc::ToolResponse::Error(
            actor::mojom::ActionResultCode::kTaskWentAway));
  }
}

@implementation TtcTaskInterventionHandler {
  base::RepeatingCallback<void(actor::ActorTaskId)> _taskStoppedCallback;
}

- (instancetype)initWithTaskStoppedCallback:
    (base::RepeatingCallback<void(actor::ActorTaskId)>)callback {
  self = [super init];
  if (self) {
    _taskStoppedCallback = std::move(callback);
  }
  return self;
}

#pragma mark - ActorTaskLifecycleObserver

- (void)actorServiceDidStartTaskWithID:(actor::ActorTaskId)taskID
                            sourceInfo:
                                (const actor::TaskSourceInfo&)sourceInfo {
  // No-op: TtcActuationHandler only reacts to task stop events.
}

- (void)actorServiceDidStopTaskWithID:(actor::ActorTaskId)taskID
                           sourceInfo:(const actor::TaskSourceInfo&)sourceInfo
                           finalState:(actor::ActorTaskState)finalState {
  if (_taskStoppedCallback) {
    _taskStoppedCallback.Run(taskID);
  }
}

#pragma mark - ActorTaskInterventionDelegate

- (void)actorTask:(actor::ActorTaskId)taskID
    selectFromSuggestions:(NSArray<ActorFormSuggestion*>*)suggestions
                 callback:(ActorSuggestionSelectionCallback)callback {
  CHECK(callback);
  callback(actor::SuggestionSelection{.suggestion = suggestions.firstObject});
}

- (void)actorTaskDidCancelSuggestionSelection:(actor::ActorTaskId)taskID {
  // No-op: suggestions are selected synchronously, so none is ever pending.
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestUserInterventionWithTitle:(NSString*)title
                            subtitle:(NSString*)subtitle
                          buttonText:(NSString*)buttonText
                            callback:(ActorConfirmationCallback)callback {
  CHECK(callback);
  callback(base::ok());
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestNavigationConfirmationForDomain:(NSString*)domain
                                  callback:(ActorNavigationConfirmationCallback)
                                               callback {
  CHECK(callback);
  callback(base::unexpected(actor::InterventionDelegateError::kUnsupported));
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestClarificationWithMessage:(NSString*)message
                           callback:(ActorClarificationCallback)callback {
  CHECK(callback);
  callback(base::unexpected(actor::InterventionDelegateError::kUnsupported));
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestUserTakeoverWithMessage:(NSString*)message
                     startCallback:(ProceduralBlock)startCallback
                completionCallback:(ActorTakeoverCallback)completionCallback {
  CHECK(startCallback);
  CHECK(completionCallback);
  completionCallback(
      base::unexpected(actor::InterventionDelegateError::kUnsupported));
}

@end
