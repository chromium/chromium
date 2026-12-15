// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_action_intervention.h"

#import "base/check.h"
#import "base/check_op.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Point size of the SF symbols of the prompt items.
constexpr CGFloat kIconSize = 16.0;

// TODO(crbug.com/573515833): Localize the strings.
// Title of the intervention card shown while the user paused the task.
NSString* const kTaskPausedCardTitle = @"Task paused";
// Label of the intervention button resuming the task paused by the user.
NSString* const kResumeTaskButtonText = @"Resume task";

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

- (instancetype)initCardWithTitle:(NSString*)title
                         subtitle:(NSString*)subtitle
                       buttonText:(NSString*)buttonText
                       completion:(ProceduralBlock)completion {
  CHECK(completion);
  // Shown as the user's response once tapped.
  CHECK_GT(buttonText.length, 0u);
  ActuationInterventionAction* action = [[ActuationInterventionAction alloc]
      initWithIdentifier:InterventionActionIdentifier::kContinue
                   title:buttonText];
  ActuationInterventionData* data =
      [ActuationInterventionData cardItemWithTitle:title
                                          subtitle:subtitle
                                            action:action];
  GeminiInterventionActionHandler handler =
      ^(InterventionActionIdentifier actionIdentifier) {
        CHECK_EQ(actionIdentifier, InterventionActionIdentifier::kContinue);
        completion();
      };
  return [self initWithData:data pendingItem:nil handler:handler];
}

- (instancetype)initTaskPausedCardWithTaskTitle:(NSString*)taskTitle
                                  resumeHandler:(ProceduralBlock)resumeHandler {
  // TODO(crbug.com/578069792): Show the input plate to send a message.
  self = [self initCardWithTitle:kTaskPausedCardTitle
                        subtitle:taskTitle
                      buttonText:kResumeTaskButtonText
                      completion:resumeHandler];
  if (self) {
    // The pause and resume show as task progress rather than as a prompt and
    // the user's response.
    _pendingItem = ActuationWorklogItemForTaskPaused();
    _answerItem = ActuationWorklogItemForTaskContinues();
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

- (void)startWithEntries:(NSMutableArray<ActuationWorklogEntry*>*)entries {
  [super startWithEntries:entries];
  if (!_pendingItem) {
    return;
  }
  // Like the other intervention entries, the pending entry has no tool chip.
  _pendingEntry = [[ActuationWorklogEntry alloc] initWithItem:_pendingItem
                                                         chip:nil];
  [self.entries addObject:_pendingEntry];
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

- (void)stop {
  // Only removed if unanswered, as answering clears `_pendingEntry`.
  if (_pendingEntry) {
    [self.entries removeObjectIdenticalTo:_pendingEntry];
    _pendingEntry = nil;
  }
  [super stop];
}

@end
