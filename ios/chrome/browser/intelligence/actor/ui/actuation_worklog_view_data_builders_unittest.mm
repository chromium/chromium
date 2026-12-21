// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"

#import <utility>

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_item.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

NSString* const kTaskTitle = @"Task Title";
NSString* const kCurrentStep = @"Clicking button";
NSString* const kTaskDomain = @"example.com";

using enum actor::ActorTaskState;
using enum actor::ToolType;

using ActuationWorklogViewDataBuildersTest = PlatformTest;

// Tests that tools without a dedicated chip get a fallback chip.
TEST_F(ActuationWorklogViewDataBuildersTest, TestFallbackChipForUnmappedTool) {
  EXPECT_TRUE(ActuationWorklogChipForToolType(kSelect));
}

// Tests that no chip is built without a tool or for tools without a chip.
TEST_F(ActuationWorklogViewDataBuildersTest, TestNoChipForToolType) {
  EXPECT_FALSE(ActuationWorklogChipForToolType(std::nullopt));
  EXPECT_FALSE(ActuationWorklogChipForToolType(kWaitZeroDuration));
  EXPECT_FALSE(ActuationWorklogChipForToolType(kUnknown));
}

// Tests that the header's primary item pauses a pausable task, and stops any
// other task, in every display mode.
TEST_F(ActuationWorklogViewDataBuildersTest,
       TestHeaderPrimaryItemForTaskState) {
  struct Expectation {
    actor::ActorTaskState state;
    NSString* identifier;
    NSString* accessibility_id;
  };
  const Expectation kExpectations[] = {
      {kInit, kActuationHeaderPauseItemIdentifier,
       kActuationHeaderPauseButtonAccessibilityIdentifier},
      {kActing, kActuationHeaderPauseItemIdentifier,
       kActuationHeaderPauseButtonAccessibilityIdentifier},
      {kReflecting, kActuationHeaderPauseItemIdentifier,
       kActuationHeaderPauseButtonAccessibilityIdentifier},
      {kWaitingOnUser, kActuationHeaderPauseItemIdentifier,
       kActuationHeaderPauseButtonAccessibilityIdentifier},
      {kPausedByActor, kActuationHeaderCloseItemIdentifier,
       kActuationHeaderCloseButtonAccessibilityIdentifier},
      {kPausedByUser, kActuationHeaderCloseItemIdentifier,
       kActuationHeaderCloseButtonAccessibilityIdentifier},
      {kCancelled, kActuationHeaderCloseItemIdentifier,
       kActuationHeaderCloseButtonAccessibilityIdentifier},
      {kFinished, kActuationHeaderCloseItemIdentifier,
       kActuationHeaderCloseButtonAccessibilityIdentifier},
      {kFailed, kActuationHeaderCloseItemIdentifier,
       kActuationHeaderCloseButtonAccessibilityIdentifier},
  };
  for (const auto& expectation : kExpectations) {
    SCOPED_TRACE(static_cast<int>(expectation.state));
    ActuationHeaderContentVariants* variants =
        ActuationHeaderContentVariantsForTask(kTaskTitle, expectation.state,
                                              kCurrentStep,
                                              /*task_domain=*/nil);
    for (ActuationWorklogDisplayMode mode :
         {ActuationWorklogDisplayModeMinimized,
          ActuationWorklogDisplayModeCompact,
          ActuationWorklogDisplayModeExpanded}) {
      SCOPED_TRACE(mode);
      ActuationHeaderContent* content = [variants contentForDisplayMode:mode];
      EXPECT_NSEQ(content.primaryItem.identifier, expectation.identifier);
      EXPECT_NSEQ(content.primaryItem.accessibilityIdentifier,
                  expectation.accessibility_id);
    }
  }
}

// Tests that while the task runs, the minimized header shows the task title
// above the current step, and the compact and expanded headers show the task
// title above the task domain (or no subtitle when the domain is nil).
TEST_F(ActuationWorklogViewDataBuildersTest, TestHeaderContentWhileRunning) {
  for (actor::ActorTaskState state : {kInit, kActing, kReflecting}) {
    SCOPED_TRACE(static_cast<int>(state));
    ActuationHeaderContentVariants* variants =
        ActuationHeaderContentVariantsForTask(kTaskTitle, state, kCurrentStep,
                                              kTaskDomain);

    ActuationHeaderContent* minimized =
        [variants contentForDisplayMode:ActuationWorklogDisplayModeMinimized];
    EXPECT_NSEQ(minimized.title, kTaskTitle);
    EXPECT_NSEQ(minimized.subtitle, kCurrentStep);

    for (ActuationWorklogDisplayMode mode :
         {ActuationWorklogDisplayModeCompact,
          ActuationWorklogDisplayModeExpanded}) {
      SCOPED_TRACE(mode);
      ActuationHeaderContent* content = [variants contentForDisplayMode:mode];
      EXPECT_NSEQ(content.title, kTaskTitle);
      EXPECT_NSEQ(content.subtitle, kTaskDomain);
    }

    ActuationHeaderContentVariants* variants_without_domain =
        ActuationHeaderContentVariantsForTask(kTaskTitle, state, kCurrentStep,
                                              /*task_domain=*/nil);
    for (ActuationWorklogDisplayMode mode :
         {ActuationWorklogDisplayModeCompact,
          ActuationWorklogDisplayModeExpanded}) {
      SCOPED_TRACE(mode);
      EXPECT_FALSE(
          [variants_without_domain contentForDisplayMode:mode].subtitle);
    }
  }
}

// Tests that the minimized header shows the status above the task title for
// states with a status, while compact and expanded headers show the task title
// above the task domain.
TEST_F(ActuationWorklogViewDataBuildersTest, TestHeaderContentShowsStatus) {
  const std::pair<actor::ActorTaskState, NSString*> kStatuses[] = {
      {kWaitingOnUser,
       l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_INPUT_NEEDED)},
      {kPausedByActor,
       l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_TAKING_OVER)},
      {kFinished, l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_TASK_DONE)},
      {kCancelled, l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_TASK_STOPPED)},
      {kPausedByUser, @"Task paused"},
      {kFailed, l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_TASK_FAILED)},
  };
  for (const auto& [state, status] : kStatuses) {
    SCOPED_TRACE(static_cast<int>(state));
    ActuationHeaderContentVariants* variants =
        ActuationHeaderContentVariantsForTask(kTaskTitle, state, kCurrentStep,
                                              kTaskDomain);

    ActuationHeaderContent* minimized =
        [variants contentForDisplayMode:ActuationWorklogDisplayModeMinimized];
    EXPECT_NSEQ(minimized.title, status);
    EXPECT_NSEQ(minimized.subtitle, kTaskTitle);

    for (ActuationWorklogDisplayMode mode :
         {ActuationWorklogDisplayModeCompact,
          ActuationWorklogDisplayModeExpanded}) {
      SCOPED_TRACE(mode);
      ActuationHeaderContent* content = [variants contentForDisplayMode:mode];
      EXPECT_NSEQ(content.title, kTaskTitle);
      EXPECT_NSEQ(content.subtitle, kTaskDomain);
    }
  }
}

// Tests that only the minimized header of a task waiting on the user shows the
// button revealing the intervention.
TEST_F(ActuationWorklogViewDataBuildersTest,
       TestViewButtonOnlyInMinimizedWaitingOnUser) {
  ActuationHeaderContentVariants* waiting_variants =
      ActuationHeaderContentVariantsForTask(kTaskTitle, kWaitingOnUser,
                                            kCurrentStep, /*task_domain=*/nil);
  ActuationHeaderContent* minimized = [waiting_variants
      contentForDisplayMode:ActuationWorklogDisplayModeMinimized];
  ASSERT_EQ(minimized.secondaryItems.count, 1u);
  IntelligenceHeaderItem* view_item = minimized.secondaryItems.firstObject;
  EXPECT_NSEQ(view_item.identifier, kActuationHeaderViewItemIdentifier);
  EXPECT_NSEQ(view_item.accessibilityIdentifier,
              kActuationHeaderViewButtonAccessibilityIdentifier);
  EXPECT_EQ(view_item.style, IntelligenceHeaderItemStyle::kCallToAction);
  EXPECT_NSEQ(view_item.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_VIEW_BUTTON));
  for (ActuationWorklogDisplayMode mode :
       {ActuationWorklogDisplayModeCompact,
        ActuationWorklogDisplayModeExpanded}) {
    SCOPED_TRACE(mode);
    EXPECT_EQ(
        [waiting_variants contentForDisplayMode:mode].secondaryItems.count, 0u);
  }

  for (actor::ActorTaskState state :
       {kInit, kActing, kReflecting, kPausedByActor, kPausedByUser, kCancelled,
        kFinished, kFailed}) {
    SCOPED_TRACE(static_cast<int>(state));
    ActuationHeaderContentVariants* variants =
        ActuationHeaderContentVariantsForTask(kTaskTitle, state, kCurrentStep,
                                              /*task_domain=*/nil);
    EXPECT_EQ(
        [variants contentForDisplayMode:ActuationWorklogDisplayModeMinimized]
            .secondaryItems.count,
        0u);
  }
}

// Tests that only the minimized header shows the button triggering the
// intervention action, labeled with its short title, keeping the title and
// subtitle of the task state, and replacing the button revealing the
// intervention.
TEST_F(ActuationWorklogViewDataBuildersTest,
       TestInterventionActionButtonOnlyInMinimized) {
  ActuationInterventionAction* action = [[ActuationInterventionAction alloc]
      initWithIdentifier:InterventionActionIdentifier::kContinue
                   title:@"action_title"
              shortTitle:@"action_short_title"
                    icon:nil];
  for (actor::ActorTaskState state :
       {kPausedByActor, kPausedByUser, kWaitingOnUser}) {
    SCOPED_TRACE(static_cast<int>(state));
    ActuationHeaderContentVariants* variants =
        ActuationHeaderContentVariantsForTask(kTaskTitle, state, kCurrentStep,
                                              /*task_domain=*/nil, action);
    ActuationHeaderContent* minimized =
        [variants contentForDisplayMode:ActuationWorklogDisplayModeMinimized];
    ActuationHeaderContent* minimized_without_action =
        [ActuationHeaderContentVariantsForTask(kTaskTitle, state, kCurrentStep,
                                               /*task_domain=*/nil)
            contentForDisplayMode:ActuationWorklogDisplayModeMinimized];
    EXPECT_NSEQ(minimized.title, minimized_without_action.title);
    EXPECT_NSEQ(minimized.subtitle, minimized_without_action.subtitle);
    EXPECT_NSEQ(minimized.primaryItem.identifier,
                minimized_without_action.primaryItem.identifier);
    EXPECT_EQ(minimized.interventionAction, action);
    ASSERT_EQ(minimized.secondaryItems.count, 1u);
    IntelligenceHeaderItem* action_item = minimized.secondaryItems.firstObject;
    EXPECT_NSEQ(action_item.identifier,
                kActuationHeaderInterventionActionItemIdentifier);
    EXPECT_NSEQ(
        action_item.accessibilityIdentifier,
        kActuationHeaderInterventionActionButtonAccessibilityIdentifier);
    EXPECT_EQ(action_item.style, IntelligenceHeaderItemStyle::kCallToAction);
    EXPECT_NSEQ(action_item.title, @"action_short_title");
    for (ActuationWorklogDisplayMode mode :
         {ActuationWorklogDisplayModeCompact,
          ActuationWorklogDisplayModeExpanded}) {
      SCOPED_TRACE(mode);
      ActuationHeaderContent* content = [variants contentForDisplayMode:mode];
      EXPECT_EQ(content.secondaryItems.count, 0u);
      EXPECT_FALSE(content.interventionAction);
    }
  }

  // Without an intervention action, e.g. before the user takes over.
  EXPECT_FALSE([ActuationHeaderContentVariantsForTask(
                    kTaskTitle, kPausedByActor, kCurrentStep,
                    /*task_domain=*/nil)
                   contentForDisplayMode:ActuationWorklogDisplayModeMinimized]
                   .interventionAction);

  // Without a short title, the button is labeled with the action's title.
  ActuationInterventionAction* action_without_short_title =
      [[ActuationInterventionAction alloc]
          initWithIdentifier:InterventionActionIdentifier::kContinue
                       title:@"action_title"];
  ActuationHeaderContent* minimized_without_short_title =
      [ActuationHeaderContentVariantsForTask(kTaskTitle, kPausedByActor,
                                             kCurrentStep, /*task_domain=*/nil,
                                             action_without_short_title)
          contentForDisplayMode:ActuationWorklogDisplayModeMinimized];
  EXPECT_NSEQ(minimized_without_short_title.secondaryItems.firstObject.title,
              @"action_title");
}

// Tests that the clarification item shows the title above the question.
TEST_F(ActuationWorklogViewDataBuildersTest, TestItemForClarification) {
  ActuationWorklogItem* item =
      ActuationWorklogItemForClarification(@"Help needed", @"Which size?");

  EXPECT_EQ(item.style, ActuationWorklogItemStyle::kLabeledFreeform);
  EXPECT_NSEQ(item.title, @"Help needed");
  EXPECT_NSEQ(item.subtitle, @"Which size?");
  EXPECT_TRUE(item.icon);
}

// Tests that the user response item quotes the response.
TEST_F(ActuationWorklogViewDataBuildersTest, TestItemForUserResponse) {
  ActuationWorklogItem* item = ActuationWorklogItemForUserResponse(@"Allow");

  EXPECT_NSEQ(item.title, l10n_util::GetNSString(
                              IDS_IOS_ACTOR_WORKLOG_USER_RESPONDED_TITLE));
  EXPECT_NSEQ(
      item.subtitle,
      l10n_util::GetNSStringF(IDS_IOS_ACTOR_WORKLOG_USER_RESPONSE, u"Allow"));
  EXPECT_TRUE(item.icon);
}

// Tests the content of the task continues item.
TEST_F(ActuationWorklogViewDataBuildersTest, TestItemForTaskContinues) {
  ActuationWorklogItem* item = ActuationWorklogItemForTaskContinues();

  EXPECT_NSEQ(item.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_CONTINUES));
  EXPECT_FALSE(item.subtitle);
  EXPECT_TRUE(item.icon);
}

// Tests the content of the task paused item.
TEST_F(ActuationWorklogViewDataBuildersTest, TestItemForTaskPaused) {
  ActuationWorklogItem* item = ActuationWorklogItemForTaskPaused();

  EXPECT_EQ(item.style, ActuationWorklogItemStyle::kLabeled);
  EXPECT_NSEQ(item.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_PAUSED));
  EXPECT_FALSE(item.subtitle);
  EXPECT_TRUE(item.icon);
}

// Tests the content of the task ended item.
TEST_F(ActuationWorklogViewDataBuildersTest, TestItemForTaskEnded) {
  ActuationWorklogItem* item = ActuationWorklogItemForTaskEnded();

  EXPECT_NSEQ(item.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));
  EXPECT_FALSE(item.subtitle);
  EXPECT_TRUE(item.icon);
}

// Tests the content of the task done item.
TEST_F(ActuationWorklogViewDataBuildersTest, TestItemForTaskDone) {
  ActuationWorklogItem* item = ActuationWorklogItemForTaskDone();

  EXPECT_NSEQ(item.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_DONE));
  EXPECT_FALSE(item.subtitle);
  EXPECT_TRUE(item.icon);
}

// Tests that the task failed item shows the provider's explanation below its
// title.
TEST_F(ActuationWorklogViewDataBuildersTest, TestItemForTaskFailed) {
  ActuationWorklogItem* item = ActuationWorklogItemForTaskFailed(@"Try later");

  EXPECT_NSEQ(item.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_FAILED_TITLE));
  EXPECT_NSEQ(item.subtitle, @"Try later");
  EXPECT_TRUE(item.icon);
}

}  // namespace
