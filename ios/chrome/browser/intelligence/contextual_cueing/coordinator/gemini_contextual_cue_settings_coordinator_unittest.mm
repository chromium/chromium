// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/contextual_cueing/coordinator/gemini_contextual_cue_settings_coordinator.h"

#import <memory>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/contextual_cueing/contextual_cueing_enums.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/optimization_guide/proto/features/contextual_cueing.pb.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_tab_helper.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/ui/gemini_contextual_cue_settings_mutator.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/ui/gemini_contextual_cue_settings_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Creates a `testing::NiceMock<feature_engagement::test::MockTracker>` that
// stubs `ShouldTriggerHelpUI` to return `true` for
// `kIPHiOSGeminiContextualCueChip`.
std::unique_ptr<KeyedService> CreateTestTracker(ProfileIOS& profile) {
  auto tracker = std::make_unique<
      testing::NiceMock<feature_engagement::test::MockTracker>>();
  ON_CALL(*tracker, ShouldTriggerHelpUI(testing::Ref(
                        feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillByDefault(testing::Return(true));
  return tracker;
}

}  // namespace

class GeminiContextualCueSettingsCoordinatorTest : public PlatformTest {
 protected:
  GeminiContextualCueSettingsCoordinatorTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(feature_engagement::TrackerFactory::GetInstance(),
                              base::BindOnce(&CreateTestTracker));
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    gemini_handler_ = OCMStrictProtocolMock(@protocol(GeminiCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:gemini_handler_
                     forProtocol:@protocol(GeminiCommands)];

    settings_handler_ = OCMStrictProtocolMock(@protocol(SettingsCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:settings_handler_
                     forProtocol:@protocol(SettingsCommands)];

    base_view_controller_ = OCMPartialMock([[UIViewController alloc] init]);
    coordinator_ = [[GeminiContextualCueSettingsCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()];
  }

  ~GeminiContextualCueSettingsCoordinatorTest() override {
    [coordinator_ stop];
  }

  // Starts `coordinator_` and returns the presented
  // `GeminiContextualCueSettingsViewController`.
  GeminiContextualCueSettingsViewController* StartAndGetViewController() {
    __block UINavigationController* presented_nav = nil;
    OCMExpect([base_view_controller_
        presentViewController:[OCMArg checkWithBlock:^BOOL(id vc) {
          presented_nav = base::apple::ObjCCast<UINavigationController>(vc);
          return presented_nav != nil;
        }]
                     animated:YES
                   completion:nil]);
    [coordinator_ start];
    return base::apple::ObjCCast<GeminiContextualCueSettingsViewController>(
        presented_nav.topViewController);
  }

  // Attaches an active `FakeWebState` whose contextual cue presentation ended
  // by the user opening the settings sheet from it.
  contextual_cueing::ContextualCueingTabHelper* AttachActiveCueTabHelper() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    contextual_cueing::ContextualCueingTabHelper::CreateForWebState(
        web_state.get());
    auto* tab_helper =
        contextual_cueing::ContextualCueingTabHelper::FromWebState(
            web_state.get());
    optimization_guide::proto::ContextualCue cue;
    cue.mutable_gemini_in_chrome_surface()->set_prompt("Summarize this page");
    tab_helper->SetContextualCueForTesting(std::move(cue));
    EXPECT_TRUE(tab_helper->BeginCuePresentation());
    tab_helper->RecordCueSettingsSheetOpened();
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return tab_helper;
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  id gemini_handler_ = nil;
  id settings_handler_ = nil;
  id base_view_controller_ = nil;
  GeminiContextualCueSettingsCoordinator* coordinator_ = nil;
};

// Tests that tapping Done dispatches `hideGeminiContextualCueSettingsModal`
// and records a dismissal for the cue the sheet was opened from.
TEST_F(GeminiContextualCueSettingsCoordinatorTest,
       TapDoneHidesContextualCueSettingsModal) {
  base::HistogramTester histogram_tester;
  AttachActiveCueTabHelper();

  GeminiContextualCueSettingsViewController* view_controller =
      StartAndGetViewController();
  ASSERT_TRUE(view_controller);

  OCMExpect([gemini_handler_ hideGeminiContextualCueSettingsModal]);

  [view_controller.presentationDelegate
      geminiContextualCueSettingsViewControllerDidTapDone:view_controller];

  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueDismissed, 1);
  EXPECT_OCMOCK_VERIFY(gemini_handler_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_);
}

// Tests that swiping down the settings sheet dispatches
// `hideGeminiContextualCueSettingsModal` and records a dismissal for the cue
// the sheet was opened from.
TEST_F(GeminiContextualCueSettingsCoordinatorTest,
       SwipeDownHidesContextualCueSettingsModal) {
  base::HistogramTester histogram_tester;
  AttachActiveCueTabHelper();

  ASSERT_TRUE(StartAndGetViewController());

  OCMExpect([gemini_handler_ hideGeminiContextualCueSettingsModal]);

  id<UIAdaptivePresentationControllerDelegate> presentation_delegate =
      static_cast<id<UIAdaptivePresentationControllerDelegate>>(coordinator_);
  UIPresentationController* mock_presentation_controller =
      OCMClassMock([UIPresentationController class]);
  [presentation_delegate
      presentationControllerDidDismiss:mock_presentation_controller];

  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueDismissed, 1);
  EXPECT_OCMOCK_VERIFY(gemini_handler_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_);
}

// Tests that selecting "Manage Gemini suggestions" via the mutator hides the
// modal, dispatches `showGeminiContextualCueSettings`, and records the cue
// interaction.
TEST_F(GeminiContextualCueSettingsCoordinatorTest,
       DidTapManageSuggestionsShowsGeminiSuggestionsSettings) {
  base::HistogramTester histogram_tester;
  AttachActiveCueTabHelper();

  GeminiContextualCueSettingsViewController* view_controller =
      StartAndGetViewController();
  ASSERT_TRUE(view_controller);
  ASSERT_TRUE(view_controller.mutator);

  OCMExpect([gemini_handler_ hideGeminiContextualCueSettingsModal]);
  OCMExpect([settings_handler_ showGeminiContextualCueSettings]);

  [view_controller.mutator didTapManageSuggestions];

  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueSuggestionsSettings,
      1);
  EXPECT_OCMOCK_VERIFY(gemini_handler_);
  EXPECT_OCMOCK_VERIFY(settings_handler_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_);
}

// Tests that selecting "Edit prompt" via the mutator hides the modal, starts
// the Gemini entry flow with `ContextualCueEditPrompt` and
// `shouldAutoSubmit = NO`, and records the cue interaction.
TEST_F(GeminiContextualCueSettingsCoordinatorTest,
       DidTapEditPromptStartsGeminiEntryFlow) {
  base::HistogramTester histogram_tester;
  AttachActiveCueTabHelper();

  GeminiContextualCueSettingsViewController* view_controller =
      StartAndGetViewController();
  ASSERT_TRUE(view_controller);
  ASSERT_TRUE(view_controller.mutator);

  OCMExpect([gemini_handler_ hideGeminiContextualCueSettingsModal]);
  OCMExpect([gemini_handler_
      startGeminiEntryFlowWithStartupState:[OCMArg checkWithBlock:^BOOL(
                                                       GeminiStartupState*
                                                           state) {
        return state.entryPoint ==
                   gemini::EntryPoint::ContextualCueEditPrompt &&
               !state.shouldAutoSubmit;
      }]
                        baseViewController:nil
                  showSnackbarOnCompletion:YES
                                completion:nil]);

  [view_controller.mutator didTapEditPrompt];

  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueEditPrompt, 1);
  EXPECT_OCMOCK_VERIFY(gemini_handler_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_);
}

// Tests that dismissing the settings sheet when it was not opened from a
// contextual cue presentation hides the sheet without logging a cue
// interaction.
TEST_F(GeminiContextualCueSettingsCoordinatorTest,
       TapDoneWithoutActiveCueRecordsNoCueInteraction) {
  base::HistogramTester histogram_tester;

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  contextual_cueing::ContextualCueingTabHelper::CreateForWebState(
      web_state.get());
  auto* tab_helper = contextual_cueing::ContextualCueingTabHelper::FromWebState(
      web_state.get());
  ASSERT_FALSE(tab_helper->HasActiveCuePresentationForTesting());
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  GeminiContextualCueSettingsViewController* view_controller =
      StartAndGetViewController();
  ASSERT_TRUE(view_controller);

  OCMExpect([gemini_handler_ hideGeminiContextualCueSettingsModal]);

  [view_controller.presentationDelegate
      geminiContextualCueSettingsViewControllerDidTapDone:view_controller];

  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);
  EXPECT_OCMOCK_VERIFY(gemini_handler_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_);
}

// Tests that stopping the coordinator before the user acted on the sheet (e.g.
// on scene shutdown) records no cue interaction, including for a sheet outcome
// reported later.
TEST_F(GeminiContextualCueSettingsCoordinatorTest,
       StopWithoutActionRecordsNoCueInteraction) {
  base::HistogramTester histogram_tester;
  auto* tab_helper = AttachActiveCueTabHelper();

  ASSERT_TRUE(StartAndGetViewController());
  [coordinator_ stop];
  tab_helper->RecordCueSettingsSheetDismissed();

  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);
  EXPECT_OCMOCK_VERIFY(base_view_controller_);
}

// Tests that only the first sheet action or dismissal is handled, ignoring
// rapid repeated taps or dismissals during sheet teardown.
TEST_F(GeminiContextualCueSettingsCoordinatorTest,
       RepeatedActionsAndDismissalAreIgnoredAfterFirstAction) {
  base::HistogramTester histogram_tester;
  AttachActiveCueTabHelper();

  GeminiContextualCueSettingsViewController* view_controller =
      StartAndGetViewController();
  ASSERT_TRUE(view_controller);

  OCMExpect([gemini_handler_ hideGeminiContextualCueSettingsModal]);
  OCMExpect([gemini_handler_ startGeminiEntryFlowWithStartupState:[OCMArg any]
                                               baseViewController:nil
                                         showSnackbarOnCompletion:YES
                                                       completion:nil]);

  [view_controller.mutator didTapEditPrompt];
  [view_controller.mutator didTapEditPrompt];
  [view_controller.mutator didTapManageSuggestions];
  [view_controller.presentationDelegate
      geminiContextualCueSettingsViewControllerDidTapDone:view_controller];

  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueEditPrompt, 1);
  EXPECT_OCMOCK_VERIFY(gemini_handler_);
  EXPECT_OCMOCK_VERIFY(settings_handler_);
  EXPECT_OCMOCK_VERIFY(base_view_controller_);
}
