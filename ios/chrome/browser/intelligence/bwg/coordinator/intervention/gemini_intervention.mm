// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"

#import "base/check.h"
#import "base/check_op.h"
#import "base/notreached.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_action_intervention.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_answer_intervention.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention+subclassing.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_suggestions_intervention.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_takeover_intervention.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

@implementation GeminiIntervention {
  // Non-owning delegate handling worklog mutations while started; cleared on
  // `stop`.
  __weak id<GeminiInterventionDelegate> _delegate;
}

+ (GeminiIntervention*)taskPausedCardWithTaskTitle:(NSString*)taskTitle
                                     resumeHandler:
                                         (ProceduralBlock)resumeHandler {
  return [[GeminiActionIntervention alloc]
      initTaskPausedCardWithTaskTitle:taskTitle
                        resumeHandler:resumeHandler];
}

+ (GeminiIntervention*)
    navigationConfirmationForDomain:(NSString*)domain
                           callback:
                               (ActorNavigationConfirmationCallback)callback {
  return [[GeminiActionIntervention alloc]
      initNavigationConfirmationWithDomain:domain
                                  callback:callback];
}

+ (GeminiIntervention*)answerWithMessage:(NSString*)message
                             placeholder:(NSString*)placeholder
                                callback:
                                    (GeminiInterventionAnswerCallback)callback {
  return [[GeminiAnswerIntervention alloc] initWithMessage:message
                                               placeholder:placeholder
                                                  callback:callback];
}

+ (GeminiIntervention*)
    suggestionSelectionWithSuggestions:
        (NSArray<ActorFormSuggestion*>*)suggestions
                              callback:
                                  (ActorSuggestionSelectionCallback)callback {
  return [[GeminiSuggestionsIntervention alloc] initWithSuggestions:suggestions
                                                           callback:callback];
}

+ (GeminiIntervention*)takeoverWithMessage:(NSString*)message
                             startCallback:(ProceduralBlock)startCallback
                        completionCallback:
                            (ActorTakeoverCallback)completionCallback {
  return
      [[GeminiTakeoverIntervention alloc] initWithMessage:message
                                            startCallback:startCallback
                                       completionCallback:completionCallback];
}

- (void)startWithDelegate:(id<GeminiInterventionDelegate>)delegate {
  CHECK(delegate);
  CHECK(!_delegate);
  _delegate = delegate;
  [self didStart];
}

- (ActuationInterventionData*)data {
  NOTREACHED();
}

- (NSArray<ActorFormSuggestion*>*)suggestions {
  return nil;
}

- (NSInteger)selectedSuggestionIndex {
  return NSNotFound;
}

- (ActuationWorklogEntry*)suggestionsEntry {
  return nil;
}

- (ActuationInterventionAction*)headerAction {
  return nil;
}

- (ProceduralBlock)handleAction:(ActuationInterventionAction*)action {
  return nil;
}

- (ProceduralBlock)handleReply:(NSString*)reply {
  return nil;
}

- (ProceduralBlock)handleSelectionAtIndex:(NSInteger)index {
  return nil;
}

- (void)stop {
  if (!_delegate) {
    return;
  }
  [self willStop];
  _delegate = nil;
}

@end

@implementation GeminiIntervention (Subclassing)

- (void)didStart {
}

- (void)willStop {
}

- (ActuationWorklogEntry*)appendEntryWithItem:(ActuationWorklogItem*)item {
  CHECK(item);
  return [_delegate intervention:self appendEntryWithItem:item];
}

- (void)appendHelpNeededMessage:(NSString*)message {
  CHECK_GT(message.length, 0u);
  [self
      appendEntryWithItem:ActuationWorklogItemForClarification(
                              l10n_util::GetNSString(
                                  IDS_IOS_GEMINI_ACTUATION_CLARIFICATION_TITLE),
                              message)];
}

- (void)removeEntry:(ActuationWorklogEntry*)entry {
  CHECK(entry);
  [_delegate intervention:self removeEntry:entry];
}

- (ActuationWorklogEntry*)replaceEntry:(ActuationWorklogEntry*)entry
                              withItem:(ActuationWorklogItem*)item {
  CHECK(entry);
  CHECK(item);
  return [_delegate intervention:self replaceEntry:entry withItem:item];
}

- (void)notifyDidChange {
  [_delegate interventionDidChange:self];
}

@end
