// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actor_task_store.h"

#import <optional>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/check_op.h"
#import "base/ios/block_types.h"
#import "base/ios/crb_protocol_observers.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/not_fatal_until.h"
#import "base/notreached.h"
#import "base/types/expected.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/crb_protocol_observers_util.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actuation_worklog_builders.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Returns the item ending the worklog of a task that reached the terminal
// `state`. Tasks without a success or failure outcome, e.g. stopped ones, show
// that they ended.
ActuationWorklogItem* TaskEndItemForState(actor::ActorTaskState state) {
  switch (state) {
    case actor::ActorTaskState::kFinished:
      return ActuationWorklogItemForTaskDone();
    case actor::ActorTaskState::kFailed:
      return ActuationWorklogItemForTaskFailed(l10n_util::GetNSString(
          IDS_IOS_GEMINI_ACTUATION_TASK_FAILED_SUBTITLE));
    case actor::ActorTaskState::kCancelled:
      return ActuationWorklogItemForTaskEnded();
    case actor::ActorTaskState::kInit:
    case actor::ActorTaskState::kActing:
    case actor::ActorTaskState::kReflecting:
    case actor::ActorTaskState::kPausedByActor:
    case actor::ActorTaskState::kPausedByUser:
    case actor::ActorTaskState::kWaitingOnUser:
      NOTREACHED();
  }
}

// Returns whether `state` represents an actively running task (not waiting on
// the user, paused, or terminal).
bool IsActuationActive(actor::ActorTaskState state) {
  switch (state) {
    case actor::ActorTaskState::kInit:
    case actor::ActorTaskState::kActing:
    case actor::ActorTaskState::kReflecting:
      return true;
    case actor::ActorTaskState::kWaitingOnUser:
    case actor::ActorTaskState::kPausedByActor:
    case actor::ActorTaskState::kPausedByUser:
    case actor::ActorTaskState::kCancelled:
    case actor::ActorTaskState::kFinished:
    case actor::ActorTaskState::kFailed:
      return false;
  }
}

// Returns whether `item` duplicates the trailing `last_item` and should be
// skipped when appended.
bool IsDuplicateOfLastItem(ActuationWorklogItem* item,
                           ActuationWorklogItem* last_item) {
  if (!last_item) {
    return false;
  }
  const ActuationWorklogItemStyle style = item.style;
  if (style != last_item.style) {
    return false;
  }
  switch (style) {
    case ActuationWorklogItemStyle::kSimple:
      return [last_item.title isEqualToString:item.title];
    case ActuationWorklogItemStyle::kLabeledFreeform:
      // Avoids duplicating a prompt shown again after resuming from outside
      // the worklog; resuming from the paused intervention or its minimized
      // header button appends "Task continues" first, so the prompt is then
      // appended again.
      return [last_item.subtitle isEqualToString:item.subtitle];
    case ActuationWorklogItemStyle::kLabeled:
    case ActuationWorklogItemStyle::kCard:
    case ActuationWorklogItemStyle::kFreeform:
      return false;
  }
}

}  // namespace

@interface GeminiActorTaskStore () <GeminiInterventionDelegate>
@end

@implementation GeminiActorTaskStore {
  // Null once disconnected or if the task couldn't be observed.
  raw_ptr<actor::ActorService> _actorService;
  // Observers of the worklog.
  CRBProtocolObservers<ActorTaskDataSourceObserver>* _observers;
  // Title of the task.
  NSString* _taskTitle;
  // Current state of the task.
  actor::ActorTaskState _taskState;
  // Entries of the worklog, in display order, solely owned by the store.
  NSMutableArray<ActuationWorklogEntry*>* _entries;
  // Latest appended task update, shown as the current step in the header.
  NSString* _latestTaskUpdate;
  // Pending intervention, if any.
  GeminiIntervention* _pendingIntervention;
  // Latest published state, `nil` until the task is registered.
  ActuationWorklogState* _state;
}

- (instancetype)initWithTaskID:(actor::ActorTaskId)taskID
                  actorService:(actor::ActorService*)actorService {
  self = [super init];
  if (self) {
    _taskID = taskID;
    _taskState = actor::ActorTaskState::kInit;
    _observers =
        static_cast<CRBProtocolObservers<ActorTaskDataSourceObserver>*>(
            [CRBProtocolObservers
                observersWithProtocol:@protocol(ActorTaskDataSourceObserver)]);
    _entries = [NSMutableArray array];
    if (actorService && actorService->AddTaskUpdatesObserver(taskID, self)) {
      _actorService = actorService;
      _actorService->SetTaskInterventionDelegate(taskID, self);
    }
  }
  return self;
}

- (void)disconnect {
  // TODO(crbug.com/594955533): A pending intervention or suggestion selection
  // is dropped without an answer, leaving the task in `kWaitingOnUser`.
  // Re-surface it once the store outlives the container.
  if (_actorService) {
    _actorService->SetTaskInterventionDelegate(_taskID, nil);
    _actorService->RemoveTaskUpdatesObserver(_taskID, self);
    _actorService = nullptr;
  }
  [self stopPendingIntervention];
  // The store is discarded after disconnecting, so nothing is published, but
  // the dropped intervention must not be replayed to a later observer.
  _state = nil;
}

#pragma mark - ActorTaskDataSource

- (ActuationWorklogState*)state {
  return _state;
}

- (void)addObserver:(id<ActorTaskDataSourceObserver>)observer {
  CHECK(observer);
  if (actor::ContainsObserver(_observers, observer)) {
    return;
  }
  [_observers addObserver:observer];
  [observer taskDataSource:self didUpdateState:_state];
}

- (void)removeObserver:(id<ActorTaskDataSourceObserver>)observer {
  [_observers removeObserver:observer];
}

#pragma mark - ActorTaskUpdatesObserver

- (void)
    didRegisterAsObserverForTaskID:(actor::ActorTaskId)taskID
                         taskTitle:(NSString*)taskTitle
                        taskUpdate:(NSString*)taskUpdate
                      currentState:(actor::ActorTaskState)state
                         webStates:
                             (const std::vector<base::WeakPtr<web::WebState>>&)
                                 webStates {
  _taskTitle = [taskTitle copy];
  _taskState = state;

  [self appendItem:ActuationWorklogItemForTaskStarted() toolType:std::nullopt];

  // The initial task update follows the task started item.
  [self appendTaskUpdate:taskUpdate toolType:std::nullopt];
  [self showTaskPausedInterventionIfNeeded];
  [self publishState];
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didChangeState:(actor::ActorTaskState)newState
              fromState:(actor::ActorTaskState)oldState {
  _taskState = newState;
  if (oldState == actor::ActorTaskState::kPausedByUser ||
      actor::IsTerminalState(newState)) {
    // The intervention is stale once the task resumes or ends.
    [self stopPendingIntervention];
  }
  // Live worklogs end like the ones of completed tasks.
  if (actor::IsTerminalState(newState) && !actor::IsTerminalState(oldState)) {
    [self appendItem:TaskEndItemForState(newState) toolType:std::nullopt];
  }
  [self showTaskPausedInterventionIfNeeded];
  [self publishState];
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
        willExecuteTool:(actor::ToolType)toolType
             taskUpdate:(NSString*)taskUpdate
             onWebState:(const base::WeakPtr<web::WebState>&)webState {
  if ([self appendTaskUpdate:taskUpdate toolType:toolType]) {
    [self publishState];
  }
}

#pragma mark - ActorTaskInterventionDelegate

- (void)actorTask:(actor::ActorTaskId)taskID
    selectFromSuggestions:(NSArray<ActorFormSuggestion*>*)suggestions
                 callback:(ActorSuggestionSelectionCallback)callback {
  CHECK(callback);
  CHECK(!_pendingIntervention, base::NotFatalUntil::M165);
  GeminiIntervention* intervention =
      [GeminiIntervention suggestionSelectionWithSuggestions:suggestions
                                                    callback:callback];
  if (!intervention) {
    callback(base::unexpected(actor::InterventionDelegateError::kUnsupported));
    return;
  }
  [self startIntervention:intervention];
}

- (void)actorTaskDidCancelSuggestionSelection:(actor::ActorTaskId)taskID {
  // Only an intervention offering suggestions is a suggestion selection.
  if (!_pendingIntervention.suggestions) {
    return;
  }
  [self stopPendingIntervention];
  [self publishState];
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestConfirmationWithMessage:(NSString*)message
                 suggestedResponse:(NSString*)suggestedResponse
                          callback:(ActorConfirmationCallback)callback {
  [self requestAnswerWithMessage:message
                     placeholder:suggestedResponse
                        callback:callback];
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestNavigationConfirmationForDomain:(NSString*)domain
                                  callback:(ActorNavigationConfirmationCallback)
                                               callback {
  CHECK(callback);
  [self startIntervention:[GeminiIntervention
                              navigationConfirmationForDomain:domain
                                                     callback:callback]];
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestClarificationWithMessage:(NSString*)message
                           callback:(ActorClarificationCallback)callback {
  [self requestAnswerWithMessage:message placeholder:nil callback:callback];
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestUserTakeoverWithPrompt:(std::optional<actor::TakeoverPrompt>)prompt
               completionCallback:(ActorTakeoverCallback)completionCallback {
  CHECK(completionCallback);
  CHECK(!_pendingIntervention, base::NotFatalUntil::M165);
  if (prompt) {
    // Tells the delegate once the user accepted to take over.
    __weak __typeof(self) weakSelf = self;
    ProceduralBlock startCallback = prompt->start_callback();
    prompt = actor::TakeoverPrompt(prompt->message(), ^{
      startCallback();
      [weakSelf didStartUserTakeover];
    });
  }
  [self startIntervention:[GeminiIntervention
                              takeoverWithPrompt:std::move(prompt)
                              completionCallback:completionCallback]];
}

#pragma mark - ActorTaskActionHandler

- (void)resolveInterventionWithAction:(ActuationInterventionAction*)action {
  ActuationInterventionData* intervention = _pendingIntervention.data;
  if (!intervention || !action ||
      [intervention.actions indexOfObjectIdenticalTo:action] == NSNotFound) {
    return;
  }
  [self finishPendingInterventionIfResolved:[_pendingIntervention
                                                handleAction:action]];
}

- (void)resolveIntervention:(ActuationInterventionData*)intervention
                  withReply:(NSString*)reply {
  // Ignore text typed for an ended or non-input intervention.
  if (!intervention || _pendingIntervention.data != intervention ||
      intervention.type != ActuationInterventionType::kInput) {
    return;
  }
  [self finishPendingInterventionIfResolved:[_pendingIntervention
                                                handleReply:reply]];
}

- (void)selectSuggestionAtIndex:(NSInteger)index {
  [self finishPendingInterventionIfResolved:[_pendingIntervention
                                                handleSelectionAtIndex:index]];
}

- (void)stopTask {
  if (!_actorService) {
    return;
  }
  _actorService->StopTask(_taskID,
                          actor::ActorTaskStoppedReason::kStoppedByUser);
}

- (void)pauseTask {
  if (!_actorService) {
    return;
  }
  _actorService->PauseTask(_taskID);
}

#pragma mark - GeminiInterventionDelegate

- (ActuationWorklogEntry*)intervention:(GeminiIntervention*)intervention
                   appendEntryWithItem:(ActuationWorklogItem*)item {
  CHECK(intervention);
  CHECK(item);
  if (intervention != _pendingIntervention) {
    return nil;
  }
  return [self appendItem:item toolType:std::nullopt];
}

- (void)intervention:(GeminiIntervention*)intervention
         removeEntry:(ActuationWorklogEntry*)entry {
  CHECK(intervention);
  CHECK(entry);
  if (intervention != _pendingIntervention) {
    return;
  }
  [_entries removeObjectIdenticalTo:entry];
}

- (ActuationWorklogEntry*)intervention:(GeminiIntervention*)intervention
                          replaceEntry:(ActuationWorklogEntry*)entry
                              withItem:(ActuationWorklogItem*)item {
  CHECK(intervention);
  CHECK(entry);
  CHECK(item);
  if (intervention != _pendingIntervention) {
    return nil;
  }
  if (_entries.lastObject != entry) {
    return nil;
  }
  ActuationWorklogEntry* newEntry =
      [[ActuationWorklogEntry alloc] initWithItem:item chip:nil];
  _entries[_entries.count - 1] = newEntry;
  return newEntry;
}

- (void)interventionDidChange:(GeminiIntervention*)intervention {
  CHECK(intervention);
  if (intervention != _pendingIntervention) {
    return;
  }
  [self publishState];
}

#pragma mark - Private

// Resumes the task paused by the user.
- (void)resumeTask {
  if (!_actorService) {
    return;
  }
  _actorService->ResumeTask(_taskID);
}

// Appends a simple item for `taskUpdate` unless it is empty or matches the last
// worklog entry. Returns whether an item was appended.
- (BOOL)appendTaskUpdate:(NSString*)taskUpdate
                toolType:(std::optional<actor::ToolType>)toolType {
  // TODO(crbug.com/555839522): Support updating the tool chip even when the
  // `taskUpdate` is empty or deduplicated.
  if (taskUpdate.length == 0 ||
      ![self appendItem:[ActuationWorklogItem simpleItemWithTitle:taskUpdate]
               toolType:toolType]) {
    return NO;
  }
  _latestTaskUpdate = [taskUpdate copy];
  return YES;
}

// Appends an entry for `item` with the chip of `toolType` unless it duplicates
// the trailing entry per `IsDuplicateOfLastItem`. Returns the newly appended
// entry, or `nil` if deduplicated.
- (ActuationWorklogEntry*)appendItem:(ActuationWorklogItem*)item
                            toolType:(std::optional<actor::ToolType>)toolType {
  if (IsDuplicateOfLastItem(item, _entries.lastObject.item)) {
    return nil;
  }
  ActuationWorklogEntry* entry = [[ActuationWorklogEntry alloc]
      initWithItem:item
              chip:ActuationWorklogChipForToolType(toolType)];
  [_entries addObject:entry];
  return entry;
}

// Starts an answer intervention asking `message` with an optional input
// `placeholder`.
- (void)requestAnswerWithMessage:(NSString*)message
                     placeholder:(NSString*)placeholder
                        callback:(GeminiInterventionAnswerCallback)callback {
  CHECK_GT(message.length, 0u);
  CHECK(callback);
  CHECK(!_pendingIntervention, base::NotFatalUntil::M165);
  [self startIntervention:[GeminiIntervention answerWithMessage:message
                                                    placeholder:placeholder
                                                       callback:callback]];
}

// Tells the delegate that the user took over the task.
- (void)didStartUserTakeover {
  [self.delegate actorTaskStoreDidStartUserTakeover:self];
}

// Builds the state from the fields and sends it to the observers. Called once
// per change, so that observers are notified once.
- (void)publishState {
  GeminiIntervention* intervention = _pendingIntervention;
  _state = [[ActuationWorklogState alloc]
      initWithActuationActive:IsActuationActive(_taskState)
                     terminal:actor::IsTerminalState(_taskState)
                headerContent:ActuationHeaderContentVariantsForTask(
                                  _taskTitle, _taskState, _latestTaskUpdate,
                                  intervention.headerAction)
                      entries:_entries
                 intervention:intervention.data
                  suggestions:intervention.suggestions
      selectedSuggestionIndex:intervention
                                  ? intervention.selectedSuggestionIndex
                                  : NSNotFound
             suggestionsEntry:intervention.suggestionsEntry];
  [_observers taskDataSource:self didUpdateState:_state];
}

#pragma mark - Pending intervention

// Replaces the pending intervention with `intervention`, then publishes.
- (void)startIntervention:(GeminiIntervention*)intervention {
  [self setPendingIntervention:intervention];
  [self publishState];
}

// Stops any pending intervention and starts `intervention`, publishing its
// later changes, but not its start.
- (void)setPendingIntervention:(GeminiIntervention*)intervention {
  CHECK(intervention);
  [self stopPendingIntervention];
  _pendingIntervention = intervention;
  [intervention startWithDelegate:self];
}

// Drops the pending intervention if it is resolved, i.e. if `completion` is
// set, publishes, then runs `completion`.
- (void)finishPendingInterventionIfResolved:(ProceduralBlock)completion {
  if (!completion) {
    return;
  }
  [self stopPendingIntervention];
  [self publishState];
  // Called last, as it may synchronously resume the task.
  completion();
}

// Stops and drops the pending intervention, if any, without running its
// completion. Keeps `_pendingIntervention` set during `stop` so it can remove
// its unanswered pending entry before clearing the reference.
- (void)stopPendingIntervention {
  [_pendingIntervention stop];
  _pendingIntervention = nil;
}

// Shows the buttons resuming or ending the task if it is paused by the user.
// Doesn't publish, as callers publish once for the whole update.
- (void)showTaskPausedInterventionIfNeeded {
  if (_taskState != actor::ActorTaskState::kPausedByUser) {
    return;
  }
  __weak __typeof(self) weakSelf = self;
  ProceduralBlock resumeHandler = ^{
    [weakSelf resumeTask];
  };
  // Ending the task matches the close button.
  ProceduralBlock endHandler = ^{
    [weakSelf stopTask];
  };
  [self setPendingIntervention:
            [GeminiIntervention
                taskPausedInterventionWithResumeHandler:resumeHandler
                                             endHandler:endHandler]];
}

@end
