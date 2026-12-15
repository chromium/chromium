// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_ui_state_manager.h"

#import <optional>

#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

@interface GeminiContainerUIStateManager (Testing)
@property(nonatomic, assign) BOOL hasConversation;
@property(nonatomic, assign) GeminiContainerUIState currentUIState;
@end

@interface FakeGeminiContainerUIStateManagerDelegate
    : NSObject <GeminiContainerUIStateManagerDelegate>
@property(nonatomic, assign) GeminiContainerUIState lastUIState;
@property(nonatomic, assign) NSInteger changeCount;
- (void)reset;
@end

@implementation FakeGeminiContainerUIStateManagerDelegate

- (void)didChangeUIState:(GeminiContainerUIState)containerUIState {
  _lastUIState = containerUIState;
  _changeCount++;
}

- (void)reset {
  _lastUIState = {};
  _changeCount = 0;
}

@end

class GeminiContainerUIStateManagerTest : public PlatformTest {
 public:
  GeminiContainerUIStateManagerTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        state_manager_([[GeminiContainerUIStateManager alloc] init]),
        delegate_([[FakeGeminiContainerUIStateManagerDelegate alloc] init]) {
    scoped_feature_list_.InitWithFeatures(
        {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});
    state_manager_.delegate = delegate_;
  }

 protected:
  // Enables `kIOSGeminiBottomSheetMigration` with the given initial input plate
  // focus param value.
  void EnableBottomSheetWithInputPlateFocusMode(
      base::test::ScopedFeatureList& feature_list,
      const char* mode) {
    feature_list.InitWithFeaturesAndParameters(
        {{kAssistantContainer, {}},
         {kIOSGeminiBottomSheetMigration,
          {{kIOSGeminiBottomSheetMigrationInitialInputPlateFocusParam, mode}}}},
        {});
  }

  base::test::TaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  GeminiContainerUIStateManager* state_manager_;
  FakeGeminiContainerUIStateManagerDelegate* delegate_;
};

// Tests that GeminiContainerUIState factory methods produce the expected
// configurations.
TEST_F(GeminiContainerUIStateManagerTest, TestUIStateFactoryMethods) {
  GeminiContainerUIState default_zero_state =
      GeminiContainerUIState::ZeroState();
  EXPECT_EQ(AssistantContainerDetent::kMedium, default_zero_state.detent);
  EXPECT_TRUE(default_zero_state.hasGrabber);
  EXPECT_TRUE(default_zero_state.zeroStateVisible);
  EXPECT_FALSE(default_zero_state.actuating);

  GeminiContainerUIState custom_zero_state =
      GeminiContainerUIState::ZeroState(AssistantContainerDetent::kLarge);
  EXPECT_EQ(AssistantContainerDetent::kLarge, custom_zero_state.detent);
  EXPECT_TRUE(custom_zero_state.hasGrabber);
  EXPECT_TRUE(custom_zero_state.zeroStateVisible);
  EXPECT_FALSE(custom_zero_state.actuating);

  GeminiContainerUIState expanded = GeminiContainerUIState::ExpandedResponse();
  EXPECT_EQ(AssistantContainerDetent::kMedium, expanded.detent);
  EXPECT_TRUE(expanded.hasGrabber);
  EXPECT_FALSE(expanded.zeroStateVisible);
  EXPECT_FALSE(expanded.actuating);

  GeminiContainerUIState minimized_without_grabber =
      GeminiContainerUIState::Minimized(/*has_grabber=*/NO);
  EXPECT_EQ(AssistantContainerDetent::kMinimized,
            minimized_without_grabber.detent);
  EXPECT_FALSE(minimized_without_grabber.hasGrabber);
  EXPECT_FALSE(minimized_without_grabber.zeroStateVisible);
  EXPECT_FALSE(minimized_without_grabber.actuating);

  GeminiContainerUIState minimized_with_grabber =
      GeminiContainerUIState::Minimized(/*has_grabber=*/YES);
  EXPECT_EQ(AssistantContainerDetent::kMinimized,
            minimized_with_grabber.detent);
  EXPECT_TRUE(minimized_with_grabber.hasGrabber);
  EXPECT_FALSE(minimized_with_grabber.zeroStateVisible);
  EXPECT_FALSE(minimized_with_grabber.actuating);

  GeminiContainerUIState actuating = GeminiContainerUIState::Actuating();
  EXPECT_EQ(AssistantContainerDetent::kMedium, actuating.detent);
  EXPECT_TRUE(actuating.hasGrabber);
  EXPECT_FALSE(actuating.zeroStateVisible);
  EXPECT_TRUE(actuating.actuating);
}

// Tests that `WorklogDisplayMode()` maps each detent to its worklog
// presentation while actuating, and is unset otherwise.
TEST_F(GeminiContainerUIStateManagerTest, TestWorklogDisplayMode) {
  GeminiContainerUIState state = GeminiContainerUIState::Actuating();

  state.detent = AssistantContainerDetent::kMinimized;
  EXPECT_EQ(std::make_optional(ActuationWorklogDisplayModeMinimized),
            state.WorklogDisplayMode());
  state.detent = AssistantContainerDetent::kMedium;
  EXPECT_EQ(std::make_optional(ActuationWorklogDisplayModeCompact),
            state.WorklogDisplayMode());
  state.detent = AssistantContainerDetent::kLarge;
  EXPECT_EQ(std::make_optional(ActuationWorklogDisplayModeExpanded),
            state.WorklogDisplayMode());

  state.actuating = NO;
  state.detent = AssistantContainerDetent::kMinimized;
  EXPECT_FALSE(state.WorklogDisplayMode().has_value());
  state.detent = AssistantContainerDetent::kMedium;
  EXPECT_FALSE(state.WorklogDisplayMode().has_value());
  state.detent = AssistantContainerDetent::kLarge;
  EXPECT_FALSE(state.WorklogDisplayMode().has_value());
}

// Tests that `InputPlateVisible()` is false only while actuating.
TEST_F(GeminiContainerUIStateManagerTest, TestInputPlateVisible) {
  EXPECT_TRUE(GeminiContainerUIState().InputPlateVisible());
  EXPECT_TRUE(GeminiContainerUIState::ZeroState().InputPlateVisible());
  EXPECT_TRUE(GeminiContainerUIState::ExpandedResponse().InputPlateVisible());
  EXPECT_TRUE(GeminiContainerUIState::Minimized(/*has_grabber=*/YES)
                  .InputPlateVisible());
  EXPECT_FALSE(GeminiContainerUIState::Actuating().InputPlateVisible());
}

// Tests that `HeaderVisible()` is false only while actuating.
TEST_F(GeminiContainerUIStateManagerTest, TestHeaderVisible) {
  EXPECT_TRUE(GeminiContainerUIState().HeaderVisible());
  EXPECT_TRUE(GeminiContainerUIState::ZeroState().HeaderVisible());
  EXPECT_TRUE(GeminiContainerUIState::ExpandedResponse().HeaderVisible());
  EXPECT_TRUE(
      GeminiContainerUIState::Minimized(/*has_grabber=*/YES).HeaderVisible());
  EXPECT_FALSE(GeminiContainerUIState::Actuating().HeaderVisible());
}

// Tests that initial state properties are correctly set upon initialization.
TEST_F(GeminiContainerUIStateManagerTest, TestInitialProperties) {
  EXPECT_EQ(ios::provider::GeminiViewMode::kUnknown, state_manager_.viewMode);
  EXPECT_EQ(ios::provider::GeminiViewMode::kUnknown,
            state_manager_.lastProcessingStatusUpdateViewMode);
  EXPECT_FALSE([state_manager_ isInGeminiLiveMode]);
  EXPECT_EQ(ios::provider::GeminiClientMode::kUnknown,
            state_manager_.processingStatus);
  EXPECT_EQ(AssistantContainerDetent::kMinimized,
            state_manager_.currentUIState.detent);
  EXPECT_FALSE(state_manager_.currentUIState.hasGrabber);
  EXPECT_FALSE(state_manager_.currentUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.currentUIState.actuating);
  EXPECT_FALSE(state_manager_.hasConversation);
}

// Tests that `setupInitialUIStateWithConversation:NO` returns the default zero
// state configuration.
TEST_F(GeminiContainerUIStateManagerTest, TestInitialState) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_TRUE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.hasConversation);
  EXPECT_EQ(ios::provider::GeminiViewMode::kFloaty, state_manager_.viewMode);
  EXPECT_FALSE([state_manager_ isInGeminiLiveMode]);
  EXPECT_EQ(ios::provider::GeminiClientMode::kDormant,
            state_manager_.processingStatus);
}

// Tests that `setupInitialUIStateWithConversation:YES` sets the processing
// status to `kPreviousConversationLoading` and configures an expanded response
// state instead of zero state.
TEST_F(GeminiContainerUIStateManagerTest, TestInitialStateWithConversation) {
  [state_manager_ setupInitialUIStateWithConversation:YES];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);
  EXPECT_EQ(ios::provider::GeminiViewMode::kFloaty, state_manager_.viewMode);
  EXPECT_EQ(ios::provider::GeminiClientMode::kPreviousConversationLoading,
            state_manager_.processingStatus);
}

// Tests that switching to Live mode configures a minimized container without a
// grabber.
TEST_F(GeminiContainerUIStateManagerTest, TestSwitchToLiveMode) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [delegate_ reset];
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kLive];
  EXPECT_TRUE([state_manager_ isInGeminiLiveMode]);
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_FALSE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.hasConversation);
}

// Tests that switching to kLive minimizes the container, hides the grabber,
// and removes the zero state while preserving conversation state, and
// subsequent processing status changes in live mode do not override live mode
// container dimensions while transitioning conversation state to true on
// response.
TEST_F(GeminiContainerUIStateManagerTest, TestUpdateUIStateFromLiveMode) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_FALSE(state_manager_.hasConversation);

  [delegate_ reset];
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kLive];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_FALSE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.hasConversation);

  // Subsequent processing status changes should not notify delegate in live
  // mode, but responding changes conversation state to YES.
  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_EQ(0, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized,
            state_manager_.currentUIState.detent);
  EXPECT_FALSE(state_manager_.currentUIState.hasGrabber);
  EXPECT_FALSE(state_manager_.currentUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);
}

// Tests that switching from live to floaty expands the container to medium,
// adds a grabber, and sets zero state when conversation state was preserved.
TEST_F(GeminiContainerUIStateManagerTest,
       TestSwitchFromLiveToFloatyWithPreservedZeroState) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_FALSE(state_manager_.hasConversation);

  // Switch to live mode.
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kLive];
  EXPECT_FALSE(state_manager_.hasConversation);

  // Switch back to floaty without response. Grabber is added, container
  // expands, and preserved zero state is restored.
  [delegate_ reset];
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kFloaty];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_TRUE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.hasConversation);
}

// Tests that switching from live to floaty adds a grabber, expands the
// container to medium, and sets zero state to NO when a response occurred
// during live mode.
TEST_F(GeminiContainerUIStateManagerTest,
       TestSwitchFromLiveToFloatyAfterResponse) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_FALSE(state_manager_.hasConversation);

  // Switch to live mode.
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kLive];

  // Gemini responds in live mode.
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_TRUE(state_manager_.hasConversation);

  // Switch back to floaty mode. Grabber is added, container expands, and zero
  // state NO is returned.
  [delegate_ reset];
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kFloaty];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);
}

// Tests that switching back to Floaty mode with an active conversation returns
// expanded response.
TEST_F(GeminiContainerUIStateManagerTest, TestSwitchToFloatyWithConversation) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  state_manager_.hasConversation = YES;
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kLive];

  [delegate_ reset];
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kFloaty];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);
}

// Tests that transitionToMode with kFloaty does not change the default
// container UI state values when already in Floaty mode.
TEST_F(GeminiContainerUIStateManagerTest,
       TestTransitionToModeFloatyPreservesDefaultUIState) {
  [state_manager_ setupInitialUIStateWithConversation:NO];

  EXPECT_EQ(AssistantContainerDetent::kMedium,
            state_manager_.currentUIState.detent);
  EXPECT_TRUE(state_manager_.currentUIState.hasGrabber);
  EXPECT_TRUE(state_manager_.currentUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.hasConversation);

  [delegate_ reset];
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kFloaty];
  EXPECT_EQ(0, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium,
            state_manager_.currentUIState.detent);
  EXPECT_TRUE(state_manager_.currentUIState.hasGrabber);
  EXPECT_TRUE(state_manager_.currentUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.hasConversation);
}

// Tests that updating processing status correctly transitions state based on
// processingStatus.
TEST_F(GeminiContainerUIStateManagerTest,
       TestUpdateUIStateFromProcessingStatus) {
  [state_manager_ setupInitialUIStateWithConversation:NO];

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_FALSE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);

  [delegate_ reset];
  [state_manager_ transitionToProcessingStatus:ios::provider::GeminiClientMode::
                                                   kPreviousConversationLoading
                                         error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);
}

// Tests that in floaty mode, thinking and previous conversation loading both
// set hasConversation to YES and zero state to NO.
TEST_F(GeminiContainerUIStateManagerTest,
       TestFloatyModeThinkingAndPreviousConversationLoadingSetsZeroStateToNo) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_FALSE(state_manager_.hasConversation);

  // Transition to thinking.
  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_TRUE(state_manager_.hasConversation);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);

  // Reset conversation to NO via new chat button.
  [delegate_ reset];
  [state_manager_ handleNewChat];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_FALSE(state_manager_.hasConversation);
  EXPECT_TRUE(delegate_.lastUIState.zeroStateVisible);

  // Transition to previous conversation loading.
  [delegate_ reset];
  [state_manager_ transitionToProcessingStatus:ios::provider::GeminiClientMode::
                                                   kPreviousConversationLoading
                                         error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_TRUE(state_manager_.hasConversation);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
}

// Tests that Responding status arriving within the allowed interval
// auto-expands the container.
TEST_F(GeminiContainerUIStateManagerTest, TestRespondingWithinIntervalExpands) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];

  task_environment_.FastForwardBy(
      base::Seconds(GetGeminiResponseReadyInterval() - 1));

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);
}

// Tests that Responding status arriving after the allowed interval keeps the
// container minimized with a grabber.
TEST_F(GeminiContainerUIStateManagerTest,
       TestRespondingAfterIntervalStaysMinimizedWithGrabber) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];

  task_environment_.FastForwardBy(
      base::Seconds(GetGeminiResponseReadyInterval() + 1));

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);
}

// Tests that thinking timer resets if the next change after thinking is a mode
// change rather than responding.
TEST_F(GeminiContainerUIStateManagerTest,
       TestThinkingTimerResetsIfNextChangeIsModeChange) {
  [state_manager_ setupInitialUIStateWithConversation:NO];

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_FALSE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);

  // Next change is a mode change to live mode (not responding).
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kLive];

  // Switch back to floaty.
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kFloaty];
  state_manager_.currentUIState = {
      .detent = AssistantContainerDetent::kMinimized,
      .hasGrabber = NO,
      .zeroStateVisible = NO,
  };

  // When responding status arrives, timer was reset so container stays
  // minimized.
  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
}

// Tests that thinking timer resets if the next change after thinking is a
// status change other than responding (e.g. dormant).
TEST_F(GeminiContainerUIStateManagerTest,
       TestThinkingTimerResetsIfNextChangeIsDormantStatus) {
  [state_manager_ setupInitialUIStateWithConversation:NO];

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_FALSE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);

  // Next change is dormant status (not responding).
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kDormant
                             error:nil];

  // When responding subsequently arrives within interval, timer was reset so
  // container stays minimized.
  task_environment_.FastForwardBy(
      base::Seconds(GetGeminiResponseReadyInterval() - 1));
  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
}

// Tests that handleNewChat preserves the container detent and restores
// zero state.
TEST_F(GeminiContainerUIStateManagerTest, TestHandleNewChatPreservesDetent) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_ updateDetent:AssistantContainerDetent::kMinimized];
  state_manager_.hasConversation = YES;

  [delegate_ reset];
  [state_manager_ handleNewChat];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_TRUE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.hasConversation);
}

// Tests that response cancellation with stop button sets expanded response.
TEST_F(GeminiContainerUIStateManagerTest, TestCancelWithStopButton) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  [delegate_ reset];
  [state_manager_
      handleResponseCancellationWithReason:GeminiCancelTypeStopButtonTapped];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);
}

// Tests that response cancellation with other reasons does not return a new
// configuration.
TEST_F(GeminiContainerUIStateManagerTest, TestCancelWithOtherReason) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [delegate_ reset];
  [state_manager_ handleResponseCancellationWithReason:
                      GeminiCancelTypeCollapsedStateCloseButtonTapped];
  EXPECT_EQ(0, delegate_.changeCount);
}

// Tests that updateDetent updates the current detent.
TEST_F(GeminiContainerUIStateManagerTest, TestUpdateDetent) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_ updateDetent:AssistantContainerDetent::kLarge];
  EXPECT_EQ(AssistantContainerDetent::kLarge,
            state_manager_.currentUIState.detent);
}

// Tests that reset restores state manager properties.
TEST_F(GeminiContainerUIStateManagerTest, TestReset) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  state_manager_.hasConversation = YES;
  [state_manager_ handlePersonalizationNoticeVisibilityChanged:YES];
  [state_manager_ reset];
  EXPECT_EQ(ios::provider::GeminiViewMode::kUnknown, state_manager_.viewMode);
  EXPECT_EQ(ios::provider::GeminiViewMode::kUnknown,
            state_manager_.lastProcessingStatusUpdateViewMode);
  EXPECT_EQ(ios::provider::GeminiClientMode::kUnknown,
            state_manager_.processingStatus);
  EXPECT_FALSE(state_manager_.hasConversation);
  EXPECT_FALSE(state_manager_.zeroStateSuggestionChipsSuppressed);
}

// Tests that `reset` ends actuation, so that the input plate is visible again.
TEST_F(GeminiContainerUIStateManagerTest, TestResetEndsActuation) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_ handleActuationStateChanged:YES];
  ASSERT_FALSE(state_manager_.currentUIState.InputPlateVisible());

  [state_manager_ reset];
  EXPECT_FALSE(state_manager_.currentUIState.actuating);
  EXPECT_TRUE(state_manager_.currentUIState.InputPlateVisible());
}

// Tests that shouldBeDismissed returns YES only when Floaty is minimized in
// zero state with Chrome Next IA enabled.
TEST_F(GeminiContainerUIStateManagerTest, TestShouldBeDismissed) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kChromeNextIa);

  [state_manager_ setupInitialUIStateWithConversation:NO];
  // Floaty mode at medium detent should not be dismissed.
  EXPECT_FALSE([state_manager_ shouldBeDismissed]);

  // Floaty mode at minimized detent in zero state should be dismissed.
  [state_manager_ updateDetent:AssistantContainerDetent::kMinimized];
  EXPECT_TRUE([state_manager_ shouldBeDismissed]);

  // Floaty mode with active conversation at minimized detent should not be
  // dismissed.
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  EXPECT_FALSE([state_manager_ shouldBeDismissed]);

  // Resetting conversation via new chat button at minimized detent should be
  // dismissed.
  [state_manager_ handleNewChat];
  EXPECT_TRUE([state_manager_ shouldBeDismissed]);
}

// Tests that shouldBeDismissed returns NO at minimized detent when Chrome
// Next IA is disabled even in zero state.
TEST_F(GeminiContainerUIStateManagerTest, TestShouldBeDismissedNextIaDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kChromeNextIa);

  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_ updateDetent:AssistantContainerDetent::kMinimized];
  EXPECT_FALSE([state_manager_ shouldBeDismissed]);
}

// Tests that shouldBeDismissed returns NO when view mode is not Floaty even at
// minimized detent in zero state.
TEST_F(GeminiContainerUIStateManagerTest, TestShouldBeDismissedNonFloatyMode) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kChromeNextIa);

  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kLive];
  [state_manager_ updateDetent:AssistantContainerDetent::kMinimized];
  EXPECT_FALSE([state_manager_ shouldBeDismissed]);
}

// Tests that actuation defers response expansion until it ends.
TEST_F(GeminiContainerUIStateManagerTest, TestActuationDefersExpansion) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [delegate_ reset];

  [state_manager_ handleActuationStateChanged:YES];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_TRUE(state_manager_.currentUIState.actuating);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.actuating);

  // Transitioning processing status while actuating should not notify delegate.
  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  EXPECT_EQ(0, delegate_.changeCount);
  EXPECT_TRUE(state_manager_.currentUIState.actuating);

  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_EQ(0, delegate_.changeCount);
  EXPECT_TRUE(state_manager_.currentUIState.actuating);

  // Deactivating actuation should restore to expanded response.
  [state_manager_ handleActuationStateChanged:NO];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_FALSE(state_manager_.currentUIState.actuating);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_FALSE(delegate_.lastUIState.actuating);
}

// Tests that actuation is ignored without the bottom sheet migration, as the
// actuation UI doesn't exist without it.
TEST_F(GeminiContainerUIStateManagerTest,
       TestActuationIgnoredWithoutBottomSheetMigration) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kAssistantContainer},
                                       {kIOSGeminiBottomSheetMigration});
  [delegate_ reset];

  [state_manager_ handleActuationStateChanged:YES];
  EXPECT_EQ(0, delegate_.changeCount);
  EXPECT_FALSE(state_manager_.currentUIState.actuating);
}

// Tests that shouldBeDismissed returns NO while actuating at minimized detent.
TEST_F(GeminiContainerUIStateManagerTest, TestShouldBeDismissedWhileActuating) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kChromeNextIa);

  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_ updateDetent:AssistantContainerDetent::kMinimized];
  EXPECT_TRUE([state_manager_ shouldBeDismissed]);

  [state_manager_ handleActuationStateChanged:YES];
  [state_manager_ updateDetent:AssistantContainerDetent::kMinimized];
  EXPECT_FALSE([state_manager_ shouldBeDismissed]);
}

// Tests that responding status arriving within the allowed interval after
// actuation completes auto-expands the container, even if total thinking time
// exceeded the interval during actuation.
TEST_F(GeminiContainerUIStateManagerTest, TestRespondingAfterActuationExpands) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  [state_manager_ handleActuationStateChanged:YES];
  task_environment_.FastForwardBy(
      base::Seconds(GetGeminiResponseReadyInterval() + 5));
  [state_manager_ handleActuationStateChanged:NO];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];

  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
}

// Tests that `didFinishLoadingConversationWithID:error:` switches to zero state
// when an error occurs, and does nothing when `error` is nil.
TEST_F(GeminiContainerUIStateManagerTest,
       TestDidFinishLoadingConversationWithErrorSwitchesToZeroState) {
  [state_manager_ setupInitialUIStateWithConversation:YES];
  EXPECT_TRUE(state_manager_.hasConversation);
  EXPECT_FALSE(state_manager_.currentUIState.zeroStateVisible);

  // Finishing without error keeps the current conversation state.
  [delegate_ reset];
  [state_manager_ didFinishLoadingConversationWithID:@"conv_123" error:nil];
  EXPECT_EQ(0, delegate_.changeCount);
  EXPECT_TRUE(state_manager_.hasConversation);
  EXPECT_FALSE(state_manager_.currentUIState.zeroStateVisible);

  // Finishing with an error resets to zero state.
  NSError* error = [NSError errorWithDomain:@"TestDomain" code:1 userInfo:nil];
  [state_manager_ didFinishLoadingConversationWithID:@"conv_123" error:error];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_TRUE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.hasConversation);
}

// Tests that `lastProcessingStatusUpdateViewMode` only updates when
// `transitionToProcessingStatus:error:` runs, allowing status updates with an
// unchanged `processingStatus` to be processed after a mode switch while
// deduplicating repeated updates within the same mode.
TEST_F(GeminiContainerUIStateManagerTest,
       TestLastProcessingStatusUpdateViewModeTracksStatusUpdatesAcrossModes) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_EQ(ios::provider::GeminiViewMode::kFloaty, state_manager_.viewMode);
  EXPECT_EQ(ios::provider::GeminiClientMode::kDormant,
            state_manager_.processingStatus);
  EXPECT_EQ(ios::provider::GeminiViewMode::kUnknown,
            state_manager_.lastProcessingStatusUpdateViewMode);

  // First `kDormant` update in Floaty records `kFloaty` as the last update
  // view mode even though `processingStatus` was already `kDormant`.
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kDormant
                             error:nil];
  EXPECT_EQ(ios::provider::GeminiViewMode::kFloaty,
            state_manager_.lastProcessingStatusUpdateViewMode);

  // Switching to Live mode updates `viewMode` without updating
  // `lastProcessingStatusUpdateViewMode`.
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kLive];
  EXPECT_EQ(ios::provider::GeminiViewMode::kLive, state_manager_.viewMode);
  EXPECT_EQ(ios::provider::GeminiViewMode::kFloaty,
            state_manager_.lastProcessingStatusUpdateViewMode);

  // Receiving `kDormant` in Live mode updates
  // `lastProcessingStatusUpdateViewMode` to `kLive`.
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kDormant
                             error:nil];
  EXPECT_EQ(ios::provider::GeminiViewMode::kLive,
            state_manager_.lastProcessingStatusUpdateViewMode);

  // Switching back to Floaty and receiving `kDormant` with an error processes
  // the error because `viewMode` changed since the last status update, then
  // deduplicates a subsequent identical `kDormant` error in Floaty.
  [state_manager_ transitionToMode:ios::provider::GeminiViewMode::kFloaty];
  [delegate_ reset];
  NSError* error = [NSError errorWithDomain:@"TestDomain" code:1 userInfo:nil];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kDormant
                             error:error];
  EXPECT_EQ(ios::provider::GeminiViewMode::kFloaty,
            state_manager_.lastProcessingStatusUpdateViewMode);
  EXPECT_EQ(1, delegate_.changeCount);

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kDormant
                             error:error];
  EXPECT_EQ(0, delegate_.changeCount);
}

// Tests that an auto-submit flow starts minimized without a grabber, stays
// minimized during `kThinking`, expands to medium on `kResponding`, and falls
// back to zero state if an error arrives before `kThinking`.
TEST_F(GeminiContainerUIStateManagerTest, TestAutoSubmitLifecycle) {
  [state_manager_ setupInitialUIStateForAutoSubmit];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_FALSE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_FALSE(state_manager_.hasConversation);
  EXPECT_EQ(ios::provider::GeminiViewMode::kFloaty, state_manager_.viewMode);
  EXPECT_EQ(ios::provider::GeminiClientMode::kUnknown,
            state_manager_.processingStatus);

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_FALSE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);
  EXPECT_TRUE(state_manager_.hasConversation);

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);

  // If an error arrives before reaching `kThinking`, fall back to zero state.
  [state_manager_ reset];
  [delegate_ reset];
  [state_manager_ setupInitialUIStateForAutoSubmit];
  [delegate_ reset];
  NSError* error = [NSError errorWithDomain:@"test" code:1 userInfo:nil];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kDormant
                             error:error];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_TRUE(delegate_.lastUIState.zeroStateVisible);
}

// Tests that starting minimized for auto-submit does not trigger dismissal
// under `kChromeNextIa` while awaiting thinking, and resumes dismissing in
// zero state after starting a new chat.
TEST_F(GeminiContainerUIStateManagerTest,
       TestAutoSubmitDoesNotDismissBeforeThinkingWithChromeNextIa) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration, kChromeNextIa}, {});

  [state_manager_ setupInitialUIStateForAutoSubmit];
  ASSERT_EQ(AssistantContainerDetent::kMinimized,
            state_manager_.currentUIState.detent);
  EXPECT_FALSE([state_manager_ shouldBeDismissed]);

  [state_manager_ handleNewChat];
  EXPECT_TRUE([state_manager_ shouldBeDismissed]);
}

// Tests that entry-point and personalization-notice suggestion chip suppression
// are independent and cleared by `handleNewChat` and `reset`.
TEST_F(GeminiContainerUIStateManagerTest,
       TestZeroStateSuggestionChipsSuppressionClearedByNewChatAndReset) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAppSwitcherAISummarization, kPageActionMenu}, {});

  ASSERT_FALSE(state_manager_.zeroStateSuggestionChipsSuppressed);

  // Non-suppressing entry points do not suppress chips.
  [state_manager_ updateSuggestionChipsSuppressionForEntryPoint:
                      gemini::EntryPoint::OverflowMenu];
  EXPECT_FALSE(state_manager_.zeroStateSuggestionChipsSuppressed);

  // Entry-point suppression is cleared by `handleNewChat`.
  [state_manager_ updateSuggestionChipsSuppressionForEntryPoint:
                      gemini::EntryPoint::AppSwitcherAISummarization];
  EXPECT_TRUE(state_manager_.zeroStateSuggestionChipsSuppressed);
  [state_manager_ handleNewChat];
  EXPECT_FALSE(state_manager_.zeroStateSuggestionChipsSuppressed);

  // Dismissing the personalization notice does not clear entry-point
  // suppression.
  [state_manager_ updateSuggestionChipsSuppressionForEntryPoint:
                      gemini::EntryPoint::AppSwitcherAISummarization];
  [state_manager_ handlePersonalizationNoticeVisibilityChanged:YES];
  EXPECT_TRUE(state_manager_.zeroStateSuggestionChipsSuppressed);
  [state_manager_ handlePersonalizationNoticeVisibilityChanged:NO];
  EXPECT_TRUE(state_manager_.zeroStateSuggestionChipsSuppressed);
  [state_manager_ handleNewChat];
  EXPECT_FALSE(state_manager_.zeroStateSuggestionChipsSuppressed);

  // Starting a new chat does not clear personalization-notice suppression.
  [state_manager_ updateSuggestionChipsSuppressionForEntryPoint:
                      gemini::EntryPoint::AppSwitcherAISummarization];
  [state_manager_ handlePersonalizationNoticeVisibilityChanged:YES];
  [state_manager_ handleNewChat];
  EXPECT_TRUE(state_manager_.zeroStateSuggestionChipsSuppressed);
  [state_manager_ handlePersonalizationNoticeVisibilityChanged:NO];
  EXPECT_FALSE(state_manager_.zeroStateSuggestionChipsSuppressed);

  // `reset` clears entry-point suppression as well.
  [state_manager_ updateSuggestionChipsSuppressionForEntryPoint:
                      gemini::EntryPoint::AppSwitcherAISummarization];
  EXPECT_TRUE(state_manager_.zeroStateSuggestionChipsSuppressed);
  [state_manager_ reset];
  EXPECT_FALSE(state_manager_.zeroStateSuggestionChipsSuppressed);
}

// Tests that `AppSwitcherAISummarization` does not suppress zero-state
// suggestion chips when `kAppSwitcherAISummarization` is disabled.
TEST_F(GeminiContainerUIStateManagerTest,
       TestAppSwitcherDoesNotSuppressSuggestionChipsWhenDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kPageActionMenu},
                                       {kAppSwitcherAISummarization});

  [state_manager_ updateSuggestionChipsSuppressionForEntryPoint:
                      gemini::EntryPoint::AppSwitcherAISummarization];
  EXPECT_FALSE(state_manager_.zeroStateSuggestionChipsSuppressed);
}

// Tests that `shouldFocusInputPlateOnInitialInvocation` returns NO when
// `kIOSGeminiBottomSheetMigration` is disabled.
TEST_F(GeminiContainerUIStateManagerTest,
       TestShouldFocusInputPlateOnInitialInvocationFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kAssistantContainer},
                                       {kIOSGeminiBottomSheetMigration});

  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateWithConversation:YES];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);
}

// Tests that `shouldFocusInputPlateOnInitialInvocation` returns NO for all
// initial states under the default `never` arm.
TEST_F(GeminiContainerUIStateManagerTest,
       TestShouldFocusInputPlateOnInitialInvocationDefaultNever) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateWithConversation:YES];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateForAutoSubmit];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);
}

// Tests that `shouldFocusInputPlateOnInitialInvocation` returns YES for
// non-auto-submit initial states and NO for auto-submit and actuation under the
// `always` arm.
TEST_F(GeminiContainerUIStateManagerTest,
       TestShouldFocusInputPlateOnInitialInvocationAlways) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusAlways);

  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_TRUE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateWithConversation:YES];
  EXPECT_TRUE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateForAutoSubmit];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ handleActuationStateChanged:YES];
  [state_manager_ setupInitialUIStateWithConversation:YES];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);
}

// Tests that `shouldFocusInputPlateOnInitialInvocation` returns YES only when
// starting with a conversation (and not auto-submitting or actuating) under the
// `with_conversation` arm.
TEST_F(GeminiContainerUIStateManagerTest,
       TestShouldFocusInputPlateOnInitialInvocationWithConversation) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusWithConversation);

  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateWithConversation:YES];
  EXPECT_TRUE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateForAutoSubmit];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ handleActuationStateChanged:YES];
  [state_manager_ setupInitialUIStateWithConversation:YES];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);
}

// Tests that `shouldFocusInputPlateOnInitialInvocation` returns YES only when
// starting in zero state (and not auto-submitting or actuating) under the
// `zero_state_only` arm.
TEST_F(GeminiContainerUIStateManagerTest,
       TestShouldFocusInputPlateOnInitialInvocationZeroStateOnly) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusZeroStateOnly);

  [state_manager_ setupInitialUIStateWithConversation:NO];
  EXPECT_TRUE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateWithConversation:YES];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateForAutoSubmit];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);

  [state_manager_ reset];
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_ handleActuationStateChanged:YES];
  EXPECT_FALSE(state_manager_.shouldFocusInputPlateOnInitialInvocation);
}

// Tests that when `kDormant` with an error arrives during actuation and
// actuation subsequently stops, `_thinkingStartTime` is cleared so the next
// prompt minimizes during `kThinking` and expands on `kResponding`.
TEST_F(GeminiContainerUIStateManagerTest,
       TestErrorDuringActuationClearsThinkingTimerForNextPrompt) {
  [state_manager_ setupInitialUIStateWithConversation:NO];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  [state_manager_ handleActuationStateChanged:YES];

  NSError* error = [NSError errorWithDomain:@"TestDomain" code:1 userInfo:nil];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kDormant
                             error:error];
  ASSERT_TRUE(state_manager_.currentUIState.actuating);

  // Stopping actuation after the error restores the expanded conversation UI.
  [delegate_ reset];
  [state_manager_ handleActuationStateChanged:NO];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_FALSE(state_manager_.currentUIState.actuating);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
  EXPECT_FALSE(delegate_.lastUIState.zeroStateVisible);

  // Sending a follow-up prompt minimizes during `kThinking` instead of hitting
  // the stale-timer error branch, and auto-expands when `kResponding` arrives
  // within the response-ready interval.
  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kThinking
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastUIState.detent);
  EXPECT_FALSE(delegate_.lastUIState.hasGrabber);

  [delegate_ reset];
  [state_manager_
      transitionToProcessingStatus:ios::provider::GeminiClientMode::kResponding
                             error:nil];
  EXPECT_EQ(1, delegate_.changeCount);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastUIState.detent);
  EXPECT_TRUE(delegate_.lastUIState.hasGrabber);
}
