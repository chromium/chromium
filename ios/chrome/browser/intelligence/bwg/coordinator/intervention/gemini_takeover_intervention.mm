// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_takeover_intervention.h"

#import <utility>

#import "base/check.h"
#import "base/notreached.h"
#import "base/types/expected.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"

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
  // Called when the user takes over, `nil` once called.
  ProceduralBlock _startCallback;
  ActorTakeoverCallback _completionCallback;
  ActuationInterventionData* _data;
}

- (instancetype)initWithStartCallback:(ProceduralBlock)startCallback
                   completionCallback:
                       (ActorTakeoverCallback)completionCallback {
  CHECK(startCallback);
  CHECK(completionCallback);
  self = [super init];
  if (self) {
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
  // `changeHandler` publishes the swap to the give-back action.
  [self appendEntryWithItem:ActuationWorklogItemForUserResponse(action.title)];
  switch (action.identifier) {
    case InterventionActionIdentifier::kTakeOver: {
      // Swaps to the give-back action in place, keeping the takeover pending.
      ProceduralBlock startCallback = std::exchange(_startCallback, nil);
      CHECK(startCallback);
      _data = SingleActionData(InterventionActionIdentifier::kContinue,
                               kGiveBackTaskButtonText,
                               kGiveBackTaskButtonShortText);
      if (self.changeHandler) {
        self.changeHandler();
      }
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

@end
