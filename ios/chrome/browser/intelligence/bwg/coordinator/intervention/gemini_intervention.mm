// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"

#import "base/check.h"
#import "base/notreached.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_action_intervention.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_clarification_intervention.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_suggestions_intervention.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_takeover_intervention.h"

@implementation GeminiIntervention

+ (GeminiIntervention*)cardWithTitle:(NSString*)title
                            subtitle:(NSString*)subtitle
                          buttonText:(NSString*)buttonText
                          completion:(ProceduralBlock)completion {
  return [[GeminiActionIntervention alloc] initCardWithTitle:title
                                                    subtitle:subtitle
                                                  buttonText:buttonText
                                                  completion:completion];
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

+ (GeminiIntervention*)clarificationWithCallback:
    (ActorClarificationCallback)callback {
  return [[GeminiClarificationIntervention alloc] initWithCallback:callback];
}

+ (GeminiIntervention*)
    suggestionSelectionWithSuggestions:
        (NSArray<ActorFormSuggestion*>*)suggestions
                              callback:
                                  (ActorSuggestionSelectionCallback)callback {
  return [[GeminiSuggestionsIntervention alloc] initWithSuggestions:suggestions
                                                           callback:callback];
}

+ (GeminiIntervention*)takeoverWithStartCallback:(ProceduralBlock)startCallback
                              completionCallback:
                                  (ActorTakeoverCallback)completionCallback {
  return [[GeminiTakeoverIntervention alloc]
      initWithStartCallback:startCallback
         completionCallback:completionCallback];
}

- (void)startWithEntries:(NSMutableArray<ActuationWorklogEntry*>*)entries {
  CHECK(entries);
  CHECK(!_entries);
  _entries = entries;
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

- (void)appendEntryWithItem:(ActuationWorklogItem*)item {
  CHECK(item);
  [self.entries addObject:[[ActuationWorklogEntry alloc] initWithItem:item
                                                                 chip:nil]];
}

- (void)stop {
  _entries = nil;
  self.changeHandler = nil;
}

@end
