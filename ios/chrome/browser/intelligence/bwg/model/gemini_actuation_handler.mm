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
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/sessions/core/session_id.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_lifecycle_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_data_types.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_utils.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/gurl.h"
#import "url/origin.h"

@interface GeminiActuationHandler () <ActorTaskLifecycleObserver>

// Forgets `taskID` if `response` says it went away, so that follow-up requests
// are rejected.
- (void)forgetTaskIfWentAway:(actor::ActorTaskId)taskID
                withResponse:(GeminiActuationResponse*)response;

@end

namespace {

// The MIME type for PNG screenshots.
constexpr char kPNGMimeType[] = "image/png";

// Returned to the SDK as the user's answer once a confirmation prompt has been
// accepted. Acceptance is the only answer the prompt can report for now.
// TODO(crbug.com/571050191): Get the string approved and decide whether it
// should be localized.
NSString* const kConfirmationUserResponse =
    @"I agree with what you wanted me to confirm. Please proceed.";

// Title of confirmation prompts.
// TODO(crbug.com/573515833): Localize the title.
constexpr char kConfirmationTitle[] = "Input needed";

// Label of the confirming button of confirmation prompts.
// TODO(crbug.com/573515833): Localize the button text.
constexpr char kConfirmationButtonText[] = "Continue";

// Populates a TabObservation proto with data from a PageContext.
void PopulateTabObservationFromPageContext(
    optimization_guide::proto::TabObservation* tabObservation,
    const optimization_guide::proto::PageContext& pageContext) {
  if (pageContext.has_annotated_page_content()) {
    *tabObservation->mutable_annotated_page_content() =
        pageContext.annotated_page_content();
  }

  if (pageContext.has_tab_screenshot()) {
    std::string decodedScreenshot;
    if (base::Base64Decode(pageContext.tab_screenshot(), &decodedScreenshot)) {
      tabObservation->set_screenshot(decodedScreenshot.data(),
                                     decodedScreenshot.size());
      tabObservation->set_screenshot_mime_type(kPNGMimeType);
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
    case PageContextWrapperError::kForceDetachError:
    case PageContextWrapperError::kInnerTextError:
    case PageContextWrapperError::kPageUnsafeError:
      return optimization_guide::proto::TabObservation::
          TAB_OBSERVATION_FETCH_ERROR;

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
        tabObservation, *response.page_context_response.value());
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

// Returns the response for an answered confirmation interrupt.
GeminiActuationResponse* MakeConfirmationResponse(
    const actor::InterruptTaskResult& result) {
  switch (result.reply.response()) {
    case actor::InterruptResponse::kConfirmed:
      return MakeObservedInterruptResponse(kConfirmationUserResponse,
                                           result.observation.get());
    case actor::InterruptResponse::kAnswered:
      // Only a `ClarificationInterrupt` is answered, and none is sent yet.
      // TODO(crbug.com/567036896): Return the answer as the user response.
      NOTREACHED();
    case actor::InterruptResponse::kPausedAndResumed:
      return MakeObservedInterruptResponse(/*userResponse=*/nil,
                                           result.observation.get());
  }
  NOTREACHED();
}

// Returns whether `code` answers a `PerformActions` request as a whole, rather
// than reporting the failure of one of its actions.
bool IsWholeRequestResultCode(actor::mojom::ActionResultCode code) {
  switch (code) {
    case actor::mojom::ActionResultCode::kTaskWentAway:
    case actor::mojom::ActionResultCode::kExecutionEngineExistingAction:
    case actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy:
      return true;
    default:
      return false;
  }
}

// Returns the response for the `result` of an act.
GeminiActuationResponse* MakePerformActionsResponse(
    const actor::PerformActionsResult& result) {
  optimization_guide::proto::ActionsResult actionsResult;

  // Record the first failing action index and error message.
  std::optional<size_t> failedActionIndex;
  bool was_paused = false;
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
        was_paused = true;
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
        static_cast<int32_t>(*failedActionIndex));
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

  if (was_paused && actionsResult.tabs_size() == 0) {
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

// Returns the response for the `result` of a confirmation interrupt.
GeminiActuationResponse* MakeConfirmationResultResponse(
    const actor::InterventionResult<actor::InterruptTaskResult>& result) {
  if (!result.has_value()) {
    return MakeErrorResponse(result.error());
  }
  return MakeConfirmationResponse(result.value());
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

// Parses serialized action protos from `request` and injects session data.
std::optional<std::vector<optimization_guide::proto::Action>>
ParseActionsFromRequest(GeminiActuationRequest* request,
                        web::WebStateID webStateID,
                        SessionID windowId) {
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
    InjectDataIntoAction(action, webStateID, windowId);
    actions.push_back(action);
  }
  return actions;
}

// Answers `completion_block` with `response`, forgetting the task on `handler`
// if it went away. Not a method of `handler`, as `handler` is nil when
// `disconnect` stopped the task: the posted `kTaskWentAway` reply runs after
// the handler is deallocated. The cleanup is then skipped, but the SDK still
// gets its answer.
void AnswerRequest(GeminiActuationHandler* handler,
                   actor::ActorTaskId task_id,
                   void (^completion_block)(GeminiActuationResponse*),
                   GeminiActuationResponse* response) {
  [handler forgetTaskIfWentAway:task_id withResponse:response];
  if (completion_block) {
    completion_block(response);
  }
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

// Forwards a navigation confirmation request for `navigation_origin` to
// `confirmation_block` and resolves `callback` with the decision.
void ForwardNavigationConfirmation(
    GeminiNavigationConfirmationBlock confirmation_block,
    const url::Origin& navigation_origin,
    actor::NavigationConfirmationDecisionCallback callback) {
  if (navigation_origin.opaque()) {
    std::move(callback).Run(false);
    return;
  }
  NSString* origin_string =
      base::SysUTF8ToNSString(navigation_origin.Serialize());
  auto [on_invoke, on_drop] = base::SplitOnceCallback(std::move(callback));
  __block actor::NavigationConfirmationDecisionCallback block_callback =
      std::move(on_invoke);
  __block base::ScopedClosureRunner fail_closed_runner(
      base::BindOnce(std::move(on_drop), false));
  confirmation_block(origin_string, ^(BOOL allowed) {
    if (block_callback) {
      std::ignore = fail_closed_runner.Release();
      std::move(block_callback).Run(allowed);
    }
  });
}

}  // namespace

@implementation GeminiActuationHandler {
  // The ActorService to use for actuating tasks.
  raw_ptr<actor::ActorService> _actorService;

  // The WebStateList to obtain the active WebState.
  raw_ptr<WebStateList> _webStateList;

  // The Browser ID. We use std::optional here because SessionID is not
  // default-constructible and cannot be declared as an Objective-C instance
  // variable directly.
  std::optional<SessionID> _browserId;

  // Map from task IDs to WebState IDs.
  std::map<actor::ActorTaskId, web::WebStateID> _taskToWebStateIDMap;

  // Identifier of the active `WebState` when the user last sent a chat message.
  web::WebStateID _lastPromptedWebStateID;
}

#pragma mark - Public

- (instancetype)initWithActorService:(actor::ActorService*)actorService
                        webStateList:(WebStateList*)webStateList
                           browserId:(SessionID)browserId {
  self = [super init];
  if (self) {
    _actorService = actorService;
    _webStateList = webStateList;
    _browserId = browserId;
    if (_actorService) {
      _actorService->AddTaskLifecycleObserver(self);
    }
  }
  return self;
}

- (void)disconnect {
  if (_actorService) {
    _actorService->RemoveTaskLifecycleObserver(self);
    for (const auto& [taskID, _] : _taskToWebStateIDMap) {
      _actorService->SetNavigationConfirmationCallback(taskID, {});
      _actorService->StopTask(taskID, actor::ActorTaskStoppedReason::kShutdown);
    }
    _actorService = nullptr;
  }
  _webStateList = nullptr;
  _taskToWebStateIDMap.clear();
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
  web::WebState* activeWebState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  // TODO(crbug.com/579485200): Reset `_lastPromptedWebStateID` on new chat or
  // conversation switch.
  _lastPromptedWebStateID = activeWebState
                                ? activeWebState->GetUniqueIdentifier()
                                : web::WebStateID();
  // TODO(crbug.com/567037227): Answer pending clarification requests.
  // TODO(crbug.com/567036739): Stop paused tasks before sending.
  completion([[GeminiChatMessageResponse alloc] initWithShouldConsume:NO]);
}

#pragma mark - GeminiActuationDelegate

- (actor::ActorTaskId)createTaskWithTitle:(NSString*)title {
  actor::ActorTaskId taskID = actor::ActorTaskId();
  if (!_webStateList || !_actorService) {
    return taskID;
  }
  if (!_lastPromptedWebStateID.valid()) {
    // No chat message was intercepted, so there is no tab to act on.
    return taskID;
  }

  // TODO(crbug.com/579485200): Resolve the tab across all Browser windows on
  // iPad in case the user drags the tab to another window before the task
  // starts.
  web::WebState* targetWebState = GetWebState(
      _webStateList,
      WebStateSearchCriteria{.identifier = _lastPromptedWebStateID});
  if (!targetWebState) {
    // The remembered tab was closed before the server created the task: the
    // task is not created on another tab.
    return taskID;
  }

  // TODO(crbug.com/567036810): Set the conversation ID as the source ID.
  taskID = _actorService->CreateTask(
      base::SysNSStringToUTF8(title),
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kGlic,
                            /*id=*/std::nullopt),
      /*allow_incognito_web_states=*/false);
  _actorService->AddControlledWebState(taskID, targetWebState);
  _taskToWebStateIDMap[taskID] = targetWebState->GetUniqueIdentifier();
  return taskID;
}

- (void)dispatchActuationRequest:(GeminiActuationRequest*)request
                       forTaskID:(actor::ActorTaskId)taskID
                 completionBlock:(void (^)(GeminiActuationResponse* response))
                                     completionBlock {
  CHECK(request);
  CHECK(completionBlock);

  if (!_actorService ||
      _taskToWebStateIDMap.find(taskID) == _taskToWebStateIDMap.end()) {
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
      case GeminiYieldReason::kUserTakeover:
      case GeminiYieldReason::kUnknownReason:
        // TODO(crbug.com/567097523): Interrupt and prompt the user for
        // clarification once `ActorTask` supports it.
        // TODO(crbug.com/567096140): Interrupt and hand control to the user
        // once `ActorTask` supports takeover.
        // TODO(crbug.com/567040651): Interrupt the task until the user resumes
        // it.
        completionBlock(MakeUnsupportedYieldResponse());
        break;
      case GeminiYieldReason::kTaskComplete:
        [self handleStopTaskWithID:taskID
                            reason:actor::ActorTaskStoppedReason::kTaskComplete
                   completionBlock:completionBlock];
        break;
      case GeminiYieldReason::kIrrelevantUserInput:
        // TODO(crbug.com/559737665): Track Desktop experiment to pause or
        // re-prompt rather than stopping the task with a model error.
        [self handleStopTaskWithID:taskID
                            reason:actor::ActorTaskStoppedReason::kModelError
                   completionBlock:completionBlock];
        break;
    }
    return;
  }

  [self handlePerformActionsWithTaskID:taskID
                               request:request
                       completionBlock:completionBlock];
}

- (void)addTaskUpdatesObserver:(id<ActorTaskUpdatesObserver>)observer
                     forTaskID:(actor::ActorTaskId)taskID {
  // TODO(crbug.com/496163970): Implement and test.
}

- (void)setTaskInterventionDelegate:(id<ActorTaskInterventionDelegate>)delegate
                          forTaskID:(actor::ActorTaskId)taskID {
  // TODO(crbug.com/496163970): Implement and test.
}

- (void)setNavigationConfirmationHandler:
            (GeminiNavigationConfirmationBlock)handler
                               forTaskID:(actor::ActorTaskId)taskID {
  if (!_actorService || !_taskToWebStateIDMap.contains(taskID)) {
    return;
  }
  actor::NavigationConfirmationCallback callback =
      handler ? base::BindRepeating(&ForwardNavigationConfirmation, handler)
              : actor::NavigationConfirmationCallback();
  _actorService->SetNavigationConfirmationCallback(taskID, std::move(callback));
}

#pragma mark - ActorTaskLifecycleObserver

- (void)actorServiceDidStartTaskWithID:(actor::ActorTaskId)taskID
                            sourceInfo:
                                (const actor::TaskSourceInfo&)sourceInfo {
  // No-op: `GeminiActuationHandler` only reacts to task stops.
}

// Forgets tasks stopped elsewhere, so that follow-up requests are rejected.
- (void)actorServiceDidStopTaskWithID:(actor::ActorTaskId)taskID
                           sourceInfo:(const actor::TaskSourceInfo&)sourceInfo
                           finalState:(actor::ActorTaskState)finalState {
  _taskToWebStateIDMap.erase(taskID);
}

#pragma mark - Private

// Executes actions on the task's controlled WebState.
- (void)handlePerformActionsWithTaskID:(actor::ActorTaskId)taskID
                               request:(GeminiActuationRequest*)request
                       completionBlock:
                           (void (^)(GeminiActuationResponse*))completionBlock {
  web::WebStateID webStateID = [self webStateIDForTaskID:taskID];
  if (!webStateID.valid() ||
      !_actorService->GetWebStateForID(webStateID, taskID)) {
    // TODO(crbug.com/510404682): Handle tab closure during task execution
    // gracefully rather than failing the request.
    if (completionBlock) {
      completionBlock(MakeTabWentAwayResponse());
    }
    return;
  }

  std::optional<std::vector<optimization_guide::proto::Action>> actions =
      ParseActionsFromRequest(request, webStateID,
                              _browserId.value_or(SessionID::InvalidValue()));
  if (!actions.has_value()) {
    if (completionBlock) {
      completionBlock([[GeminiActuationResponse alloc]
          initWithResultCode:actor::mojom::ActionResultCode::kArgumentsInvalid
                errorMessage:"Failed to parse action proto"]);
    }
    return;
  }

  // TODO(crbug.com/568339898): Reject requests sent while the previous reply's
  // tab observation runs, once `ActorTask` covers it.
  __weak GeminiActuationHandler* weakSelf = self;
  auto actionsCallback = base::BindOnce(^(actor::PerformActionsResult result) {
    AnswerRequest(weakSelf, taskID, completionBlock,
                  MakePerformActionsResponse(result));
  });

  _actorService->PerformActions(
      taskID, std::move(*actions), base::SysNSStringToUTF8(request.taskUpdate),
      ParseWritableMainframeOrigins(request.addedWritableMainframeOrigins),
      std::move(actionsCallback));
}

// Asks the user to confirm `yieldAction.messageToUser` and answers with their
// choice.
- (void)handleConfirmationYieldWithTaskID:(actor::ActorTaskId)taskID
                              yieldAction:(GeminiYieldAction*)yieldAction
                          completionBlock:(void (^)(GeminiActuationResponse*))
                                              completionBlock {
  CHECK(yieldAction);
  // A missing `messageToUser` is considered malformed for an intervention.
  if (yieldAction.messageToUser.length == 0) {
    completionBlock([[GeminiActuationResponse alloc]
        initWithResultCode:actor::mojom::ActionResultCode::kArgumentsInvalid
              errorMessage:"Confirmation yield has no message."]);
    return;
  }

  web::WebStateID webStateID = [self webStateIDForTaskID:taskID];
  if (!webStateID.valid() ||
      !_actorService->GetWebStateForID(webStateID, taskID)) {
    // TODO(crbug.com/510404682): Handle tab closure during task execution
    // gracefully rather than failing the request.
    completionBlock(MakeTabWentAwayResponse());
    return;
  }

  actor::ConfirmationInterrupt confirmation;
  confirmation.title = kConfirmationTitle;
  confirmation.subtitle = base::SysNSStringToUTF8(yieldAction.messageToUser);
  confirmation.button_text = kConfirmationButtonText;
  // TODO(crbug.com/568339898): Reject requests sent while the previous reply's
  // tab observation runs, once `ActorTask` owns observations.
  __weak GeminiActuationHandler* weakSelf = self;
  _actorService->InterruptTask(
      taskID, std::move(confirmation),
      base::BindOnce(
          ^(actor::InterventionResult<actor::InterruptTaskResult> result) {
            AnswerRequest(weakSelf, taskID, completionBlock,
                          MakeConfirmationResultResponse(result));
          }));
}

- (void)forgetTaskIfWentAway:(actor::ActorTaskId)taskID
                withResponse:(GeminiActuationResponse*)response {
  if (response.resultCode == actor::mojom::ActionResultCode::kTaskWentAway) {
    _taskToWebStateIDMap.erase(taskID);
  }
}

// Stops the task and invokes `completionBlock`.
// `actorServiceDidStopTaskWithID:` is posted, so the task is forgotten here
// directly to reject follow-up requests with `kTaskWentAway`. Any in-flight
// request is still answered with `kTaskWentAway`.
- (void)handleStopTaskWithID:(actor::ActorTaskId)taskID
                      reason:(actor::ActorTaskStoppedReason)reason
             completionBlock:
                 (void (^)(GeminiActuationResponse*))completionBlock {
  _actorService->SetNavigationConfirmationCallback(taskID, {});
  _actorService->StopTask(taskID, reason);
  _taskToWebStateIDMap.erase(taskID);
  if (completionBlock) {
    completionBlock([[GeminiActuationResponse alloc]
             initWithResultCode:actor::mojom::ActionResultCode::kOk
                   userResponse:nil
        serializedActionsResult:nil]);
  }
}

// TODO(crbug.com/559608376): Query the active WebStateID directly from
// ActorService rather than storing a static map, to support dynamic tab changes
// during actuation.
- (web::WebStateID)webStateIDForTaskID:(actor::ActorTaskId)taskID {
  auto it = _taskToWebStateIDMap.find(taskID);
  if (it == _taskToWebStateIDMap.end()) {
    return web::WebStateID();
  }
  return it->second;
}
@end
