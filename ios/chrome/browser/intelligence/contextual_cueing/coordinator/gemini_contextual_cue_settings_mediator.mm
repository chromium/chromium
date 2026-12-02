// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/contextual_cueing/coordinator/gemini_contextual_cue_settings_mediator.h"

#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_tab_helper.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/ui/gemini_contextual_cue_settings_consumer.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/web/public/web_state.h"

@implementation GeminiContextualCueSettingsMediator {
  // Active WebState from which the contextual cue prompt is read.
  base::WeakPtr<web::WebState> _webState;
  // Handler for Gemini commands.
  __weak id<GeminiCommands> _geminiHandler;
  // Handler for Settings commands.
  __weak id<SettingsCommands> _settingsHandler;
  // Ensures at most one sheet action or dismissal is handled per presentation.
  BOOL _hasHandledAction;
}

- (instancetype)initWithWebState:(web::WebState*)webState
                   geminiHandler:(id<GeminiCommands>)geminiHandler
                 settingsHandler:(id<SettingsCommands>)settingsHandler {
  self = [super init];
  if (self) {
    if (webState) {
      _webState = webState->GetWeakPtr();
    }
    _geminiHandler = geminiHandler;
    _settingsHandler = settingsHandler;
  }
  return self;
}

- (void)setConsumer:(id<GeminiContextualCueSettingsConsumer>)consumer {
  if (_consumer == consumer) {
    return;
  }
  _consumer = consumer;
  [_consumer setPrompt:[self currentPrompt]];
}

- (void)disconnect {
  if (!_hasHandledAction) {
    // The sheet is going away without the user acting on it (e.g. on scene
    // shutdown), so nothing is recorded for the cue it was opened from.
    if (contextual_cueing::ContextualCueingTabHelper* tabHelper =
            [self tabHelper]) {
      tabHelper->ResetCueSettingsSheetState();
    }
  }
  _webState = nullptr;
  _geminiHandler = nil;
  _settingsHandler = nil;
  _consumer = nil;
  _delegate = nil;
}

- (void)didDismissSheet {
  if (_hasHandledAction) {
    return;
  }
  _hasHandledAction = YES;

  if (contextual_cueing::ContextualCueingTabHelper* tabHelper =
          [self tabHelper]) {
    tabHelper->RecordCueSettingsSheetDismissed();
  }
  [self.delegate geminiContextualCueSettingsMediatorDidDismiss:self];
}

#pragma mark - GeminiContextualCueSettingsMutator

- (void)didTapManageSuggestions {
  if (_hasHandledAction) {
    return;
  }
  _hasHandledAction = YES;

  if (contextual_cueing::ContextualCueingTabHelper* tabHelper =
          [self tabHelper]) {
    tabHelper->RecordCueSuggestionsSettings();
  }
  id<SettingsCommands> settingsHandler = _settingsHandler;
  [self.delegate geminiContextualCueSettingsMediator:self
                       dismissSettingsWithCompletion:^{
                         [settingsHandler showGeminiContextualCueSettings];
                       }];
}

- (void)didTapEditPrompt {
  if (_hasHandledAction) {
    return;
  }
  _hasHandledAction = YES;

  id<GeminiCommands> geminiHandler = _geminiHandler;
  GeminiStartupState* state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueEditPrompt];
  state.prepopulatedPrompt = [self currentPrompt];
  state.shouldAutoSubmit = NO;

  if (contextual_cueing::ContextualCueingTabHelper* tabHelper =
          [self tabHelper]) {
    tabHelper->RecordCueEditPrompt();
  }

  [self.delegate geminiContextualCueSettingsMediator:self
                       dismissSettingsWithCompletion:^{
                         [geminiHandler
                             startGeminiEntryFlowWithStartupState:state
                                               baseViewController:nil
                                         showSnackbarOnCompletion:YES
                                                       completion:nil];
                       }];
}

#pragma mark - Private

// Returns the `ContextualCueingTabHelper` for `_webState`, or nullptr if
// unavailable.
- (contextual_cueing::ContextualCueingTabHelper*)tabHelper {
  if (!_webState) {
    return nullptr;
  }
  return contextual_cueing::ContextualCueingTabHelper::FromWebState(
      _webState.get());
}

// Returns the contextual cue prompt for `_webState`, or nil if unavailable.
- (NSString*)currentPrompt {
  contextual_cueing::ContextualCueingTabHelper* tabHelper = [self tabHelper];
  if (!tabHelper) {
    return nil;
  }
  return [tabHelper->GetContextualCuePrompt() copy];
}

@end
