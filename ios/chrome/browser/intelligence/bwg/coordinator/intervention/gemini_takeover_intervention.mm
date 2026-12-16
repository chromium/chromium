// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_takeover_intervention.h"

#import <utility>

#import "base/check.h"
#import "base/check_op.h"
#import "base/notreached.h"
#import "base/types/expected.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention+subclassing.h"

namespace {

// TODO(crbug.com/573515833): Localize the strings.
// Label of the intervention button starting user takeover.
NSString* const kTakeOverTaskButtonText = @"Take over task";
// Label of the intervention button returning control after user takeover.
NSString* const kGiveBackTaskButtonText = @"Give back task";
// Shorter label of the button returning control, e.g. in the minimized header.
NSString* const kGiveBackTaskButtonShortText = @"Give back";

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

}  // namespace

@implementation GeminiTakeoverIntervention {
  // Non-empty prompt requested as a help-needed entry when started.
  NSString* _message;
  // Called when the user takes over, `nil` once called.
  ProceduralBlock _startCallback;
  ActorTakeoverCallback _completionCallback;
  ActuationInterventionData* _data;
}

- (instancetype)initWithMessage:(NSString*)message
                  startCallback:(ProceduralBlock)startCallback
             completionCallback:(ActorTakeoverCallback)completionCallback {
  CHECK_GT(message.length, 0u);
  CHECK(startCallback);
  CHECK(completionCallback);
  self = [super init];
  if (self) {
    _message = [message copy];
    _startCallback = startCallback;
    _completionCallback = completionCallback;
    _data = SingleActionData(InterventionActionIdentifier::kTakeOver,
                             kTakeOverTaskButtonText);
  }
  return self;
}

#pragma mark - GeminiIntervention

- (ActuationInterventionData*)data {
  return _data;
}

- (ActuationInterventionAction*)headerAction {
  // Before the user takes over, the header reveals the intervention instead.
  return _startCallback ? nil : _data.actions.firstObject;
}

- (ProceduralBlock)handleAction:(ActuationInterventionAction*)action {
  // Both taking over and giving back are answers to the actor. Appended before
  // `notifyDidChange` publishes the swap to the give-back action.
  [self appendEntryWithItem:ActuationWorklogItemForUserResponse(action.title)];
  switch (action.identifier) {
    case InterventionActionIdentifier::kTakeOver: {
      // Swaps to the give-back action in place, keeping the takeover pending.
      ProceduralBlock startCallback = std::exchange(_startCallback, nil);
      CHECK(startCallback);
      _data = SingleActionData(InterventionActionIdentifier::kContinue,
                               kGiveBackTaskButtonText,
                               kGiveBackTaskButtonShortText);
      [self notifyDidChange];
      // Called last, as it may synchronously update the task.
      startCallback();
      return nil;
    }
    case InterventionActionIdentifier::kContinue: {
      ActorTakeoverCallback completionCallback = _completionCallback;
      return ^{
        completionCallback(base::ok());
      };
    }
    default:
      NOTREACHED();
  }
}

#pragma mark - GeminiIntervention (Subclassing)

- (void)didStart {
  [self appendHelpNeededMessage:_message];
}

@end
