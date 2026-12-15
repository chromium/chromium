// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_CONTAINER_UI_STATE_MANAGER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_CONTAINER_UI_STATE_MANAGER_H_

#import <Foundation/Foundation.h>

#import <optional>

#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_view_state_delegate.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"

namespace gemini {
enum class EntryPoint;
}  // namespace gemini

// Declarative description of the container UI state.
struct GeminiContainerUIState {
  // Returns a zero-state configuration with the specified detent (defaults to
  // medium).
  static GeminiContainerUIState ZeroState(
      AssistantContainerDetent detent = AssistantContainerDetent::kMedium);

  // Returns an expanded response state (medium detent, grabber visible, zero
  // state hidden).
  static GeminiContainerUIState ExpandedResponse();

  // Returns a minimized state with or without a grabber.
  static GeminiContainerUIState Minimized(BOOL has_grabber);

  // Returns an actuating state that takes over the UI until completed.
  static GeminiContainerUIState Actuating();

  // Returns how the actuation worklog should be presented, or `std::nullopt`
  // when the worklog is hidden (i.e. outside of actuation).
  std::optional<ActuationWorklogDisplayMode> WorklogDisplayMode() const;

  // Returns whether the Gemini input plate should be shown. Hidden while
  // actuating.
  bool InputPlateVisible() const;

  // Returns whether the Gemini header should be shown. Hidden while actuating.
  bool HeaderVisible() const;

  bool operator==(const GeminiContainerUIState& other) const = default;

  AssistantContainerDetent detent;
  BOOL hasGrabber;
  BOOL zeroStateVisible;
  BOOL actuating;
};

// Delegate protocol for handling UI state changes from the state manager.
@protocol GeminiContainerUIStateManagerDelegate <NSObject>

// Notifies the delegate that the container UI state has changed.
- (void)didChangeUIState:(GeminiContainerUIState)containerUIState;

@end

// Manages the state transitions and timing for the Gemini container UI.
@interface GeminiContainerUIStateManager : NSObject

// Delegate to receive UI state update notifications.
@property(nonatomic, weak) id<GeminiContainerUIStateManagerDelegate> delegate;

// Current UI state of the container.
@property(nonatomic, readonly) GeminiContainerUIState currentUIState;

// Current processing status of the Gemini client.
@property(nonatomic, readonly) ios::provider::GeminiClientMode processingStatus;

// Current view mode of the Gemini UI (e.g. floaty or live).
@property(nonatomic, readonly) ios::provider::GeminiViewMode viewMode;

// View mode when `processingStatus` was last updated.
@property(nonatomic, readonly)
    ios::provider::GeminiViewMode lastProcessingStatusUpdateViewMode;

// Whether the zero-state suggestion chips are suppressed (e.g. while the
// personalization notice is shown or for an entry point that suppresses chips
// until a new chat is started). Restored to NO by `reset`.
@property(nonatomic, readonly) BOOL zeroStateSuggestionChipsSuppressed;

// Whether the input plate should be focused on initial container invocation
// based on the current UI state and `kIOSGeminiBottomSheetMigration`
// configuration. Always returns NO when the container is minimized or its input
// plate is hidden (e.g., auto-submit or actuation), regardless of the feature
// parameter.
@property(nonatomic, readonly) BOOL shouldFocusInputPlateOnInitialInvocation;

// TODO(crbug.com/535579970): Remove or move to private after the bottom sheet
// migration is complete.
// Returns whether `entryPoint` suppresses zero-state suggestion chips on
// invocation.
+ (BOOL)shouldSuppressSuggestionChipsForEntryPoint:
    (gemini::EntryPoint)entryPoint;

// Resets and applies the initial container UI state. `hasConversation`
// indicates whether the container is starting with an existing conversation.
- (void)setupInitialUIStateWithConversation:(BOOL)hasConversation;

// Resets and applies the initial container UI state for an auto-submit flow.
- (void)setupInitialUIStateForAutoSubmit;

// Handles actuation state transitions.
- (void)handleActuationStateChanged:(BOOL)actuating;

// Updates the view mode and notifies the delegate if UI state changes.
- (void)transitionToMode:(ios::provider::GeminiViewMode)mode;

// Updates the processing status with an optional `error`, manages the thinking
// timer internally, and notifies the delegate if UI state changes.
- (void)transitionToProcessingStatus:
            (ios::provider::GeminiClientMode)processingStatus
                               error:(NSError*)error;

// Handles user tapping the new chat button, clearing entry-point suggestion
// chip suppression and notifying the delegate with the new zero-state state
// preserving the current detent.
- (void)handleNewChat;

// Handles response cancellation and notifies the delegate with the expanded
// state if cancelled via the stop button.
- (void)handleResponseCancellationWithReason:(GeminiCancelType)reason;

// Handles the personalization notice being shown or hidden, which suppresses or
// restores the zero-state suggestion chips.
- (void)handlePersonalizationNoticeVisibilityChanged:(BOOL)visible;

// Updates entry-point suppression of zero-state suggestion chips for
// `entryPoint`. Suppression lasts until a new chat is started or `reset` is
// called.
- (void)updateSuggestionChipsSuppressionForEntryPoint:
    (gemini::EntryPoint)entryPoint;

// Handles completion of loading a previous conversation.
- (void)didFinishLoadingConversationWithID:(NSString*)conversationID
                                     error:(NSError*)error;

// Updates the detent on the current state (e.g., when the user drags
// the sheet).
- (void)updateDetent:(AssistantContainerDetent)detent;

// Returns whether the container should be dismissed in its current state (i.e.
// when floaty is minimized in zero state with Chrome Next IA enabled).
- (BOOL)shouldBeDismissed;

// Returns whether the Gemini UI is currently in Live mode.
- (BOOL)isInGeminiLiveMode;

// Disconnects and resets internal state and timer.
- (void)reset;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_CONTAINER_UI_STATE_MANAGER_H_
