// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_takeover_intervention.h"

#import <optional>
#import <utility>

#import "base/check.h"
#import "base/notreached.h"
#import "base/types/expected.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention+subclassing.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Returns a row intervention with a single action identified by `identifier`,
// labeled `title`, and `short_title` where room is limited.
ActuationInterventionData* SingleActionData(
    InterventionActionIdentifier identifier,
    NSString* title,
    NSString* short_title = nil) {
  ActuationInterventionAction* action =
      [[ActuationInterventionAction alloc] initWithIdentifier:identifier
                                                        title:title
                                                   shortTitle:short_title
                                                         icon:nil];
  return [ActuationInterventionData rowItemWithActions:@[ action ]];
}

// Returns the active-takeover action letting the user hand control back.
ActuationInterventionData* GiveBackActionData() {
  return SingleActionData(
      InterventionActionIdentifier::kContinue,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_GIVE_BACK_TASK_BUTTON),
      l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_GIVE_BACK_BUTTON));
}

}  // namespace

@implementation GeminiTakeoverIntervention {
  // Confirmation prompt while waiting for the user to take over, or
  // `std::nullopt` once takeover is active.
  std::optional<actor::TakeoverPrompt> _prompt;
  ActorTakeoverCallback _completionCallback;
  ActuationInterventionData* _data;
}

- (instancetype)initWithPrompt:(std::optional<actor::TakeoverPrompt>)prompt
            completionCallback:(ActorTakeoverCallback)completionCallback {
  CHECK(completionCallback);
  self = [super init];
  if (self) {
    _prompt = std::move(prompt);
    _completionCallback = completionCallback;
    _data = _prompt ? SingleActionData(
                          InterventionActionIdentifier::kTakeOver,
                          l10n_util::GetNSString(
                              IDS_IOS_ACTOR_WORKLOG_TAKE_OVER_TASK_BUTTON))
                    : GiveBackActionData();
  }
  return self;
}

#pragma mark - GeminiIntervention

- (ActuationInterventionData*)data {
  return _data;
}

- (ActuationInterventionAction*)headerAction {
  // Before the user takes over, the header reveals the intervention instead.
  return _prompt ? nil : _data.actions.firstObject;
}

- (ProceduralBlock)handleAction:(ActuationInterventionAction*)action {
  // Both taking over and giving back are answers to the actor. Appended before
  // `notifyDidChange` publishes the swap to the give-back action.
  [self appendEntryWithItem:ActuationWorklogItemForUserResponse(action.title)];
  switch (action.identifier) {
    case InterventionActionIdentifier::kTakeOver:
      [self enterActiveTakeover];
      return nil;
    case InterventionActionIdentifier::kContinue:
      return [self completeTakeover];
    default:
      NOTREACHED();
  }
}

#pragma mark - GeminiIntervention (Subclassing)

- (void)didStart {
  if (_prompt) {
    [self appendHelpNeededMessage:_prompt->message()];
  }
}

#pragma mark - Private

// Transitions from the confirmation prompt to active takeover.
- (void)enterActiveTakeover {
  std::optional<actor::TakeoverPrompt> prompt =
      std::exchange(_prompt, std::nullopt);
  CHECK(prompt);
  _data = GiveBackActionData();
  [self notifyDidChange];
  // Called last, as it may synchronously update the task.
  prompt->start_callback()();
}

// Resolves the takeover when the user hands control back.
- (ProceduralBlock)completeTakeover {
  CHECK(!_prompt);
  ActorTakeoverCallback completionCallback = _completionCallback;
  return ^{
    completionCallback(base::ok());
  };
}

@end
