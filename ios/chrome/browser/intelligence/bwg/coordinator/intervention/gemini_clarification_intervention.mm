// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_clarification_intervention.h"

#import "base/check.h"
#import "base/check_op.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

@implementation GeminiClarificationIntervention {
  ActorClarificationCallback _callback;
  ActuationInterventionData* _data;
}

- (instancetype)initWithCallback:(ActorClarificationCallback)callback {
  CHECK(callback);
  self = [super init];
  if (self) {
    _callback = callback;
    // TODO(crbug.com/573515833): Use a dedicated string for the button.
    ActuationInterventionAction* answerAction =
        [[ActuationInterventionAction alloc]
            initWithIdentifier:InterventionActionIdentifier::kAnswer
                         title:l10n_util::GetNSString(
                                   IDS_IOS_ACTOR_INPUT_PLATE_PLACEHOLDER)];
    _data = [ActuationInterventionData rowItemWithActions:@[ answerAction ]];
  }
  return self;
}

#pragma mark - GeminiIntervention

- (ActuationInterventionData*)data {
  return _data;
}

- (ProceduralBlock)handleAction:(ActuationInterventionAction*)action {
  CHECK_EQ(action.identifier, InterventionActionIdentifier::kAnswer);
  // Reveals the input for the answer, keeping the clarification pending.
  _data = [ActuationInterventionData inputItem];
  if (self.changeHandler) {
    self.changeHandler();
  }
  return nil;
}

- (ProceduralBlock)handleReply:(NSString*)reply {
  CHECK_GT(reply.length, 0u);
  NSString* answer = [reply copy];
  // Like the other intervention entries, the reply has no tool chip.
  [self.entries
      addObject:[[ActuationWorklogEntry alloc]
                    initWithItem:ActuationWorklogItemForUserResponse(answer)
                            chip:nil]];
  ActorClarificationCallback callback = _callback;
  return ^{
    callback(answer);
  };
}

@end
