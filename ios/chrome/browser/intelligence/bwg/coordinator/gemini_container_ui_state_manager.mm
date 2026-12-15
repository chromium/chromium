// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_ui_state_manager.h"

#import "base/check.h"
#import "base/notreached.h"
#import "base/time/time.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actuation_worklog_display_mode.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/public/features/features.h"

using ios::provider::GeminiClientMode;
using ios::provider::GeminiViewMode;

#pragma mark - GeminiContainerUIState

// static
GeminiContainerUIState GeminiContainerUIState::ZeroState(
    AssistantContainerDetent detent) {
  return {
      .detent = detent,
      .hasGrabber = YES,
      .zeroStateVisible = YES,
      .actuating = NO,
  };
}

// static
GeminiContainerUIState GeminiContainerUIState::ExpandedResponse() {
  return {
      .detent = AssistantContainerDetent::kMedium,
      .hasGrabber = YES,
      .zeroStateVisible = NO,
      .actuating = NO,
  };
}

// static
GeminiContainerUIState GeminiContainerUIState::Minimized(BOOL has_grabber) {
  return {
      .detent = AssistantContainerDetent::kMinimized,
      .hasGrabber = has_grabber,
      .zeroStateVisible = NO,
      .actuating = NO,
  };
}

// static
GeminiContainerUIState GeminiContainerUIState::Actuating() {
  return {
      .detent = AssistantContainerDetent::kMedium,
      .hasGrabber = YES,
      .zeroStateVisible = NO,
      .actuating = YES,
  };
}

bool GeminiContainerUIState::InputPlateVisible() const {
  return !actuating;
}

bool GeminiContainerUIState::HeaderVisible() const {
  return !actuating;
}

std::optional<ActuationWorklogDisplayMode>
GeminiContainerUIState::WorklogDisplayMode() const {
  if (!actuating) {
    return std::nullopt;
  }
  return ActuationWorklogDisplayModeForDetent(detent);
}

#pragma mark - GeminiContainerUIStateManager

@interface GeminiContainerUIStateManager ()

// Properties declared here (instead of private ivars) to synthesize accessors
// used by `gemini_container_ui_state_manager_unittest.mm` via its `(Testing)`
// category.

// Whether there is currently an active conversation in the container.
@property(nonatomic, assign) BOOL hasConversation;

// Current UI state of the container.
@property(nonatomic, assign) GeminiContainerUIState currentUIState;

@end

@implementation GeminiContainerUIStateManager {
  // Start time of the thinking state.
  base::TimeTicks _thinkingStartTime;
  // Whether the personalization notice is currently shown, suppressing
  // zero-state suggestion chips until dismissed.
  BOOL _personalizationNoticeVisible;
  // Entry points such as `AppSwitcherAISummarization` require suppressing
  // zero-state suggestion chips on invocation while restoring them once the
  // user starts a new chat. Cached here until `handleNewChat`, a new
  // invocation, or `reset` so intermediate refetches (e.g. when a loading
  // page's context becomes eligible, when the personalization notice is
  // dismissed, or on tab/attachment changes) keep chips suppressed, while
  // tapping New Chat can clear suppression without mutating the session's
  // initial entry point.
  BOOL _entryPointSuppressesSuggestionChips;
}

+ (BOOL)shouldSuppressSuggestionChipsForEntryPoint:
    (gemini::EntryPoint)entryPoint {
  return entryPoint == gemini::EntryPoint::AppSwitcherAISummarization &&
         IsAppSwitcherAISummarizationEnabled();
}

- (instancetype)init {
  self = [super init];
  if (self) {
    _viewMode = GeminiViewMode::kUnknown;
    _processingStatus = GeminiClientMode::kUnknown;
    _lastProcessingStatusUpdateViewMode = GeminiViewMode::kUnknown;
  }
  return self;
}

- (BOOL)zeroStateSuggestionChipsSuppressed {
  return _personalizationNoticeVisible || _entryPointSuppressesSuggestionChips;
}

- (void)setupInitialUIStateWithConversation:(BOOL)hasConversation {
  // Default values for mode and processing status. Actual values driven by SDK.
  // TODO(crbug.com/546065071): Pass the default mode with init UI
  // config/startup config.
  _viewMode = GeminiViewMode::kFloaty;
  if (hasConversation) {
    _processingStatus = GeminiClientMode::kPreviousConversationLoading;
    if (IsIOSGeminiBottomSheetMigrationEnabled()) {
      [self updateProcessingStatusForFloatyModeWithError:nil];
    }
  } else {
    _processingStatus = GeminiClientMode::kDormant;
    [self resetToZeroStateWithDetent:AssistantContainerDetent::kMedium];
  }
}

- (void)setupInitialUIStateForAutoSubmit {
  CHECK(IsIOSGeminiBottomSheetMigrationEnabled());

  _viewMode = GeminiViewMode::kFloaty;
  // Preemptively applies the minimized `kThinking` UI state so the container
  // does not flash zero-state, padding, or the grabber before the SDK reports
  // `kThinking`.
  [self updateUIState:GeminiContainerUIState::Minimized(/*has_grabber=*/NO)];
}

- (void)handleActuationStateChanged:(BOOL)actuating {
  // The actuation UI (e.g. the worklog replacing the input plate) only exists
  // with the bottom sheet migration.
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  if (_currentUIState.actuating == actuating) {
    return;
  }

  if (!actuating) {
    // Restart the thinking timer if still thinking after actuation; otherwise
    // clear any pre-actuation timer (e.g. after `kDormant` arrived during
    // actuation) so the next `kThinking` turn is not misclassified as a failed
    // transition.
    _thinkingStartTime = (_processingStatus == GeminiClientMode::kThinking)
                             ? base::TimeTicks::Now()
                             : base::TimeTicks();
  }

  GeminiContainerUIState state;
  if (actuating) {
    state = GeminiContainerUIState::Actuating();
  } else if (_viewMode == GeminiViewMode::kLive ||
             _processingStatus == GeminiClientMode::kThinking) {
    state = GeminiContainerUIState::Minimized(/*has_grabber=*/NO);
  } else {
    state = [self defaultFloatyUIState];
  }

  [self updateUIState:state];
}

- (void)transitionToMode:(GeminiViewMode)mode {
  if (_viewMode == mode) {
    return;
  }

  _viewMode = mode;

  // Keep track of `_viewMode` for all cases, but skip the remaining
  // state updates that are specific to the container UI.
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  // Any mode change resets the thinking timer.
  _thinkingStartTime = base::TimeTicks();

  GeminiContainerUIState state;
  switch (_viewMode) {
    case GeminiViewMode::kLive:
      state = GeminiContainerUIState::Minimized(/*has_grabber=*/NO);
      break;
    case GeminiViewMode::kFloaty:
      state = [self defaultFloatyUIState];
      break;
    case GeminiViewMode::kUnknown:
      NOTREACHED();
  }

  [self updateUIState:state];
}

- (void)transitionToProcessingStatus:(GeminiClientMode)processingStatus
                               error:(NSError*)error {
  // Only deduplicate when the view mode hasn't changed since the last status
  // update so mode-switch status updates are still processed.
  if (_processingStatus == processingStatus &&
      _lastProcessingStatusUpdateViewMode == _viewMode) {
    return;
  }

  _processingStatus = processingStatus;
  _lastProcessingStatusUpdateViewMode = _viewMode;

  // Keep track of `_processingStatus` for all cases, but skip the remaining
  // state updates that are specific to the container UI.
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  // Ignore processing led state updates during actuation.
  if (_currentUIState.actuating) {
    return;
  }

  switch (_viewMode) {
    case GeminiViewMode::kLive:
      [self updateProcessingStatusForLiveMode];
      return;
    case GeminiViewMode::kFloaty:
      [self updateProcessingStatusForFloatyModeWithError:error];
      return;
    case GeminiViewMode::kUnknown:
      // Ignore in case mode is still unknown while processing status is being
      // set.
      return;
  }
}

- (void)handleNewChat {
  _entryPointSuppressesSuggestionChips = NO;
  [self resetToZeroStateWithDetent:_currentUIState.detent];
}

- (void)handleResponseCancellationWithReason:(GeminiCancelType)reason {
  if (!IsIOSGeminiBottomSheetMigrationEnabled() ||
      reason != GeminiCancelTypeStopButtonTapped) {
    return;
  }

  _thinkingStartTime = base::TimeTicks();
  [self updateUIState:[self defaultFloatyUIState]];
}

- (void)handlePersonalizationNoticeVisibilityChanged:(BOOL)visible {
  _personalizationNoticeVisible = visible;
}

- (void)updateSuggestionChipsSuppressionForEntryPoint:
    (gemini::EntryPoint)entryPoint {
  _entryPointSuppressesSuggestionChips = [GeminiContainerUIStateManager
      shouldSuppressSuggestionChipsForEntryPoint:entryPoint];
}

- (void)didFinishLoadingConversationWithID:(NSString*)conversationID
                                     error:(NSError*)error {
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  if (error) {
    [self resetToZeroStateWithDetent:_currentUIState.detent];
  }
}

- (void)updateDetent:(AssistantContainerDetent)detent {
  _currentUIState.detent = detent;
}

- (BOOL)shouldBeDismissed {
  return !_currentUIState.actuating && _viewMode == GeminiViewMode::kFloaty &&
         _currentUIState.detent == AssistantContainerDetent::kMinimized &&
         _currentUIState.zeroStateVisible && IsChromeNextIaEnabled();
}

- (BOOL)shouldFocusInputPlateOnInitialInvocation {
  // Minimized initial invocations (e.g. auto-submit) and states with a hidden
  // input plate (e.g. actuation) must not focus the input plate.
  if (_currentUIState.detent == AssistantContainerDetent::kMinimized ||
      !_currentUIState.InputPlateVisible()) {
    return NO;
  }
  switch (GetIOSGeminiBottomSheetInitialInputPlateFocus()) {
    case GeminiBottomSheetInitialInputPlateFocus::kNever:
      return NO;
    case GeminiBottomSheetInitialInputPlateFocus::kAlways:
      return YES;
    case GeminiBottomSheetInitialInputPlateFocus::kWithConversation:
      return _hasConversation;
    case GeminiBottomSheetInitialInputPlateFocus::kZeroStateOnly:
      return !_hasConversation;
  }
  NOTREACHED();
}

- (BOOL)isInGeminiLiveMode {
  return _viewMode == GeminiViewMode::kLive;
}

- (void)reset {
  _thinkingStartTime = base::TimeTicks();
  _hasConversation = NO;
  _viewMode = GeminiViewMode::kUnknown;
  _processingStatus = GeminiClientMode::kUnknown;
  _lastProcessingStatusUpdateViewMode = GeminiViewMode::kUnknown;
  _personalizationNoticeVisible = NO;
  _entryPointSuppressesSuggestionChips = NO;
  _currentUIState = {};
}

#pragma mark - Private

- (void)updateUIState:(GeminiContainerUIState)state {
  _currentUIState = state;
  [self.delegate didChangeUIState:_currentUIState];
}

- (void)resetToZeroStateWithDetent:(AssistantContainerDetent)detent {
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  _hasConversation = NO;
  _thinkingStartTime = base::TimeTicks();
  [self updateUIState:GeminiContainerUIState::ZeroState(detent)];
}

// Returns the default Floaty UI state based on whether there is an active
// conversation.
- (GeminiContainerUIState)defaultFloatyUIState {
  return _hasConversation ? GeminiContainerUIState::ExpandedResponse()
                          : GeminiContainerUIState::ZeroState();
}

// Handles processing status updates while in Live mode.
- (void)updateProcessingStatusForLiveMode {
  // While in Live mode, update conversation state without pushing to the
  // consumer if the status changes to responding.
  if (_processingStatus == GeminiClientMode::kResponding) {
    _hasConversation = YES;
  }
}

// Handles processing status updates while in Floaty mode.
- (void)updateProcessingStatusForFloatyModeWithError:(NSError*)error {
  GeminiContainerUIState state;

  // Any transition from `kThinking` to a status other than
  // `kResponding` (including `kDormant` with or without an `error`) means
  // something went wrong, so reset the thinking timer and restore
  // the default Floaty UI state.
  if (!_thinkingStartTime.is_null() &&
      _processingStatus != GeminiClientMode::kResponding) {
    _thinkingStartTime = base::TimeTicks();
    state = [self defaultFloatyUIState];
    [self updateUIState:state];
    return;
  }

  switch (_processingStatus) {
    case GeminiClientMode::kThinking:
      _hasConversation = YES;
      _thinkingStartTime = base::TimeTicks::Now();
      state = GeminiContainerUIState::Minimized(/*has_grabber=*/NO);
      break;
    case GeminiClientMode::kResponding: {
      _hasConversation = YES;
      BOOL shouldExpand = [self shouldExpandOnResponding];
      state = shouldExpand
                  ? GeminiContainerUIState::ExpandedResponse()
                  : GeminiContainerUIState::Minimized(/*has_grabber=*/YES);
      _thinkingStartTime = base::TimeTicks();
      break;
    }
    case GeminiClientMode::kPreviousConversationLoading:
      _hasConversation = YES;
      state = GeminiContainerUIState::ExpandedResponse();
      break;
    case GeminiClientMode::kDormant:
      // Reset the UI to the default state if `kDormant` was entered with an
      // `error`; otherwise ignore the update to preserve the current container
      // state.
      if (error != nil) {
        [self updateUIState:[self defaultFloatyUIState]];
      }
      return;
    case GeminiClientMode::kListening:
    case GeminiClientMode::kTranscribing:
    case GeminiClientMode::kUnknown:
      return;
  }

  // Actuation suppresses UI updates during processing.
  if (_currentUIState.actuating) {
    return;
  }

  [self updateUIState:state];
}

- (BOOL)shouldExpandOnResponding {
  if (_thinkingStartTime.is_null()) {
    return NO;
  }

  base::TimeDelta thinkingDuration =
      base::TimeTicks::Now() - _thinkingStartTime;
  return thinkingDuration <= base::Seconds(GetGeminiResponseReadyInterval());
}

@end
