// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_answer_intervention.h"

#import "base/check.h"
#import "base/check_op.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

@implementation GeminiAnswerIntervention {
  GeminiInterventionAnswerCallback _callback;
  // Optional input placeholder; nil uses the default placeholder.
  NSString* _placeholder;
  ActuationInterventionData* _data;
}

- (instancetype)initWithPlaceholder:(NSString*)placeholder
                           callback:(GeminiInterventionAnswerCallback)callback {
  CHECK(callback);
  self = [super init];
  if (self) {
    _callback = callback;
    _placeholder = placeholder.length > 0 ? [placeholder copy] : nil;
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
  // Reveals the input for the answer, keeping the intervention pending.
  _data = [ActuationInterventionData inputItemWithPlaceholder:_placeholder];
  if (self.changeHandler) {
    self.changeHandler();
  }
  return nil;
}

- (ProceduralBlock)handleReply:(NSString*)reply {
  CHECK_GT(reply.length, 0u);
  NSString* answer = [reply copy];
  [self appendEntryWithItem:ActuationWorklogItemForUserResponse(answer)];
  GeminiInterventionAnswerCallback callback = _callback;
  return ^{
    callback(answer);
  };
}

@end
