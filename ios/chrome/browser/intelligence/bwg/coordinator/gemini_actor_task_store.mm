// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actor_task_store.h"

#import <optional>

#import "base/check.h"
#import "base/check_op.h"
#import "base/ios/block_types.h"
#import "base/ios/crb_protocol_observers.h"
#import "base/memory/raw_ptr.h"
#import "base/not_fatal_until.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "base/types/expected.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/crb_protocol_observers_util.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_form_suggestion.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actuation_worklog_builders.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Point size of the SF symbols of the card items.
constexpr CGFloat kIconSize = 16.0;

// Icon size for SF symbols in accessory items.
constexpr CGFloat kAccessoryIconSize = 24.0;

// Masked password field to be displayed in credential selection card.
NSString* const kMaskedPassword = @"••••••••";

// TODO(crbug.com/573515833): Localize the strings.
// Title of the intervention card shown while the user paused the task.
NSString* const kTaskPausedCardTitle = @"Task paused";
// Label of the intervention button resuming the task paused by the user.
NSString* const kResumeTaskButtonText = @"Resume task";
// Label of the intervention button starting user takeover.
NSString* const kTakeOverTaskButtonText = @"Take over task";
// Label of the intervention button returning control after user takeover.
NSString* const kGiveBackTaskButtonText = @"Give back task";

// Runs `completion` with `base::ok()`, asserting the `kContinue` action.
void CompleteTakeover(ActorTakeoverCallback completion,
                      InterventionActionIdentifier identifier) {
  CHECK_EQ(identifier, InterventionActionIdentifier::kContinue);
  completion(base::ok());
}

// Creates an `ActuationWorklogItem` card for a non-federated credential
// `suggestion`.
ActuationWorklogItem* CardItemForNonFederatedCredential(
    ActorFormSuggestion* suggestion) {
  FormSuggestion* formSuggestion = suggestion.formSuggestion;
  NSString* username = formSuggestion.value;
  NSString* site = formSuggestion.displayDescription;
  UIImage* accessoryIcon = suggestion.icon;
  if (!accessoryIcon) {
    accessoryIcon =
        SymbolWithPointSize(SymbolGlobeAmericas, kAccessoryIconSize);
  }

  NSString* cardTitle =
      site.length > 0
          ? l10n_util::GetNSStringF(
                IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_TITLE_WITH_SITE,
                base::SysNSStringToUTF16(site))
          : l10n_util::GetNSString(
                IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_TITLE);
  NSString* cardSubtitle = l10n_util::GetNSString(
      IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_SUBTITLE);

  ActuationWorklogAccessoryItem* credentialAccessory =
      [[ActuationWorklogAccessoryItem alloc] initWithIcon:accessoryIcon
                                                    title:username ?: @""
                                                 subtitle:nil
                                               detailText:kMaskedPassword
                                               hasChevron:NO];

  return [ActuationWorklogItem
      cardItemWithTitle:cardTitle
               subtitle:cardSubtitle
                   icon:SymbolWithPointSize(SymbolPassword, kIconSize)
          accessoryItem:credentialAccessory];
}

// Creates an `ActuationWorklogItem` card for an address suggestion.
ActuationWorklogItem* CardItemForAddress(FormSuggestion* suggestion) {
  NSString* title = suggestion.value;
  NSString* description = suggestion.displayDescription;

  UIImage* accessoryIcon = nil;
  switch (suggestion.suggestionIconType) {
    case SuggestionIconType::kAccountHome:
      accessoryIcon = SymbolWithPointSize(SymbolHome, kAccessoryIconSize);
      break;
    case SuggestionIconType::kAccountWork:
      accessoryIcon = SymbolWithPointSize(SymbolWork, kAccessoryIconSize);
      break;
    case SuggestionIconType::kContact:
      accessoryIcon =
          SymbolWithPointSize(SymbolPersonCropCircle, kAccessoryIconSize);
      break;
    case SuggestionIconType::kNone:
      accessoryIcon = SymbolWithPointSize(SymbolLocation, kAccessoryIconSize);
      break;
    case SuggestionIconType::kUndoAutofill:
    case SuggestionIconType::kBackupPassword:
      NOTREACHED(base::NotFatalUntil::M165);
      break;
  }

  ActuationWorklogAccessoryItem* addressAccessory =
      [[ActuationWorklogAccessoryItem alloc]
          initWithIcon:accessoryIcon
                 title:title ?: @""
              subtitle:nil
            detailText:description.length > 0 ? description : nil
            hasChevron:NO];

  int cardTitleId =
      (suggestion.suggestionIconType == SuggestionIconType::kContact)
          ? IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CONTACT_TITLE
          : IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_ADDRESS_TITLE;

  return [ActuationWorklogItem
      cardItemWithTitle:l10n_util::GetNSString(cardTitleId)
               subtitle:nil
                   icon:nil
          accessoryItem:addressAccessory];
}

// Creates an `ActuationWorklogItem` card for a credit card suggestion.
ActuationWorklogItem* CardItemForCreditCard(FormSuggestion* suggestion) {
  NSString* title = suggestion.value;
  NSString* description = suggestion.displayDescription;

  UIImage* accessoryIcon = suggestion.icon;
  if (!accessoryIcon) {
    accessoryIcon = SymbolWithPointSize(SymbolCreditCard, kAccessoryIconSize);
  }

  NSString* cardTitle =
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_PAYMENT_TITLE);
  NSString* cardSubtitle = l10n_util::GetNSString(
      IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_PAYMENT_SUBTITLE);

  ActuationWorklogAccessoryItem* paymentAccessory =
      [[ActuationWorklogAccessoryItem alloc]
          initWithIcon:accessoryIcon
                 title:title ?: @""
              subtitle:nil
            detailText:description.length > 0 ? description : nil
            hasChevron:NO];

  return [ActuationWorklogItem
      cardItemWithTitle:cardTitle
               subtitle:cardSubtitle
                   icon:SymbolWithPointSize(SymbolCreditCard, kIconSize)
          accessoryItem:paymentAccessory];
}

// Creates an `ActuationWorklogItem` card for `suggestion`.
ActuationWorklogItem* CardItemForSuggestion(ActorFormSuggestion* suggestion) {
  switch (suggestion.type) {
    case autofill::SuggestionType::kPasswordEntry:
      return CardItemForNonFederatedCredential(suggestion);
    case autofill::SuggestionType::kAddressEntry:
      return CardItemForAddress(suggestion.formSuggestion);
    case autofill::SuggestionType::kCreditCardEntry:
      return CardItemForCreditCard(suggestion.formSuggestion);
    default:
      NOTREACHED(base::NotFatalUntil::M165);
      return nil;
  }
}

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

}  // namespace

@implementation GeminiActorTaskStore {
  // Null once disconnected or if the task couldn't be observed.
  raw_ptr<actor::ActorService> _actorService;
  // Observers of the worklog.
  CRBProtocolObservers<ActorTaskDataSourceObserver>* _observers;
  // Title of the task.
  NSString* _taskTitle;
  // Current state of the task.
  actor::ActorTaskState _taskState;
  // Entries of the worklog, in display order.
  NSMutableArray<ActuationWorklogEntry*>* _entries;
  // Latest appended task update, shown as the current step in the header.
  NSString* _latestTaskUpdate;
  // Pending intervention, if any.
  ActuationInterventionData* _intervention;
  // Completion of an action-based non-suggestions `_intervention`, called with
  // the identifier of the action the user resolves it with.
  void (^_interventionCompletion)(InterventionActionIdentifier);
  // Completion of a suggestions `_intervention`.
  ActorSuggestionSelectionCallback _suggestionsCompletion;
  // Completion of a clarification `_intervention`, called with the user's
  // answer.
  ActorClarificationCallback _clarificationCompletion;
  // Callback starting a pending takeover `_intervention` once the user accepts.
  ProceduralBlock _takeoverStartCompletion;
  // Completion of a pending takeover `_intervention`, held until takeover
  // starts.
  ActorTakeoverCallback _takeoverCompletion;
  // Suggestions selectable for `_suggestionsEntry`, if any.
  NSArray<ActorFormSuggestion*>* _suggestions;
  // Entry for which `_suggestions` are selectable.
  ActuationWorklogEntry* _suggestionsEntry;
  // Index in `_suggestions` of the suggestion resolved by the "Allow" action,
  // or `NSNotFound` if no suggestion selection is pending.
  NSInteger _selectedSuggestionIndex;
  // Worklog entry for the pending navigation confirmation prompt, cleared once
  // answered so unanswered entries are removed when discarded.
  ActuationWorklogEntry* _navigationConfirmationEntry;
  // Latest published state, `nil` until the task is registered.
  ActuationWorklogState* _state;
}

- (instancetype)initWithTaskID:(actor::ActorTaskId)taskID
                  actorService:(actor::ActorService*)actorService {
  self = [super init];
  if (self) {
    _taskID = taskID;
    _taskState = actor::ActorTaskState::kInit;
    _selectedSuggestionIndex = NSNotFound;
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
  [self discardIntervention];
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

- (void)didRegisterAsObserverForTaskID:(actor::ActorTaskId)taskID
                             taskTitle:(NSString*)taskTitle
                            taskUpdate:(NSString*)taskUpdate
                          currentState:(actor::ActorTaskState)state
                             webStates:(NSArray<NSNumber*>*)webStatesIDs {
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
    [self cancelSuggestionSelection];
    [self discardIntervention];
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
             onWebState:(web::WebStateID)webStateID {
  if ([self appendTaskUpdate:taskUpdate toolType:toolType]) {
    [self publishState];
  }
}

#pragma mark - ActorTaskInterventionDelegate

- (void)actorTask:(actor::ActorTaskId)taskID
    selectFromSuggestions:(NSArray<ActorFormSuggestion*>*)suggestions
                 callback:(ActorSuggestionSelectionCallback)callback {
  CHECK(callback);
  CHECK(!_intervention, base::NotFatalUntil::M165);
  CHECK(!_interventionCompletion, base::NotFatalUntil::M165);
  CHECK(!_suggestionsCompletion, base::NotFatalUntil::M165);
  CHECK(!_clarificationCompletion, base::NotFatalUntil::M165);
  CHECK(!_takeoverStartCompletion, base::NotFatalUntil::M165);
  CHECK(!_takeoverCompletion, base::NotFatalUntil::M165);

  CHECK_GT(suggestions.count, 0u);
  ActorFormSuggestion* suggestion = suggestions.firstObject;
  CHECK(suggestion.formSuggestion, base::NotFatalUntil::M165);

  NSString* manuallyEnterButtonText;
  switch (suggestion.type) {
    case autofill::SuggestionType::kPasswordEntry:
      manuallyEnterButtonText = l10n_util::GetNSString(
          IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_MANUAL_FILL_BUTTON);
      break;
    case autofill::SuggestionType::kAddressEntry:
    case autofill::SuggestionType::kCreditCardEntry:
      manuallyEnterButtonText = l10n_util::GetNSString(
          IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_MANUAL_FILL_BUTTON);
      break;
    default:
      NOTREACHED(base::NotFatalUntil::M165);
      break;
  }

  // Start loading before building `cardItem`. The update handler may run
  // synchronously on cache hits or asynchronously later; here `_intervention`
  // is still nil so a synchronous call no-ops while `suggestion.icon` is
  // populated for `cardItem`.
  __weak __typeof(self) weakSelf = self;
  __weak ActorFormSuggestion* weakSuggestion = suggestion;
  [suggestion loadIconWithUpdateHandler:^{
    [weakSelf didUpdateIconForSuggestion:weakSuggestion];
  }];

  ActuationWorklogItem* cardItem = CardItemForSuggestion(suggestion);
  if (!cardItem) {
    callback(base::unexpected(actor::InterventionDelegateError::kUnsupported));
    return;
  }
  _suggestionsEntry = [self appendItem:cardItem toolType:std::nullopt];
  _suggestions = [suggestions copy];
  _selectedSuggestionIndex = 0;
  _suggestionsCompletion = callback;

  // TODO(crbug.com/571139088): Prefix the secondary button with the SF symbol
  // "hand.tap".
  ActuationInterventionAction* manualAction =
      [[ActuationInterventionAction alloc]
          initWithIdentifier:InterventionActionIdentifier::kManuallyEnter
                       title:manuallyEnterButtonText];
  ActuationInterventionAction* allowAction = [[ActuationInterventionAction
      alloc]
      initWithIdentifier:InterventionActionIdentifier::kAllow
                   title:l10n_util::GetNSString(
                             IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_ALLOW_BUTTON)];
  _intervention = [ActuationInterventionData
      rowItemWithActions:@[ manualAction, allowAction ]];
  [self publishState];
}

- (void)actorTaskDidCancelSuggestionSelection:(actor::ActorTaskId)taskID {
  if ([self cancelSuggestionSelection]) {
    [self publishState];
  }
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestUserInterventionWithTitle:(NSString*)title
                            subtitle:(NSString*)subtitle
                          buttonText:(NSString*)buttonText
                            callback:(ActorConfirmationCallback)callback {
  CHECK(callback);
  [self showCardInterventionWithTitle:title
                             subtitle:subtitle
                           buttonText:buttonText
                    completionHandler:^{
                      callback(base::ok());
                    }];
  [self publishState];
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestNavigationConfirmationForDomain:(NSString*)domain
                                  callback:(ActorNavigationConfirmationCallback)
                                               callback {
  CHECK(callback);
  [self cancelSuggestionSelection];
  [self discardIntervention];

  NSString* title = l10n_util::GetNSStringF(
      IDS_IOS_ACTOR_WORKLOG_NAVIGATION_CONFIRMATION_TITLE,
      base::SysNSStringToUTF16(domain));
  NSString* subtitle = l10n_util::GetNSString(
      IDS_IOS_ACTOR_WORKLOG_NAVIGATION_CONFIRMATION_SUBTITLE);

  ActuationWorklogItem* item = [ActuationWorklogItem
      labeledItemWithTitle:title
                  subtitle:subtitle
                      icon:SymbolWithPointSize(SymbolCustomShield, kIconSize)];

  _navigationConfirmationEntry = [self appendItem:item toolType:std::nullopt];

  _interventionCompletion = ^(InterventionActionIdentifier actionIdentifier) {
    callback(actionIdentifier == InterventionActionIdentifier::kContinue);
  };

  ActuationInterventionAction* declineAction = [[ActuationInterventionAction
      alloc]
      initWithIdentifier:InterventionActionIdentifier::kDecline
                   title:
                       l10n_util::GetNSString(
                           IDS_IOS_ACTOR_WORKLOG_NAVIGATION_CONFIRMATION_DECLINE_BUTTON)];
  ActuationInterventionAction* continueAction = [[ActuationInterventionAction
      alloc]
      initWithIdentifier:InterventionActionIdentifier::kContinue
                   title:
                       l10n_util::GetNSString(
                           IDS_IOS_ACTOR_WORKLOG_NAVIGATION_CONFIRMATION_CONTINUE_BUTTON)];

  _intervention = [ActuationInterventionData
      rowItemWithActions:@[ declineAction, continueAction ]];
  [self publishState];
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestClarificationWithMessage:(NSString*)message
                           callback:(ActorClarificationCallback)callback {
  CHECK(callback);
  CHECK(!_intervention, base::NotFatalUntil::M165);
  CHECK(!_interventionCompletion, base::NotFatalUntil::M165);
  CHECK(!_suggestionsCompletion, base::NotFatalUntil::M165);
  CHECK(!_clarificationCompletion, base::NotFatalUntil::M165);
  CHECK(!_takeoverStartCompletion, base::NotFatalUntil::M165);
  CHECK(!_takeoverCompletion, base::NotFatalUntil::M165);
  [self appendHelpNeededMessage:message];
  _clarificationCompletion = callback;
  // TODO(crbug.com/573515833): Use a dedicated string for the button.
  ActuationInterventionAction* answerAction =
      [[ActuationInterventionAction alloc]
          initWithIdentifier:InterventionActionIdentifier::kAnswer
                       title:l10n_util::GetNSString(
                                 IDS_IOS_ACTOR_INPUT_PLATE_PLACEHOLDER)];
  _intervention =
      [ActuationInterventionData rowItemWithActions:@[ answerAction ]];
  [self publishState];
}

- (void)actorTask:(actor::ActorTaskId)taskID
    requestUserTakeoverWithMessage:(NSString*)message
                     startCallback:(ProceduralBlock)startCallback
                completionCallback:(ActorTakeoverCallback)completionCallback {
  CHECK(startCallback);
  CHECK(completionCallback);
  CHECK_GT(message.length, 0u);
  CHECK(!_intervention, base::NotFatalUntil::M165);
  CHECK(!_interventionCompletion, base::NotFatalUntil::M165);
  CHECK(!_suggestionsCompletion, base::NotFatalUntil::M165);
  CHECK(!_clarificationCompletion, base::NotFatalUntil::M165);
  CHECK(!_takeoverStartCompletion, base::NotFatalUntil::M165);
  CHECK(!_takeoverCompletion, base::NotFatalUntil::M165);

  [self appendHelpNeededMessage:message];

  _takeoverStartCompletion = startCallback;
  _takeoverCompletion = completionCallback;
  ActuationInterventionAction* action = [[ActuationInterventionAction alloc]
      initWithIdentifier:InterventionActionIdentifier::kTakeOver
                   title:kTakeOverTaskButtonText];
  _intervention = [ActuationInterventionData rowItemWithActions:@[ action ]];
  [self publishState];
}

#pragma mark - ActorTaskActionHandler

- (void)resolveInterventionWithAction:(ActuationInterventionAction*)action {
  if (!_intervention || !action ||
      [_intervention.actions indexOfObjectIdenticalTo:action] == NSNotFound) {
    return;
  }
  const InterventionActionIdentifier identifier = action.identifier;
  // Reveals the input for the answer, keeping the clarification pending.
  if (identifier == InterventionActionIdentifier::kAnswer) {
    CHECK(_clarificationCompletion);
    _intervention = [ActuationInterventionData inputItem];
    [self publishState];
    return;
  }
  // Starts user takeover and swaps to the give-back action in place.
  if (identifier == InterventionActionIdentifier::kTakeOver) {
    CHECK(_takeoverStartCompletion);
    CHECK(_takeoverCompletion);
    ProceduralBlock startCompletion = _takeoverStartCompletion;
    ActorTakeoverCallback completion = _takeoverCompletion;
    _takeoverStartCompletion = nil;
    _takeoverCompletion = nil;
    _interventionCompletion = ^(InterventionActionIdentifier actionIdentifier) {
      CompleteTakeover(completion, actionIdentifier);
    };
    ActuationInterventionAction* giveBackAction =
        [[ActuationInterventionAction alloc]
            initWithIdentifier:InterventionActionIdentifier::kContinue
                         title:kGiveBackTaskButtonText];
    _intervention =
        [ActuationInterventionData rowItemWithActions:@[ giveBackAction ]];
    [self publishState];
    // Called last, as it may synchronously update the task.
    startCompletion();
    return;
  }
  ActorSuggestionSelectionCallback suggestionsCompletion =
      _suggestionsCompletion;
  ActorFormSuggestion* selectedSuggestion = nil;
  if (suggestionsCompletion &&
      identifier == InterventionActionIdentifier::kAllow) {
    CHECK_GE(_selectedSuggestionIndex, 0);
    CHECK_LT(static_cast<NSUInteger>(_selectedSuggestionIndex),
             _suggestions.count);
    selectedSuggestion = _suggestions[_selectedSuggestionIndex];
  }
  void (^interventionCompletion)(InterventionActionIdentifier) =
      _interventionCompletion;
  // Clear before discarding so the answered entry remains in the worklog.
  _navigationConfirmationEntry = nil;
  [self discardIntervention];
  [self publishState];
  // Called last, as it may synchronously resume the task.
  if (suggestionsCompletion) {
    suggestionsCompletion(
        actor::SuggestionSelection{.suggestion = selectedSuggestion});
  } else if (interventionCompletion) {
    interventionCompletion(identifier);
  }
}

- (void)resolveIntervention:(ActuationInterventionData*)intervention
                  withReply:(NSString*)reply {
  // Ignore text typed for an ended or non-input intervention.
  if (!intervention || _intervention != intervention ||
      intervention.type != ActuationInterventionType::kInput ||
      !_clarificationCompletion) {
    return;
  }
  CHECK_GT(reply.length, 0u);
  NSString* answer = [reply copy];
  ActorClarificationCallback clarificationCompletion = _clarificationCompletion;
  [self appendItem:ActuationWorklogItemForUserResponse(answer)
          toolType:std::nullopt];
  [self discardIntervention];
  [self publishState];
  // Called last, as it may synchronously resume the task.
  clarificationCompletion(answer);
}

- (void)selectSuggestionAtIndex:(NSInteger)index {
  // While the task waits on the user, the suggestions card is the last entry.
  if (!_suggestionsEntry || _entries.lastObject != _suggestionsEntry) {
    return;
  }
  CHECK_GE(index, 0);
  CHECK_LT(static_cast<NSUInteger>(index), _suggestions.count);
  ActorFormSuggestion* suggestion = _suggestions[index];
  // Start loading before `-replaceSuggestionsCardWithSuggestionAtIndex:`
  // updates `_selectedSuggestionIndex` so a cached favicon populates
  // `suggestion.icon` immediately without a synchronous callback publishing a
  // duplicate update; the handler may run either synchronously on cache hits or
  // asynchronously later.
  __weak __typeof(self) weakSelf = self;
  __weak ActorFormSuggestion* weakSuggestion = suggestion;
  [suggestion loadIconWithUpdateHandler:^{
    [weakSelf didUpdateIconForSuggestion:weakSuggestion];
  }];
  [self replaceSuggestionsCardWithSuggestionAtIndex:index];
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

#pragma mark - Private

// Replaces any pending intervention with a card showing `title`, `subtitle`
// and a button labeled `buttonText` that calls `completionHandler`.
- (void)showCardInterventionWithTitle:(NSString*)title
                             subtitle:(NSString*)subtitle
                           buttonText:(NSString*)buttonText
                    completionHandler:(void (^)(void))completionHandler {
  [self cancelSuggestionSelection];
  [self discardIntervention];
  if (completionHandler) {
    _interventionCompletion = ^(InterventionActionIdentifier actionIdentifier) {
      if (actionIdentifier == InterventionActionIdentifier::kContinue) {
        completionHandler();
      }
    };
  }

  ActuationInterventionAction* action = [[ActuationInterventionAction alloc]
      initWithIdentifier:InterventionActionIdentifier::kContinue
                   title:buttonText];
  _intervention = [ActuationInterventionData cardItemWithTitle:title
                                                      subtitle:subtitle
                                                        action:action];
}

// Shows the card resuming the task if it is paused by the user.
- (void)showTaskPausedInterventionIfNeeded {
  if (_taskState != actor::ActorTaskState::kPausedByUser) {
    return;
  }
  // TODO(crbug.com/578069792): Show the input plate to send a message.
  __weak __typeof(self) weakSelf = self;
  [self showCardInterventionWithTitle:kTaskPausedCardTitle
                             subtitle:_taskTitle
                           buttonText:kResumeTaskButtonText
                    completionHandler:^{
                      [weakSelf resumeTask];
                    }];
}

// Resumes the task paused by the user.
- (void)resumeTask {
  if (!_actorService) {
    return;
  }
  _actorService->ResumeTask(_taskID);
}

// Replaces `_suggestionsEntry` with a card built for `_suggestions[index]`,
// updates `_selectedSuggestionIndex`, and publishes the new state.
- (void)replaceSuggestionsCardWithSuggestionAtIndex:(NSInteger)index {
  // While the task waits on the user, the suggestions card is the last entry.
  if (!_suggestionsEntry || _entries.lastObject != _suggestionsEntry) {
    return;
  }
  CHECK_GE(index, 0);
  CHECK_LT(static_cast<NSUInteger>(index), _suggestions.count);
  ActuationWorklogItem* item = CardItemForSuggestion(_suggestions[index]);
  if (!item) {
    return;
  }
  _selectedSuggestionIndex = index;
  // Like the card it replaces, the new card has no tool chip.
  _suggestionsEntry = [[ActuationWorklogEntry alloc] initWithItem:item
                                                             chip:nil];
  _entries[_entries.count - 1] = _suggestionsEntry;
  [self publishState];
}

// Replaces the active suggestion card when `suggestion.icon` updates while
// `suggestion` is the currently selected intervention suggestion.
- (void)didUpdateIconForSuggestion:(ActorFormSuggestion*)suggestion {
  if (suggestion && _suggestions && _intervention &&
      _selectedSuggestionIndex != NSNotFound &&
      _suggestions[_selectedSuggestionIndex] == suggestion) {
    [self replaceSuggestionsCardWithSuggestionAtIndex:_selectedSuggestionIndex];
  }
}

// Appends a simple item for `taskUpdate` unless it is empty or matches the last
// worklog entry. Returns whether an item was appended.
- (BOOL)appendTaskUpdate:(NSString*)taskUpdate
                toolType:(std::optional<actor::ToolType>)toolType {
  // TODO(crbug.com/555839522): Support updating the tool chip even when the
  // `taskUpdate` is empty or deduplicated.
  ActuationWorklogItem* lastItem = _entries.lastObject.item;
  if (taskUpdate.length == 0 ||
      (lastItem && lastItem.style == ActuationWorklogItemStyle::kSimple &&
       [lastItem.title isEqualToString:taskUpdate])) {
    return NO;
  }
  _latestTaskUpdate = [taskUpdate copy];
  [self appendItem:[ActuationWorklogItem simpleItemWithTitle:taskUpdate]
          toolType:toolType];
  return YES;
}

// Appends an entry for `item` with the chip of `toolType`, and returns it.
- (ActuationWorklogEntry*)appendItem:(ActuationWorklogItem*)item
                            toolType:(std::optional<actor::ToolType>)toolType {
  ActuationWorklogEntry* entry = [[ActuationWorklogEntry alloc]
      initWithItem:item
              chip:ActuationWorklogChipForToolType(toolType)];
  [_entries addObject:entry];
  return entry;
}

// Appends a labeled freeform help-needed item for `message` unless it repeats
// the last entry, e.g. when a prompt is shown again after a pause.
- (void)appendHelpNeededMessage:(NSString*)message {
  ActuationWorklogItem* lastItem = _entries.lastObject.item;
  if (lastItem &&
      lastItem.style == ActuationWorklogItemStyle::kLabeledFreeform &&
      [lastItem.subtitle isEqualToString:message]) {
    return;
  }
  [self appendItem:ActuationWorklogItemForClarification(
                       l10n_util::GetNSString(
                           IDS_IOS_GEMINI_ACTUATION_CLARIFICATION_TITLE),
                       message)
          toolType:std::nullopt];
}

// Drops any pending suggestion selection without calling its completion, along
// with its unanswered card, and returns whether one was pending
// (`_selectedSuggestionIndex` is `NSNotFound` otherwise).
- (BOOL)cancelSuggestionSelection {
  if (_selectedSuggestionIndex == NSNotFound) {
    return NO;
  }
  // Removed so that the card is not duplicated if the prompt is retried.
  if (_suggestionsEntry) {
    [_entries removeObjectIdenticalTo:_suggestionsEntry];
  }
  [self discardIntervention];
  return YES;
}

// Clears the pending intervention and its suggestions, drops its completion
// without calling it, and removes any unanswered navigation confirmation entry.
- (void)discardIntervention {
  if (_navigationConfirmationEntry) {
    [_entries removeObjectIdenticalTo:_navigationConfirmationEntry];
    _navigationConfirmationEntry = nil;
  }
  _interventionCompletion = nil;
  _suggestionsCompletion = nil;
  _clarificationCompletion = nil;
  _takeoverStartCompletion = nil;
  _takeoverCompletion = nil;
  _intervention = nil;
  _suggestions = nil;
  _suggestionsEntry = nil;
  _selectedSuggestionIndex = NSNotFound;
}

// Builds the state from the fields and sends it to the observers. Called once
// per change, so that observers are notified once.
- (void)publishState {
  _state = [[ActuationWorklogState alloc]
      initWithActuationActive:!actor::IsTerminalState(_taskState)
                headerContent:ActuationHeaderContentVariantsForTask(
                                  _taskTitle, _taskState, _latestTaskUpdate)
                      entries:_entries
                 intervention:_intervention
                  suggestions:_suggestions
      selectedSuggestionIndex:_selectedSuggestionIndex
             suggestionsEntry:_suggestionsEntry];
  [_observers taskDataSource:self didUpdateState:_state];
}

@end
