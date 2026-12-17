// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_action_intervention.h"

#import "base/check.h"
#import "base/check_op.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention+subclassing.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Point size of the SF symbols of the prompt items.
constexpr CGFloat kIconSize = 16.0;

}  // namespace

@implementation GeminiActionIntervention {
  ActuationInterventionData* _data;
  ActuationWorklogItem* _pendingItem;
  // Entry of `_pendingItem` once started, removed if the intervention stops
  // unanswered, `nil` once answered.
  ActuationWorklogEntry* _pendingEntry;
  // Item appended when answered, or `nil` to show the title of the tapped
  // button as the user's response.
  ActuationWorklogItem* _answerItem;
  // Action of `_data` also offered by the minimized header, if any.
  ActuationInterventionAction* _headerAction;
  GeminiInterventionActionHandler _handler;
}

- (instancetype)initWithData:(ActuationInterventionData*)data
                 pendingItem:(ActuationWorklogItem*)pendingItem
                     handler:(GeminiInterventionActionHandler)handler {
  CHECK(data);
  CHECK(handler);
  self = [super init];
  if (self) {
    _data = data;
    _pendingItem = pendingItem;
    _handler = handler;
  }
  return self;
}

- (instancetype)initTaskPausedCardWithTaskTitle:(NSString*)taskTitle
                                  resumeHandler:(ProceduralBlock)resumeHandler {
  CHECK(resumeHandler);
  // TODO(crbug.com/578069792): Show the input plate to send a message.
  ActuationInterventionAction* action = [[ActuationInterventionAction alloc]
      initWithIdentifier:InterventionActionIdentifier::kContinue
                   title:l10n_util::GetNSString(
                             IDS_IOS_ACTOR_WORKLOG_RESUME_TASK_BUTTON)
              shortTitle:l10n_util::GetNSString(
                             IDS_IOS_ACTOR_HEADER_RESUME_BUTTON)
                    icon:nil];
  ActuationInterventionData* data = [ActuationInterventionData
      cardItemWithTitle:l10n_util::GetNSString(
                            IDS_IOS_ACTOR_WORKLOG_TASK_PAUSED)
               subtitle:taskTitle
                 action:action];
  GeminiInterventionActionHandler handler =
      ^(InterventionActionIdentifier actionIdentifier) {
        CHECK_EQ(actionIdentifier, InterventionActionIdentifier::kContinue);
        resumeHandler();
      };
  // The pause and resume show as task progress rather than as a prompt and
  // the user's response.
  self = [self initWithData:data
                pendingItem:ActuationWorklogItemForTaskPaused()
                    handler:handler];
  if (self) {
    _answerItem = ActuationWorklogItemForTaskContinues();
    // The minimized header hides the card, so it offers resuming directly.
    _headerAction = action;
  }
  return self;
}
- (instancetype)
    initNavigationConfirmationWithDomain:(NSString*)domain
                                callback:(ActorNavigationConfirmationCallback)
                                             callback {
  CHECK(callback);
  NSString* title = l10n_util::GetNSStringF(
      IDS_IOS_ACTOR_WORKLOG_NAVIGATION_CONFIRMATION_TITLE,
      base::SysNSStringToUTF16(domain));
  NSString* subtitle = l10n_util::GetNSString(
      IDS_IOS_ACTOR_WORKLOG_NAVIGATION_CONFIRMATION_SUBTITLE);
  ActuationWorklogItem* item = [ActuationWorklogItem
      labeledItemWithTitle:title
                  subtitle:subtitle
                      icon:SymbolWithPointSize(SymbolCustomShield, kIconSize)];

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
  ActuationInterventionData* data = [ActuationInterventionData
      rowItemWithActions:@[ declineAction, continueAction ]];

  GeminiInterventionActionHandler handler =
      ^(InterventionActionIdentifier actionIdentifier) {
        callback(actionIdentifier == InterventionActionIdentifier::kContinue);
      };
  return [self initWithData:data pendingItem:item handler:handler];
}

#pragma mark - GeminiIntervention

- (ActuationInterventionData*)data {
  return _data;
}

- (ActuationInterventionAction*)headerAction {
  return _headerAction;
}

- (ProceduralBlock)handleAction:(ActuationInterventionAction*)action {
  // Answered, so the pending entry stays in the worklog.
  _pendingEntry = nil;
  ActuationWorklogItem* answerItem =
      _answerItem ?: ActuationWorklogItemForUserResponse(action.title);
  [self appendEntryWithItem:answerItem];
  GeminiInterventionActionHandler handler = _handler;
  InterventionActionIdentifier identifier = action.identifier;
  return ^{
    handler(identifier);
  };
}

#pragma mark - GeminiIntervention (Subclassing)

- (void)didStart {
  if (_pendingItem) {
    _pendingEntry = [self appendEntryWithItem:_pendingItem];
  }
}

- (void)willStop {
  // Only removed if unanswered, as answering clears `_pendingEntry`.
  if (_pendingEntry) {
    [self removeEntry:_pendingEntry];
    _pendingEntry = nil;
  }
}

@end
