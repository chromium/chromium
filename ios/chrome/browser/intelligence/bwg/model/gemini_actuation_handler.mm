// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_handler.h"

#import <map>
#import <optional>
#import <string>
#import <tuple>
#import <utility>
#import <vector>

#import "base/base64.h"
#import "base/check.h"
#import "base/debug/crash_logging.h"
#import "base/debug/dump_without_crashing.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/prefs/pref_service.h"
#import "components/sessions/core/session_id.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_lifecycle_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/url/url_util.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_utils.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

// Completion block of a delegate request.
template <typename ResponseType>
using ResponseCompletionBlock = void (^)(ResponseType* response);
using CreateTaskCompletionBlock =
    ResponseCompletionBlock<GeminiCreateTaskResponse>;
using ActuationCompletionBlock =
    ResponseCompletionBlock<GeminiActuationResponse>;

// Whether the WebState a task acts on is settled. It is only when the first
// actions of the task arrive, as they may call for a new WebState.
enum class TaskTabBinding {
  // The task has not received its first actions yet.
  kAwaitingFirstActions,
  // The task is being moved to a new WebState. Its requests acting on a
  // WebState are rejected until then, as they would act on the one it leaves.
  kMoving,
  // The task stays on its WebState.
  kSettled,
};

// The WebState a task acts on.
struct TaskTab {
  // Injected as the `tab_id` of incoming action protos.
  // TODO(crbug.com/567035585): Remove once action protos carry target tab IDs.
  web::WebStateID web_state_id;
  TaskTabBinding binding = TaskTabBinding::kAwaitingFirstActions;
};

}  // namespace

@interface GeminiActuationHandler () <ActorTaskLifecycleObserver>

// Returns the `AuthenticationService` if still connected, or nullptr.
- (AuthenticationService*)authenticationService;

// Completes task creation for `taskID`, cleaning up and answering NO on
// failure.
- (void)finishCreateTaskWithID:(actor::ActorTaskId)taskID
                       success:(BOOL)success
               completionBlock:(CreateTaskCompletionBlock)completionBlock;

// Handles `result`, the reply to the request for a new WebState to move the
// task `taskID` to:
// - With a WebState, the task is moved to it and `actions` are performed there.
// - If the task is paused, it stays on its current WebState. `actions` are
//   still sent, for the service to skip them and report the pause.
// - Otherwise the request fails with the error of `result`.
- (void)finishMovingTaskWithID:(actor::ActorTaskId)taskID
                        result:(actor::CreateActorWebStateResult)result
                       actions:(std::vector<optimization_guide::proto::Action>)
                                   actions
                       request:(GeminiActuationRequest*)request
               completionBlock:(ActuationCompletionBlock)completionBlock;

@end

namespace {

// Sensitive sites confirmed by the user on a Start Task confirmation card,
// scoped to the conversation that presented the card.
struct PendingConfirmedSensitiveSites {
  // Gemini conversation ID that presented the confirmation card.
  NSString* conversation_id = nil;
  // Parsed sensitive-site host suffixes explicitly approved on the card.
  std::vector<actor::HostSuffix> sensitive_sites;
  // Stays true until the card's unedited confirmation prompt
  // ('kActuationConfirmationCard') is sent, ensuring dropped auto-submits,
  // typed messages, or edited prefills fail closed.
  bool awaiting_send = true;
};

// Returns the message that makes Gemini drop the task plan it is waiting on.
NSString* CancelPlanPrompt() {
  return l10n_util::GetNSString(IDS_IOS_GEMINI_CONFIRMATION_CARD_CANCEL_PROMPT);
}

// Returns `message` without leading and trailing whitespace, or nil when
// `message` is nil.
NSString* TrimmedMessage(NSString* message) {
  return [message
      stringByTrimmingCharactersInSet:[NSCharacterSet
                                          whitespaceAndNewlineCharacterSet]];
}

// Returns the trimmed suggested response when `suggested_responses` contains a
// single non-empty entry, or nil otherwise.
NSString* SuggestedResponseFromYield(NSArray<NSString*>* suggested_responses) {
  if (suggested_responses.count != 1) {
    return nil;
  }
  NSString* trimmed = TrimmedMessage(suggested_responses.firstObject);
  return trimmed.length > 0 ? trimmed : nil;
}

// Populates a TabObservation proto with data from a PageContext.
void PopulateTabObservationFromPageContext(
    optimization_guide::proto::TabObservation* tabObservation,
    const optimization_guide::proto::PageContext& pageContext,
    const std::string& screenshotMimeType) {
  if (pageContext.has_annotated_page_content()) {
    *tabObservation->mutable_annotated_page_content() =
        pageContext.annotated_page_content();
  }

  if (pageContext.has_tab_screenshot()) {
    std::string decodedScreenshot;
    if (base::Base64Decode(pageContext.tab_screenshot(), &decodedScreenshot)) {
      tabObservation->set_screenshot(decodedScreenshot.data(),
                                     decodedScreenshot.size());
      tabObservation->set_screenshot_mime_type(screenshotMimeType);
    }
  }

  bool hasContent = pageContext.has_annotated_page_content() ||
                    pageContext.has_tab_screenshot();

  tabObservation->set_result(
      hasContent ? optimization_guide::proto::TabObservation::TAB_OBSERVATION_OK
                 : optimization_guide::proto::TabObservation::
                       TAB_OBSERVATION_FETCH_ERROR);
}

// Returned when the task's actuated tab no longer exists.
GeminiActuationResponse* MakeTabWentAwayResponse() {
  return [[GeminiActuationResponse alloc]
      initWithResultCode:actor::mojom::ActionResultCode::kTabWentAway
            errorMessage:"The actuated tab is no longer available."];
}

// Returned when the yield reason is not supported yet.
GeminiActuationResponse* MakeUnsupportedYieldResponse() {
  return [[GeminiActuationResponse alloc]
      initWithResultCode:actor::mojom::ActionResultCode::kNotImplemented
            errorMessage:"The yield reason is not supported yet."];
}

// Returned when a request cannot be handled until a previous one completes.
GeminiActuationResponse* MakeRequestPendingResponse() {
  return [[GeminiActuationResponse alloc]
      initWithResultCode:actor::mojom::ActionResultCode::
                             kExecutionEngineExistingAction
            errorMessage:"A previous request is pending."];
}

// Returned when the task is stopped or no longer exists.
GeminiActuationResponse* MakeTaskWentAwayResponse() {
  return [[GeminiActuationResponse alloc]
      initWithResultCode:actor::mojom::ActionResultCode::kTaskWentAway
            errorMessage:"Task was stopped."];
}

// Returns the response for a request that failed with `error`.
GeminiActuationResponse* MakeErrorResponse(actor::InterventionError error) {
  switch (error) {
    case actor::InterventionError::kTaskRejected:
      // TODO(crbug.com/578539528): Map rejection causes to dedicated result
      // codes and error messages.
      return [[GeminiActuationResponse alloc]
          initWithResultCode:actor::mojom::ActionResultCode::
                                 kInvalidTaskStateForAct
                errorMessage:"Task rejected the request."];
    case actor::InterventionError::kTaskWentAway:
      return MakeTaskWentAwayResponse();
    case actor::InterventionError::kDelegateUnsupported:
      return [[GeminiActuationResponse alloc]
          initWithResultCode:actor::mojom::ActionResultCode::kNotImplemented
                errorMessage:"The request is not supported yet."];
  }
  NOTREACHED();
}

// Maps PageContextWrapperError enums to the corresponding TabObservationResult
// proto enums.
optimization_guide::proto::TabObservation::TabObservationResult
TabObservationResultFromPageContextWrapperError(PageContextWrapperError error) {
  switch (error) {
    case PageContextWrapperError::kGenericError:
    case PageContextWrapperError::kTimeout:
      return optimization_guide::proto::TabObservation::
          TAB_OBSERVATION_UNKNOWN_ERROR;

    case PageContextWrapperError::kAPCError:
    case PageContextWrapperError::kScreenshotError:
    case PageContextWrapperError::kPDFDataError:
    case PageContextWrapperError::kInnerTextError:
    case PageContextWrapperError::kPageUnsafeError:
      return optimization_guide::proto::TabObservation::
          TAB_OBSERVATION_FETCH_ERROR;

    case PageContextWrapperError::kForceDetachError:
    case PageContextWrapperError::kPageNotExtractableError:
      return optimization_guide::proto::TabObservation::
          TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE;
  }
}

// Populates a TabObservation proto using the data from a
// TabObservationResponse, handling errors appropriately.
void PopulateTabObservationFromResponse(
    optimization_guide::proto::TabObservation* tabObservation,
    const actor::TabObservationResponse& response) {
  tabObservation->set_id(response.tab_id.identifier());
  if (!response.web_state_exists) {
    tabObservation->set_result(optimization_guide::proto::TabObservation::
                                   TAB_OBSERVATION_TAB_WENT_AWAY);
  } else if (!response.page_context_response.has_value()) {
    tabObservation->set_result(TabObservationResultFromPageContextWrapperError(
        response.page_context_response.error()));
  } else {
    PopulateTabObservationFromPageContext(
        tabObservation, *response.page_context_response.value(),
        response.screenshot_mime_type);
  }
}

// Returns a `kOk` response (or `kTabWentAway` if `observation` is null) for
// an interrupt with `userResponse`, carrying `observation` of the actuated tab.
GeminiActuationResponse* MakeObservedInterruptResponse(
    NSString* userResponse,
    const actor::TabObservationResponse* observation) {
  if (!observation) {
    // TODO(crbug.com/510404682): Handle tab closure during task execution
    // gracefully rather than failing the request.
    return MakeTabWentAwayResponse();
  }
  optimization_guide::proto::ActionsResult actions_result;
  actions_result.set_action_result(
      static_cast<int32_t>(actor::mojom::ActionResultCode::kOk));
  PopulateTabObservationFromResponse(actions_result.add_tabs(), *observation);
  return [[GeminiActuationResponse alloc]
           initWithResultCode:actor::mojom::ActionResultCode::kOk
                 userResponse:userResponse
      serializedActionsResult:SerializeProtoToNSData(actions_result)];
}

// Returns the response for an answered interrupt.
GeminiActuationResponse* MakeInterruptTaskResponse(
    const actor::InterruptTaskResult& result) {
  switch (result.reply.response()) {
    case actor::InterruptResponse::kAnswered:
      return MakeObservedInterruptResponse(
          base::SysUTF8ToNSString(result.reply.answer()),
          result.observation.get());
    case actor::InterruptResponse::kTakeoverCompleted:
      return MakeObservedInterruptResponse(
          l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_GIVE_BACK_TASK_BUTTON),
          result.observation.get());
    case actor::InterruptResponse::kPausedAndResumed:
      return MakeObservedInterruptResponse(/*userResponse=*/nil,
                                           result.observation.get());
  }
  NOTREACHED();
}

// Returns whether `code` answers a `PerformActions` request as a whole, rather
// than reporting the failure of one of its actions. `kTaskPaused` is handled
// separately in `MakePerformActionsResponse()`.
bool IsWholeRequestResultCode(actor::mojom::ActionResultCode code) {
  switch (code) {
    case actor::mojom::ActionResultCode::kTaskWentAway:
    case actor::mojom::ActionResultCode::kExecutionEngineExistingAction:
    case actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy:
    case actor::mojom::ActionResultCode::kTabOwnedByAnotherTask:
      return true;
    default:
      return false;
  }
}

// Returns the response for the `result` of an act. `dropped_action_count` is
// the number of leading actions of the request that were not passed to the
// act, by which the index of the failed action is shifted to match the request.
GeminiActuationResponse* MakePerformActionsResponse(
    size_t dropped_action_count,
    actor::PerformActionsResult result) {
  optimization_guide::proto::ActionsResult actionsResult;

  // Record the first failing action index and error message.
  std::optional<size_t> failedActionIndex;
  actor::mojom::ActionResultCode result_code =
      actor::mojom::ActionResultCode::kOk;
  for (size_t i = 0; i < result.action_results.size(); ++i) {
    const auto& actionResult = result.action_results[i];
    if (!actionResult.tool_result.IsOk()) {
      // `kTaskPaused` is delivered once the user resumes. Report `kOk` with
      // the fresh observation so the planner continues instead of treating the
      // task as still paused.
      if (actionResult.tool_result.code() ==
          actor::mojom::ActionResultCode::kTaskPaused) {
        break;
      }
      failedActionIndex = i;
      result_code = actionResult.tool_result.code();
      actionsResult.set_error_message(
          actor::GetToolExecutionResultMessage(actionResult.tool_result));
      break;
    }
  }

  actionsResult.set_action_result(static_cast<int32_t>(result_code));
  if (failedActionIndex.has_value() && !IsWholeRequestResultCode(result_code)) {
    actionsResult.set_index_of_failed_action(
        static_cast<int32_t>(*failedActionIndex + dropped_action_count));
  }

  // Populate tab observations.
  for (const auto& observationResponse : result.page_contexts) {
    if (!observationResponse) {
      continue;
    }
    auto* tabObservationMessage = actionsResult.add_tabs();
    PopulateTabObservationFromResponse(tabObservationMessage,
                                       *observationResponse);
  }

  if (result_code == actor::mojom::ActionResultCode::kOk &&
      actionsResult.tabs_size() == 0) {
    // TODO(crbug.com/510404682): Handle tab closure during task execution
    // gracefully rather than failing the request.
    return MakeTabWentAwayResponse();
  }

  // TODO(crbug.com/504704411): Populate WindowObservation here.
  return [[GeminiActuationResponse alloc]
           initWithResultCode:result_code
                 userResponse:nil
      serializedActionsResult:SerializeProtoToNSData(actionsResult)];
}

// Returns the response for the `result` of an interrupt.
GeminiActuationResponse* MakeInterruptTaskResultResponse(
    actor::InterventionResult<actor::InterruptTaskResult> result) {
  if (!result.has_value()) {
    return MakeErrorResponse(result.error());
  }
  return MakeInterruptTaskResponse(result.value());
}

// Injects the current tab and window ID into the given action depending on its
// case.
// LINT.IfChange(InjectDataIntoAction)
void InjectDataIntoAction(optimization_guide::proto::Action& action,
                          web::WebStateID web_state_id,
                          SessionID window_id) {
  int32_t tab_id = web_state_id.identifier();
  switch (action.action_case()) {
    case optimization_guide::proto::Action::kNavigate:
      action.mutable_navigate()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kClick:
      action.mutable_click()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kBack:
      action.mutable_back()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kForward:
      action.mutable_forward()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kSelect:
      action.mutable_select()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kDragAndRelease:
      action.mutable_drag_and_release()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kType:
      action.mutable_type()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kWait:
      action.mutable_wait()->set_observe_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kScroll:
      action.mutable_scroll()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kScrollTo:
      action.mutable_scroll_to()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kAttemptLogin:
      action.mutable_attempt_login()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kAttemptFormFilling:
      action.mutable_attempt_form_filling()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kCloseTab:
      action.mutable_close_tab()->set_tab_id(tab_id);
      break;
    case optimization_guide::proto::Action::kCreateTab:
      if (window_id.is_valid()) {
        action.mutable_create_tab()->set_window_id(window_id.id());
      }
      break;
    case optimization_guide::proto::Action::kActivateTab:
      action.mutable_activate_tab()->set_tab_id(tab_id);
      break;
    default:
      break;
  }
}
// LINT.ThenChange(//ios/chrome/browser/intelligence/actor/tools/model/actor_tool_factory.mm:CreateTool)

// Returns whether `action` asks for a WebState of its own: a task whose first
// action navigates, or creates a tab, acts on a new tab, so that the page the
// user prompted from is preserved.
bool ActionWantsNewWebState(const optimization_guide::proto::Action& action) {
  return action.action_case() == optimization_guide::proto::Action::kNavigate ||
         action.action_case() == optimization_guide::proto::Action::kCreateTab;
}

// Returns whether `web_state` is realized and shows no page (the NTP or
// about:blank): a task acts on such a tab instead of opening a new one.
bool IsEmptyTab(web::WebState* web_state) {
  const GURL& url = web_state->GetLastCommittedURL();
  return web_state->IsRealized() && (IsUrlNtp(url) || url.IsAboutBlank());
}

// Removes the `CreateTab` leading `actions`, if any, and returns the number of
// actions removed. The tab it asks for is the one the task already acts on:
// executing it would open a tab that the following actions do not target.
size_t DropLeadingCreateTab(
    std::vector<optimization_guide::proto::Action>& actions) {
  if (actions.empty() || actions.front().action_case() !=
                             optimization_guide::proto::Action::kCreateTab) {
    return 0;
  }
  actions.erase(actions.begin());
  return 1;
}

// Parses the serialized action protos of `request`. Returns `std::nullopt` if
// any of them is invalid.
std::optional<std::vector<optimization_guide::proto::Action>>
ParseActionsFromRequest(GeminiActuationRequest* request) {
  if (!request.actionProtos) {
    return std::nullopt;
  }
  std::vector<optimization_guide::proto::Action> actions;
  actions.reserve(request.actionProtos.count);
  for (NSData* data in request.actionProtos) {
    optimization_guide::proto::Action action;
    if (!action.ParseFromArray([data bytes], [data length])) {
      return std::nullopt;
    }
    actions.push_back(std::move(action));
  }
  return actions;
}

// Completes on `handler` the move of the task `task_id` to the WebState of
// `result`, or answers `kTaskWentAway` if `handler` was deallocated.
void FinishMovingTask(GeminiActuationHandler* handler,
                      actor::ActorTaskId task_id,
                      std::vector<optimization_guide::proto::Action> actions,
                      GeminiActuationRequest* request,
                      ActuationCompletionBlock completion_block,
                      actor::CreateActorWebStateResult result) {
  if (!handler) {
    completion_block(MakeTaskWentAwayResponse());
    return;
  }
  [handler finishMovingTaskWithID:task_id
                           result:std::move(result)
                          actions:std::move(actions)
                          request:request
                  completionBlock:completion_block];
}

// Parses serialized origin strings from `origin_strings` into valid, non-opaque
// `url::Origin` instances.
absl::flat_hash_set<url::Origin> ParseWritableMainframeOrigins(
    NSArray<NSString*>* origin_strings) {
  absl::flat_hash_set<url::Origin> origins;
  for (NSString* origin_string in origin_strings) {
    GURL url(base::SysNSStringToUTF8(origin_string));
    if (!url.is_valid()) {
      continue;
    }
    url::Origin origin = url::Origin::Create(url);
    if (!origin.opaque()) {
      origins.insert(std::move(origin));
    }
  }
  return origins;
}

// Queries the Origin Critic model via the Gemini provider to confirm whether
// navigating to `navigation_origin` is permitted for `conversation_id`, failing
// closed on invalid inputs, disconnected handlers, or dropped completions.
void ConfirmNavigationWithProvider(
    GeminiActuationHandler* handler,
    NSString* conversation_id,
    const url::Origin& navigation_origin,
    actor::NavigationConfirmationDecisionCallback callback) {
  AuthenticationService* authentication_service =
      [handler authenticationService];
  if (!authentication_service || conversation_id.length == 0 ||
      navigation_origin.opaque()) {
    std::move(callback).Run(false);
    return;
  }
  auto [on_invoke, on_drop] = base::SplitOnceCallback(std::move(callback));
  __block actor::NavigationConfirmationDecisionCallback block_callback =
      std::move(on_invoke);
  __block base::ScopedClosureRunner fail_closed_runner(
      base::BindOnce(std::move(on_drop), false));
  ios::provider::ConfirmNavigationToOrigin(
      authentication_service, conversation_id, navigation_origin,
      ^(BOOL allowed) {
        if (block_callback) {
          std::ignore = fail_closed_runner.Release();
          std::move(block_callback).Run(allowed);
        }
      });
}

// Parses valid host suffixes from Objective-C strings, dropping empty or
// malformed entries.
std::vector<actor::HostSuffix> ParseHostSuffixes(NSArray<NSString*>* sites) {
  std::vector<actor::HostSuffix> result;
  result.reserve(sites.count);
  for (NSString* site in sites) {
    if (std::optional<actor::HostSuffix> parsed =
            actor::HostSuffix::Parse(base::SysNSStringToUTF8(site))) {
      result.push_back(std::move(*parsed));
    }
  }

  return result;
}

// Invokes `completion_block` with a `GeminiCreateTaskResponse` if non-nil.
void AnswerCreateTask(CreateTaskCompletionBlock completion_block,
                      BOOL success) {
  if (!completion_block) {
    return;
  }

  completion_block([[GeminiCreateTaskResponse alloc] initWithSuccess:success]);
}

// Completes task creation on `handler`, or stops the orphaned task and answers
// NO if `handler` was deallocated before creation finished.
void FinishCreateTask(GeminiActuationHandler* handler,
                      base::WeakPtr<actor::ActorService> actor_service,
                      CreateTaskCompletionBlock completion_block,
                      actor::ActorTaskId task_id,
                      bool success) {
  if (!handler) {
    if (success && actor_service) {
      actor_service->StopTask(task_id,
                              actor::ActorTaskStoppedReason::kShutdown);
    }
    AnswerCreateTask(completion_block, NO);
    return;
  }
  [handler finishCreateTaskWithID:task_id
                          success:success
                  completionBlock:completion_block];
}

// Returns a block that posts `completion_block` to the dispatching sequence, or
// `nil` if `completion_block` is `nil`. Always dispatches asynchronously so the
// SDK cannot reenter the handler while the delegate call is on the stack and
// sees consistent timing across all paths. The returned block is one-shot and
// must be invoked at most once.
template <typename ResponseType>
ResponseCompletionBlock<ResponseType> MakeAsyncCompletion(
    ResponseCompletionBlock<ResponseType> completion_block) {
  if (!completion_block) {
    return nil;
  }

  return base::CallbackToBlock(
      base::BindPostTaskToCurrentDefault(base::BindOnce(completion_block)));
}

}  // namespace

@implementation GeminiActuationHandler {
  // The ActorService to use for actuating tasks.
  raw_ptr<actor::ActorService> _actorService;

  // The enterprise policy checker gating Gemini web actuation.
  base::WeakPtr<actor::EnterprisePolicyChecker> _policyChecker;

  // The WebStateList to obtain the active WebState.
  raw_ptr<WebStateList> _webStateList;

  // The PrefService used to check Gemini Actor consent and Auto Browse setting.
  raw_ptr<PrefService> _prefService;

  // Observes changes to the Auto Browse setting preference.
  PrefChangeRegistrar _prefChangeRegistrar;

  // The Browser ID. We use std::optional here because SessionID is not
  // default-constructible and cannot be declared as an Objective-C instance
  // variable directly.
  std::optional<SessionID> _browserId;

  // Map from task IDs to the WebState they act on.
  std::map<actor::ActorTaskId, TaskTab> _taskTabs;

  // Map from Gemini conversation IDs to active task IDs.
  std::map<std::string, actor::ActorTaskId> _conversationToTaskIDMap;

  // Ephemeral single-use cache holding sensitive sites from an explicit Start
  // Task card button tap until the matching `CreateTask` request arrives. Do
  // not treat this as general conversation state or reuse it for other flows:
  // it is populated only when the user taps a card that displayed the warning
  // (never on card render or typed confirmations), becomes active only when the
  // card's confirmation send (`kActuationConfirmationCard`) fires, is consumed
  // once on task creation, and is cleared fail-closed on any other send, new
  // chat, disconnect, or creation failure.
  // TODO(crbug.com/565826307): Move to `GeminiTaskApprovalHandler`.
  std::optional<PendingConfirmedSensitiveSites> _pendingSensitiveSites;

  // The `AuthenticationService` used to authenticate Origin Critic navigation
  // confirmation requests.
  raw_ptr<AuthenticationService> _authenticationService;

  // TODO(crbug.com/565826307): Move to `GeminiTaskApprovalHandler`.
  // Identifier of the active `WebState` when the user last sent a chat message.
  web::WebStateID _lastPromptedWebStateID;

  // TODO(crbug.com/565826307): Move to `GeminiTaskApprovalHandler`.
  // Non-empty conversation ID with a task plan awaiting consent, or nil.
  NSString* _conversationIDAwaitingConsent;

  // TODO(crbug.com/565826307): Move to `GeminiTaskApprovalHandler`.
  // Identifies the latest consent request so stale answers and queued messages
  // are ignored.
  NSUInteger _consentRequestID;
}

#pragma mark - Public

- (instancetype)
     initWithActorService:(actor::ActorService*)actorService
            policyChecker:(actor::EnterprisePolicyChecker*)policyChecker
              prefService:(PrefService*)prefService
             webStateList:(WebStateList*)webStateList
    authenticationService:(AuthenticationService*)authenticationService
                browserId:(SessionID)browserId {
  self = [super init];
  if (self) {
    CHECK(prefService);
    _actorService = actorService;
    _policyChecker = policyChecker ? policyChecker->GetWeakPtr() : nullptr;
    _prefService = prefService;
    _webStateList = webStateList;
    _authenticationService = authenticationService;
    _browserId = browserId;
    if (_actorService) {
      _actorService->AddTaskLifecycleObserver(self);
    }
    _prefChangeRegistrar.Init(_prefService);
    __weak __typeof(self) weakSelf = self;
    _prefChangeRegistrar.Add(prefs::kIOSGeminiAutoBrowseSetting,
                             base::BindRepeating(^{
                               [weakSelf onAutoBrowseSettingChanged];
                             }));
  }
  return self;
}

- (void)disconnect {
  _prefChangeRegistrar.RemoveAll();
  if (_actorService) {
    _actorService->RemoveTaskLifecycleObserver(self);
    [self stopAllTasksWithReason:actor::ActorTaskStoppedReason::kShutdown];
    _actorService = nullptr;
  }
  [self abandonConsentRequest];
  _conversationIDAwaitingConsent = nil;
  self.geminiHandler = nil;
  _policyChecker.reset();
  _webStateList = nullptr;
  _prefService = nullptr;
  _authenticationService = nullptr;
  _taskTabs.clear();
  _conversationToTaskIDMap.clear();
  _pendingSensitiveSites.reset();
  _lastPromptedWebStateID = web::WebStateID();
}

- (void)dealloc {
  if (_actorService) {
    _actorService->RemoveTaskLifecycleObserver(self);
  }
}

#pragma mark - GeminiChatMessageHandler

- (void)handleChatMessageRequest:(GeminiChatMessageRequest*)request
                      completion:(void (^)(GeminiChatMessageResponse* response))
                                     completion {
  CHECK(completion);
  web::WebState* activeWebState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  _lastPromptedWebStateID = activeWebState
                                ? activeWebState->GetUniqueIdentifier()
                                : web::WebStateID();
  if ([self hasActorConsent]) {
    // Clear if consent was granted since the plan was shown.
    _conversationIDAwaitingConsent = nil;
  }

  NSString* text = [request.text copy];
  const BOOL isPlanWaiting =
      text.length > 0 &&
      [_conversationIDAwaitingConsent isEqualToString:request.conversationID];
  BOOL shouldAskForConsent = NO;
  if (isPlanWaiting) {
    // Match the cancellation text directly, since auto-submit may wait for page
    // context and another message can be sent first.
    const BOOL isCancellation =
        [text caseInsensitiveCompare:CancelPlanPrompt()] == NSOrderedSame;
    if (isCancellation) {
      // Untracked if the cancel reply is cut short; task creation still refuses
      // without consent.
      _conversationIDAwaitingConsent = nil;
    } else {
      shouldAskForConsent = YES;
    }
  }

  completion([[GeminiChatMessageResponse alloc]
      initWithShouldConsume:shouldAskForConsent]);
  if (!shouldAskForConsent) {
    return;
  }

  // Consume and resend after consent; if declined, drop it and cancel the plan.
  // Only the text is resent: images and files attached to the message are lost,
  // as `request` does not carry them.
  __weak __typeof(self) weakSelf = self;
  [self requestActorConsentWithCompletion:^(BOOL granted) {
    [weakSelf postChatMessage:text ifGranted:granted];
  }];
}

- (void)didSendChatMessageWithInputType:(gemini::InputType)inputType {
  [self updatePendingSensitiveSitesForSentInputType:inputType];
}

// Tasks are scoped to the conversation that created them: the previous
// conversation must neither keep acting on its tab nor create a task on the tab
// it remembered once the user moved on to a new chat. Starting a new chat is
// the only way to change conversation: the Gemini UI offers none while a task
// runs.
- (void)didStartNewChat {
  [self abandonConsentRequest];
  _conversationIDAwaitingConsent = nil;
  [self stopAllTasksWithReason:actor::ActorTaskStoppedReason::
                                   kUserStartedNewChat];
  // Rejects the task creations of the previous conversation. None can arrive
  // after the next chat message, as the user cannot start a new chat between
  // confirming a task and its creation.
  _lastPromptedWebStateID = web::WebStateID();
  _pendingSensitiveSites.reset();
}

- (void)didInvalidatePendingTurn {
  _pendingSensitiveSites.reset();
}

// Dismisses any pending Actor FRE and stops the active task for
// `conversationID` (or all tasks created by this handler when `conversationID`
// is missing, e.g. Turn-1 failures or response timeouts) so SDK errors do not
// leave tasks orphaned in actuation mode.
- (void)didReceiveErrorForConversationID:(NSString*)conversationID {
  _pendingSensitiveSites.reset();
  [self abandonConsentRequest];
  // `_actorService` is null after `-disconnect` or when constructed without
  // one.
  if (!_actorService) {
    return;
  }
  if (conversationID.length > 0) {
    actor::ActorTaskId taskID = [self taskIDForConversationID:conversationID];
    if (!taskID.is_null()) {
      [self stopTaskWithID:taskID
                    reason:actor::ActorTaskStoppedReason::kModelError];
    }
    return;
  }
  [self stopAllTasksWithReason:actor::ActorTaskStoppedReason::kModelError];
}

#pragma mark - GeminiConfirmationCardDelegate

- (void)geminiConfirmationCardViewProvider:
            (GeminiConfirmationCardViewProvider*)provider
          didShowTaskPlanForConversationID:(NSString*)conversationID {
  if (!_prefService || conversationID.length == 0 || [self hasActorConsent]) {
    return;
  }

  _conversationIDAwaitingConsent = [conversationID copy];
}

- (void)geminiConfirmationCardViewProvider:
            (GeminiConfirmationCardViewProvider*)provider
      didRequestActorConsentWithCompletion:(void (^)(BOOL granted))completion {
  [self requestActorConsentWithCompletion:completion];
}

- (void)didConfirmTaskCardForConversationID:(NSString*)conversationID
                             sensitiveSites:
                                 (NSArray<NSString*>*)sensitiveSites {
  // Only explicit taps on a confirmation card that displayed the sensitive-site
  // warning record pre-approved sites. Rendering a card or typing a
  // confirmation (e.g. "yes") does not.
  _pendingSensitiveSites.reset();
  if (conversationID.length == 0) {
    return;
  }
  std::vector<actor::HostSuffix> parsedSites =
      ParseHostSuffixes(sensitiveSites);
  if (parsedSites.empty()) {
    return;
  }

  _pendingSensitiveSites = PendingConfirmedSensitiveSites{
      .conversation_id = [conversationID copy],
      .sensitive_sites = std::move(parsedSites),
  };
}

#pragma mark - GeminiActuationDelegate

- (void)dispatchCreateTaskRequest:(GeminiCreateTaskRequest*)request
                  completionBlock:(void (^)(GeminiCreateTaskResponse* response))
                                      completionBlock {
  // Wraps `completionBlock` so every path answers asynchronously on the
  // dispatching sequence.
  completionBlock = MakeAsyncCompletion(completionBlock);

  // Consume any pending confirmation up front so it cannot be stolen by a
  // concurrent request or leak into a later task if this request fails or
  // consent is missing.
  NSString* conversationID = request.conversationID;
  std::vector<actor::HostSuffix> preapprovedSensitiveSites =
      [self takePendingSensitiveSitesForConversationID:conversationID];

  const bool canDispatchCreateTask =
      request && conversationID.length > 0 && _webStateList && _actorService &&
      _policyChecker && _policyChecker->CanActOnWeb() && _prefService &&
      _prefService->GetBoolean(prefs::kIOSGeminiAutoBrowseSetting);
  if (!canDispatchCreateTask) {
    AnswerCreateTask(completionBlock, NO);
    return;
  }

  // Defense in depth: refuse tasks and stop the response without consent.
  const bool isPlanAwaitingConsent =
      [_conversationIDAwaitingConsent isEqualToString:conversationID];
  const bool hasConsentPref = gemini::DidUserConsentToGeminiActor(_prefService);
  const bool isMissingConsent = isPlanAwaitingConsent || !hasConsentPref;
  if (isMissingConsent) {
    ios::provider::StopGeminiResponse(conversationID);
    AnswerCreateTask(completionBlock, NO);
    // Reported without crashing, as Gemini decides when to request a task. For
    // instance, a plan answered in Gemini Live is not intercepted to ask first.
    // TODO(crbug.com/601834427): Stop reporting once Gemini Live asks for
    // consent first.
    SCOPED_CRASH_KEY_BOOL("GeminiActor", "plan_awaiting_consent",
                          isPlanAwaitingConsent);
    SCOPED_CRASH_KEY_BOOL("GeminiActor", "consent_pref", hasConsentPref);
    SCOPED_CRASH_KEY_BOOL("GeminiActor", "forced_fre",
                          ShouldForceGeminiActorFRE());
    base::debug::DumpWithoutCrashing();
    return;
  }

  // The new task replaces any existing one for the same conversation.
  actor::ActorTaskId priorTaskID =
      [self taskIDForConversationID:conversationID];
  if (!priorTaskID.is_null()) {
    [self stopTaskWithID:priorTaskID
                  reason:actor::ActorTaskStoppedReason::kModelError];
  }

  [self createTaskForRequest:request
      preapprovedSensitiveSites:std::move(preapprovedSensitiveSites)
                completionBlock:completionBlock];
}

- (void)dispatchActuationRequest:(GeminiActuationRequest*)request
                 completionBlock:(void (^)(GeminiActuationResponse* response))
                                     completionBlock {
  CHECK(request);
  CHECK(completionBlock);
  // Wraps `completionBlock` so every path answers asynchronously on the
  // dispatching sequence.
  completionBlock = MakeAsyncCompletion(completionBlock);

  actor::ActorTaskId taskID =
      [self taskIDForConversationID:request.conversationID];
  if (!_actorService || taskID.is_null()) {
    completionBlock([[GeminiActuationResponse alloc]
        initWithResultCode:actor::mojom::ActionResultCode::kTaskWentAway
              errorMessage:"Task does not exist or has been stopped."]);
    return;
  }

  // Validate that actionProtos and yieldAction are mutually exclusive.
  const bool hasActions = request.actionProtos != nil;
  const bool hasYield = request.yieldAction != nil;
  if (hasActions == hasYield) {
    // TODO(crbug.com/582694320): Add monitoring for invalid actuation requests.
    completionBlock([[GeminiActuationResponse alloc]
        initWithResultCode:actor::mojom::ActionResultCode::kArgumentsInvalid
              errorMessage:"Invalid actuation request: actionProtos and "
                           "yieldAction are mutually exclusive."]);
    return;
  }

  // Route the request based on whether it is a yield action or action
  // execution.
  GeminiYieldAction* yieldAction = request.yieldAction;
  if (yieldAction) {
    switch (yieldAction.reason) {
      case GeminiYieldReason::kConfirmation:
        [self handleConfirmationYieldWithTaskID:taskID
                                    yieldAction:yieldAction
                                completionBlock:completionBlock];
        break;
      case GeminiYieldReason::kClarification:
        [self handleClarificationYieldWithTaskID:taskID
                                     yieldAction:yieldAction
                                 completionBlock:completionBlock];
        break;
      case GeminiYieldReason::kUserTakeover:
        [self handleUserTakeoverYieldWithTaskID:taskID
                                    yieldAction:yieldAction
                                completionBlock:completionBlock];
        break;
      case GeminiYieldReason::kUnknownReason:
        completionBlock(MakeUnsupportedYieldResponse());
        break;
      case GeminiYieldReason::kTaskComplete:
        [self handleStopTaskWithID:taskID
                            reason:actor::ActorTaskStoppedReason::kTaskComplete
                   completionBlock:completionBlock];
        break;
      case GeminiYieldReason::kIrrelevantUserInput:
        // TODO(crbug.com/559737665): Track Desktop experiment to pause or
        // re-prompt rather than stopping the task. Stopped as by the user so
        // that the task ends as cancelled, since irrelevant input isn't a
        // failure.
        [self handleStopTaskWithID:taskID
                            reason:actor::ActorTaskStoppedReason::kStoppedByUser
                   completionBlock:completionBlock];
        break;
    }
    return;
  }

  [self handlePerformActionsWithTaskID:taskID
                               request:request
                       completionBlock:completionBlock];
}

#pragma mark - ActorTaskLifecycleObserver

- (void)actorServiceDidStartTaskWithID:(actor::ActorTaskId)taskID
                            sourceInfo:
                                (const actor::TaskSourceInfo&)sourceInfo {
  // No-op: `GeminiActuationHandler` only reacts to task stops.
}

// Forgets tasks stopped elsewhere so follow-up requests are rejected, and stops
// the active Gemini response when an owned task ends externally in `kCancelled`
// or `kFailed` without an in-flight `kTaskWentAway` having already stopped it.
- (void)actorServiceDidStopTaskWithID:(actor::ActorTaskId)taskID
                           sourceInfo:(const actor::TaskSourceInfo&)sourceInfo
                           finalState:(actor::ActorTaskState)finalState {
  NSString* conversationID = [self forgetTask:taskID];
  if (!conversationID) {
    return;
  }
  switch (finalState) {
    case actor::ActorTaskState::kCancelled:
    case actor::ActorTaskState::kFailed:
      ios::provider::StopGeminiResponse(conversationID);
      break;
    case actor::ActorTaskState::kFinished:
      break;
    case actor::ActorTaskState::kInit:
    case actor::ActorTaskState::kActing:
    case actor::ActorTaskState::kReflecting:
    case actor::ActorTaskState::kPausedByActor:
    case actor::ActorTaskState::kPausedByUser:
    case actor::ActorTaskState::kWaitingOnUser:
      NOTREACHED();
  }
}

#pragma mark - Private

// Stops active actuation tasks when the user turns off Auto Browse in settings.
- (void)onAutoBrowseSettingChanged {
  if (_prefService &&
      !_prefService->GetBoolean(prefs::kIOSGeminiAutoBrowseSetting)) {
    [self stopAllTasksWithReason:actor::ActorTaskStoppedReason::kStoppedByUser];
  }
}

// Updates `_pendingSensitiveSites` after a chat message with `inputType` is
// sent, unlocking it only for the card's confirmation send and clearing it
// fail-closed otherwise.
- (void)updatePendingSensitiveSitesForSentInputType:
    (gemini::InputType)inputType {
  if (!_pendingSensitiveSites.has_value()) {
    return;
  }

  const bool isConfirmationSend =
      _pendingSensitiveSites->awaiting_send &&
      inputType == gemini::InputType::kActuationConfirmationCard;
  if (isConfirmationSend) {
    _pendingSensitiveSites->awaiting_send = false;
    return;
  }

  _pendingSensitiveSites.reset();
}

// Consumes any sent pending sensitive sites matching `conversationID`. Always
// clears `_pendingSensitiveSites` fail-closed so unconsumed sites cannot leak
// into a later task.
- (std::vector<actor::HostSuffix>)takePendingSensitiveSitesForConversationID:
    (NSString*)conversationID {
  std::optional<PendingConfirmedSensitiveSites> pendingSites =
      std::exchange(_pendingSensitiveSites, std::nullopt);
  const bool hasMatchingSites =
      pendingSites.has_value() && !pendingSites->awaiting_send &&
      conversationID.length > 0 &&
      [pendingSites->conversation_id isEqualToString:conversationID];
  if (!hasMatchingSites) {
    return {};
  }

  return std::move(pendingSites->sensitive_sites);
}

// Returns whether the user has consented to browser actuation without forcing
// the consent screen.
- (BOOL)hasActorConsent {
  return _prefService && !ShouldForceGeminiActorFRE() &&
         gemini::DidUserConsentToGeminiActor(_prefService);
}

// Requests Actor consent if not yet granted and invokes `completion` with the
// result. `completion` must be non-nil, may run synchronously, and is dropped
// if the handler is deallocated first.
- (void)requestActorConsentWithCompletion:(void (^)(BOOL granted))completion {
  CHECK(completion);
  if ([self hasActorConsent]) {
    _conversationIDAwaitingConsent = nil;
    completion(YES);
    return;
  }

  id<GeminiCommands> geminiHandler = self.geminiHandler;
  if (!geminiHandler) {
    completion(NO);
    return;
  }

  const NSUInteger requestID = ++_consentRequestID;
  __weak __typeof(self) weakSelf = self;
  [geminiHandler startGeminiActorFirstRunWithCompletion:^(BOOL granted) {
    [weakSelf didCompleteConsentRequestWithID:requestID
                                      granted:granted
                                   completion:completion];
  }];
}

// Invokes `completion` with `granted` and cancels the plan when not granted.
// Stale requests invoke `completion` with NO without cancelling. `completion`
// must be non-nil.
- (void)didCompleteConsentRequestWithID:(NSUInteger)requestID
                                granted:(BOOL)granted
                             completion:(void (^)(BOOL granted))completion {
  CHECK(completion);
  if (requestID != _consentRequestID) {
    completion(NO);
    return;
  }

  if (granted) {
    _conversationIDAwaitingConsent = nil;
  } else {
    // TODO(crbug.com/601830198): Keep the plan if the FRE could not be shown,
    // which is reported like the user declining it.
    [self postChatMessage:CancelPlanPrompt()];
  }
  completion(granted);
}

// Dismisses any shown FRE and invalidates pending consent requests and queued
// messages without cancelling the plan.
- (void)abandonConsentRequest {
  // Bump the ID before stopping, since dismissal invokes the FRE completion.
  ++_consentRequestID;
  [self.geminiHandler stopGeminiActorFirstRun];
}

// Posts `text` to Gemini unless the current consent request is invalidated.
// Posted so it runs after the current message interception returns.
- (void)postChatMessage:(NSString*)text {
  const NSUInteger requestID = _consentRequestID;
  __weak __typeof(self) weakSelf = self;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^{
        [weakSelf sendChatMessage:text forConsentRequestWithID:requestID];
      }));
}

// Posts `text` to Gemini when `granted` is YES.
- (void)postChatMessage:(NSString*)text ifGranted:(BOOL)granted {
  if (!granted) {
    return;
  }

  [self postChatMessage:text];
}

// Sends `text` if `requestID` is still the latest consent request.
- (void)sendChatMessage:(NSString*)text
    forConsentRequestWithID:(NSUInteger)requestID {
  if (requestID != _consentRequestID) {
    return;
  }

  // TODO(crbug.com/565826307): Send the cancellation with its own input type,
  // so that it is not recorded as a prompt typed by the user.
  ios::provider::UpdatePromptAction(gemini::InputType::kText, text,
                                    /*should_auto_submit=*/true);
}

// Creates an actor task for `request` with `preapprovedSensitiveSites`,
// attaching the target WebState, and invokes `completionBlock` with whether
// creation succeeded.
- (void)createTaskForRequest:(GeminiCreateTaskRequest*)request
    preapprovedSensitiveSites:
        (std::vector<actor::HostSuffix>)preapprovedSensitiveSites
              completionBlock:(CreateTaskCompletionBlock)completionBlock {
  CHECK(_webStateList);
  CHECK(_actorService);
  CHECK(_policyChecker);
  NSString* conversationID = [request.conversationID copy];
  CHECK(conversationID.length > 0);
  if (!_prefService ||
      !_prefService->GetBoolean(prefs::kIOSGeminiAutoBrowseSetting) ||
      !_lastPromptedWebStateID.valid()) {
    AnswerCreateTask(completionBlock, NO);
    return;
  }

  // TODO(crbug.com/594956462): Resolve the tab across all Browser windows on
  // iPad in case the user drags the tab to another window before the task
  // starts.
  web::WebState* targetWebState = GetWebState(
      _webStateList,
      WebStateSearchCriteria{.identifier = _lastPromptedWebStateID});
  if (!targetWebState) {
    // The remembered tab was closed before the server created the task: the
    // task is not created on another tab.
    AnswerCreateTask(completionBlock, NO);
    return;
  }

  std::string conversationIDString = base::SysNSStringToUTF8(conversationID);
  actor::ActorTaskOptions options(
      base::SysNSStringToUTF8(request.title),
      actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              conversationIDString}),
      _policyChecker);
  options.initial_web_state = targetWebState;
  options.preapproved_sensitive_sites = std::move(preapprovedSensitiveSites);
  __weak GeminiActuationHandler* weakSelf = self;
  actor::ActorTaskId taskID = _actorService->CreateTask(
      std::move(options),
      base::BindOnce(&FinishCreateTask, weakSelf, _actorService->GetWeakPtr(),
                     completionBlock));
  _actorService->SetNavigationConfirmationCallback(
      taskID, base::BindRepeating(&ConfirmNavigationWithProvider, weakSelf,
                                  conversationID));
  // The task starts on the prompted tab, so that it always controls a tab. It
  // moves to a new tab if its first actions call for one.
  _taskTabs[taskID] =
      TaskTab{.web_state_id = targetWebState->GetUniqueIdentifier()};
  _conversationToTaskIDMap[std::move(conversationIDString)] = taskID;
}

- (void)finishCreateTaskWithID:(actor::ActorTaskId)taskID
                       success:(BOOL)success
               completionBlock:(CreateTaskCompletionBlock)completionBlock {
  if (!success) {
    [self forgetTask:taskID];
  }
  AnswerCreateTask(completionBlock, success);
}

- (AuthenticationService*)authenticationService {
  return _authenticationService.get();
}

// Returns the active task ID mapped to `conversationID`, or a null ID.
- (actor::ActorTaskId)taskIDForConversationID:(NSString*)conversationID {
  if (conversationID.length == 0) {
    return actor::ActorTaskId();
  }
  auto it =
      _conversationToTaskIDMap.find(base::SysNSStringToUTF8(conversationID));
  return it != _conversationToTaskIDMap.end() ? it->second
                                              : actor::ActorTaskId();
}

// Removes all local tracking state for `taskID` and returns its Gemini
// conversation ID if `taskID` was tracked and the ID is non-empty, or nil
// otherwise.
- (NSString*)forgetTask:(actor::ActorTaskId)taskID {
  _taskTabs.erase(taskID);
  NSString* conversationID = nil;
  std::erase_if(_conversationToTaskIDMap, [&](const auto& entry) {
    if (entry.second != taskID) {
      return false;
    }
    conversationID = base::SysUTF8ToNSString(entry.first);
    return true;
  });
  return conversationID.length > 0 ? conversationID : nil;
}

// Executes actions on the task's controlled WebState.
- (void)handlePerformActionsWithTaskID:(actor::ActorTaskId)taskID
                               request:(GeminiActuationRequest*)request
                       completionBlock:
                           (ActuationCompletionBlock)completionBlock {
  auto it = _taskTabs.find(taskID);
  CHECK(it != _taskTabs.end());
  TaskTab& taskTab = it->second;
  CHECK(taskTab.web_state_id.valid());
  if (taskTab.binding == TaskTabBinding::kMoving) {
    completionBlock(MakeRequestPendingResponse());
    return;
  }

  std::optional<std::vector<optimization_guide::proto::Action>> actions =
      ParseActionsFromRequest(request);
  if (!actions.has_value()) {
    completionBlock([[GeminiActuationResponse alloc]
        initWithResultCode:actor::mojom::ActionResultCode::kArgumentsInvalid
              errorMessage:"Failed to parse action proto"]);
    return;
  }

  const bool wantsNewWebState =
      taskTab.binding == TaskTabBinding::kAwaitingFirstActions &&
      !actions->empty() && ActionWantsNewWebState(actions->front());
  if (!wantsNewWebState) {
    if (!actions->empty()) {
      taskTab.binding = TaskTabBinding::kSettled;
    }
    [self performActions:std::move(*actions)
        droppedActionCount:0
             forTaskWithID:taskID
                webStateID:taskTab.web_state_id
                   request:request
           completionBlock:completionBlock];
    return;
  }

  web::WebState* webState =
      GetWebState(_webStateList,
                  WebStateSearchCriteria{.identifier = taskTab.web_state_id});
  if (webState && !IsEmptyTab(webState)) {
    // The new tab is only shown to a user who is still on the prompted tab.
    const bool inBackground = _webStateList->GetActiveWebState() != webState;
    __weak GeminiActuationHandler* weakSelf = self;
    taskTab.binding = TaskTabBinding::kMoving;
    _actorService->CreateActorWebState(
        taskID, webState,
        {.in_background = inBackground, .replace_initiator = true},
        base::BindOnce(&FinishMovingTask, weakSelf, taskID, std::move(*actions),
                       request, completionBlock));
    return;
  }

  // The task stays on its tab, which shows no page.
  taskTab.binding = TaskTabBinding::kSettled;
  const size_t droppedActionCount = DropLeadingCreateTab(*actions);
  [self performActions:std::move(*actions)
      droppedActionCount:droppedActionCount
           forTaskWithID:taskID
              webStateID:taskTab.web_state_id
                 request:request
         completionBlock:completionBlock];
}

// Returns whether the task `taskID` is being moved to a new WebState.
- (BOOL)isTaskMovingToNewWebState:(actor::ActorTaskId)taskID {
  auto it = _taskTabs.find(taskID);
  return it != _taskTabs.end() && it->second.binding == TaskTabBinding::kMoving;
}

- (void)finishMovingTaskWithID:(actor::ActorTaskId)taskID
                        result:(actor::CreateActorWebStateResult)result
                       actions:(std::vector<optimization_guide::proto::Action>)
                                   actions
                       request:(GeminiActuationRequest*)request
               completionBlock:(ActuationCompletionBlock)completionBlock {
  auto it = _taskTabs.find(taskID);
  if (!_actorService || it == _taskTabs.end()) {
    completionBlock(MakeTaskWentAwayResponse());
    return;
  }
  TaskTab& taskTab = it->second;

  if (!result.has_value()) {
    // The task did not move: it still has to for the first actions it
    // performs.
    taskTab.binding = TaskTabBinding::kAwaitingFirstActions;
    if (result.error() != actor::mojom::ActionResultCode::kTaskPaused) {
      GeminiActuationResponse* response = [[GeminiActuationResponse alloc]
          initWithResultCode:result.error()
                errorMessage:"Failed to move the task to a new tab."];
      [self forgetTaskIfWentAway:taskID withResponse:response];
      completionBlock(response);
      return;
    }
    // The actions of a paused task are skipped, so they are performed as is.
    [self performActions:std::move(actions)
        droppedActionCount:0
             forTaskWithID:taskID
                webStateID:taskTab.web_state_id
                   request:request
           completionBlock:completionBlock];
    return;
  }

  const web::WebStateID newID = result.value();
  taskTab.web_state_id = newID;
  taskTab.binding = TaskTabBinding::kSettled;

  const size_t droppedActionCount = DropLeadingCreateTab(actions);
  [self performActions:std::move(actions)
      droppedActionCount:droppedActionCount
           forTaskWithID:taskID
              webStateID:newID
                 request:request
         completionBlock:completionBlock];
}

// Performs `actions` for the task `taskID` on the WebState `webStateID`.
// `droppedActionCount` is the number of leading actions of `request` that are
// not in `actions`.
- (void)performActions:(std::vector<optimization_guide::proto::Action>)actions
    droppedActionCount:(size_t)droppedActionCount
         forTaskWithID:(actor::ActorTaskId)taskID
            webStateID:(web::WebStateID)webStateID
               request:(GeminiActuationRequest*)request
       completionBlock:(ActuationCompletionBlock)completionBlock {
  const SessionID windowID = _browserId.value_or(SessionID::InvalidValue());
  for (optimization_guide::proto::Action& action : actions) {
    InjectDataIntoAction(action, webStateID, windowID);
  }

  actor::PerformActionsCallback actionsCallback =
      base::BindOnce(&MakePerformActionsResponse, droppedActionCount)
          .Then([self responseCallbackForTaskID:taskID
                                completionBlock:completionBlock]);

  _actorService->PerformActions(
      taskID, std::move(actions), base::SysNSStringToUTF8(request.taskUpdate),
      ParseWritableMainframeOrigins(request.addedWritableMainframeOrigins),
      std::move(actionsCallback));
}

// Prompts the user to confirm `yieldAction.messageToUser` with an optional
// suggested response and answers with their typed reply.
- (void)handleConfirmationYieldWithTaskID:(actor::ActorTaskId)taskID
                              yieldAction:(GeminiYieldAction*)yieldAction
                          completionBlock:
                              (ActuationCompletionBlock)completionBlock {
  CHECK(yieldAction);
  // A missing or blank `messageToUser` is considered malformed for an
  // intervention.
  NSString* messageToUser = TrimmedMessage(yieldAction.messageToUser);
  if (messageToUser.length == 0) {
    completionBlock([[GeminiActuationResponse alloc]
        initWithResultCode:actor::mojom::ActionResultCode::kArgumentsInvalid
              errorMessage:"Confirmation yield has no message."]);
    return;
  }

  actor::ConfirmationInterrupt confirmation{
      .message = base::SysNSStringToUTF8(messageToUser)};
  NSString* suggestedResponse =
      SuggestedResponseFromYield(yieldAction.suggestedResponses);
  if (suggestedResponse.length > 0) {
    confirmation.suggested_response =
        base::SysNSStringToUTF8(suggestedResponse);
  }
  [self interruptTaskWithID:taskID
                    request:std::move(confirmation)
            completionBlock:completionBlock];
}

// Asks the user `yieldAction.messageToUser` and answers with their typed reply.
- (void)handleClarificationYieldWithTaskID:(actor::ActorTaskId)taskID
                               yieldAction:(GeminiYieldAction*)yieldAction
                           completionBlock:
                               (ActuationCompletionBlock)completionBlock {
  CHECK(yieldAction);
  // A missing or blank `messageToUser` is considered malformed for an
  // intervention.
  NSString* messageToUser = TrimmedMessage(yieldAction.messageToUser);
  if (messageToUser.length == 0) {
    completionBlock([[GeminiActuationResponse alloc]
        initWithResultCode:actor::mojom::ActionResultCode::kArgumentsInvalid
              errorMessage:"Clarification yield has no message."]);
    return;
  }

  actor::ClarificationInterrupt clarification{
      .message = base::SysNSStringToUTF8(messageToUser)};
  [self interruptTaskWithID:taskID
                    request:std::move(clarification)
            completionBlock:completionBlock];
}

// Hands browser control to the user with `yieldAction.messageToUser` and
// answers once they resume the task.
- (void)handleUserTakeoverYieldWithTaskID:(actor::ActorTaskId)taskID
                              yieldAction:(GeminiYieldAction*)yieldAction
                          completionBlock:
                              (ActuationCompletionBlock)completionBlock {
  CHECK(yieldAction);
  // A missing or blank `messageToUser` is considered malformed for an
  // intervention.
  NSString* messageToUser = TrimmedMessage(yieldAction.messageToUser);
  if (messageToUser.length == 0) {
    completionBlock([[GeminiActuationResponse alloc]
        initWithResultCode:actor::mojom::ActionResultCode::kArgumentsInvalid
              errorMessage:"User takeover yield has no message."]);
    return;
  }

  actor::TakeoverInterrupt takeover{.message =
                                        base::SysNSStringToUTF8(messageToUser)};
  [self interruptTaskWithID:taskID
                    request:std::move(takeover)
            completionBlock:completionBlock];
}

// Interrupts `taskID` with `request` and answers with the user's reply.
- (void)interruptTaskWithID:(actor::ActorTaskId)taskID
                    request:(actor::InterruptRequest)request
            completionBlock:(ActuationCompletionBlock)completionBlock {
  if ([self isTaskMovingToNewWebState:taskID]) {
    completionBlock(MakeRequestPendingResponse());
    return;
  }
  actor::InterventionResultCallback<actor::InterruptTaskResult>
      interruptCallback =
          base::BindOnce(&MakeInterruptTaskResultResponse)
              .Then([self responseCallbackForTaskID:taskID
                                    completionBlock:completionBlock]);
  _actorService->InterruptTask(taskID, std::move(request),
                               std::move(interruptCallback));
}

// Returns a callback that forgets `taskID` (and stops the active Gemini
// response for externally stopped owned tasks) if the response says it went
// away, then answers `completionBlock`, even if `self` was deallocated.
// Assumes `completionBlock` is non-nil.
- (base::OnceCallback<void(GeminiActuationResponse*)>)
    responseCallbackForTaskID:(actor::ActorTaskId)taskID
              completionBlock:(ActuationCompletionBlock)completionBlock {
  CHECK(completionBlock);
  __weak __typeof(self) weakSelf = self;
  return base::BindOnce(
             [](__typeof(self) strongSelf, actor::ActorTaskId task_id,
                GeminiActuationResponse* response) {
               [strongSelf forgetTaskIfWentAway:task_id withResponse:response];
               return response;
             },
             weakSelf, taskID)
      .Then(base::BindOnce(completionBlock));
}

// Forgets `taskID` if `response` says it went away so follow-up requests are
// rejected, and invokes `StopGeminiResponse()` before invoking
// `completionBlock` for externally stopped owned tasks. Consuming tracking here
// also prevents a duplicate call when
// `actorServiceDidStopTaskWithID:sourceInfo:finalState:` runs.
- (void)forgetTaskIfWentAway:(actor::ActorTaskId)taskID
                withResponse:(GeminiActuationResponse*)response {
  if (response.resultCode != actor::mojom::ActionResultCode::kTaskWentAway) {
    return;
  }
  if (NSString* conversationID = [self forgetTask:taskID]) {
    ios::provider::StopGeminiResponse(conversationID);
  }
}

// Clears navigation confirmation, forgets local tracking for `taskID` so
// follow-up requests are rejected immediately, and enqueues a stop on
// `ActorService`.
- (void)stopTaskWithID:(actor::ActorTaskId)taskID
                reason:(actor::ActorTaskStoppedReason)reason {
  _actorService->SetNavigationConfirmationCallback(taskID, {});
  [self forgetTask:taskID];
  _actorService->StopTask(taskID, reason);
}

// Stops every task created by this handler with `reason`. The tasks are
// forgotten right away, so their follow-up requests are rejected; in-flight
// requests are answered with `kTaskWentAway` once the enqueued stops run.
- (void)stopAllTasksWithReason:(actor::ActorTaskStoppedReason)reason {
  if (!_actorService) {
    return;
  }
  // `stopTaskWithID:reason:` erases from the maps.
  auto conversations = std::exchange(_conversationToTaskIDMap, {});
  for (const auto& [_, taskID] : conversations) {
    [self stopTaskWithID:taskID reason:reason];
  }
}

// Stops the task and invokes `completionBlock`.
- (void)handleStopTaskWithID:(actor::ActorTaskId)taskID
                      reason:(actor::ActorTaskStoppedReason)reason
             completionBlock:(ActuationCompletionBlock)completionBlock {
  [self stopTaskWithID:taskID reason:reason];
  completionBlock([[GeminiActuationResponse alloc]
           initWithResultCode:actor::mojom::ActionResultCode::kOk
                 userResponse:nil
      serializedActionsResult:nil]);
}

@end
