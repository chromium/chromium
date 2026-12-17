// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_coordinator.h"

#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "components/sync/test/mock_sync_service.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_auto_browse_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_mediator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_suggestions_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_auto_browse_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_settings_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_suggestions_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/utils/gemini_settings_metrics.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class GeminiSettingsCoordinatorTest : public PlatformTest {
 protected:
  GeminiSettingsCoordinatorTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<syncer::MockSyncService>));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    browser_ = std::make_unique<TestBrowser>(profile_);
    scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:scene_handler_
                     forProtocol:@protocol(SceneCommands)];
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::WebTaskEnvironment task_environment_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  std::unique_ptr<TestBrowser> browser_;
  id scene_handler_ = nil;
};

// Tests that settingsViewControllerDidRequestDismissal: calls
// closeSettings on SettingsNavigationController.
TEST_F(GeminiSettingsCoordinatorTest,
       SettingsViewControllerDidRequestDismissal) {
  id base_navigation_controller =
      OCMPartialMock([[SettingsNavigationController alloc] init]);

  GeminiSettingsCoordinator* coordinator = [[GeminiSettingsCoordinator alloc]
      initWithBaseNavigationController:base_navigation_controller
                               browser:browser_.get()];

  OCMExpect([base_navigation_controller closeSettings]);

  id<GeminiSettingsDismissalDelegate> dismissalDelegate =
      static_cast<id<GeminiSettingsDismissalDelegate>>(coordinator);
  [dismissalDelegate settingsViewControllerDidRequestDismissal:nil];

  EXPECT_OCMOCK_VERIFY(base_navigation_controller);
}

// Tests that openSyncSettings does not push sync settings when user is signed
// out, and records the sync settings tapped user action.
TEST_F(GeminiSettingsCoordinatorTest, OpenSyncSettingsSignedOut) {
  base::UserActionTester user_action_tester;
  id base_navigation_controller =
      OCMPartialMock([[SettingsNavigationController alloc] init]);

  GeminiSuggestionsCoordinator* coordinator = [[GeminiSuggestionsCoordinator
      alloc]
      initWithBaseNavigationController:base_navigation_controller
                               browser:browser_.get()
                            entryPoint:IOSGeminiSuggestionsSettingsEntryPoint::
                                           kGeminiSettings];

  OCMReject([base_navigation_controller pushViewController:[OCMArg any]
                                                  animated:YES]);

  id<GeminiSettingsMediatorDelegate> mediatorDelegate =
      static_cast<id<GeminiSettingsMediatorDelegate>>(coordinator);
  [mediatorDelegate openSyncSettings];

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiSuggestionsSettingsSyncSettingsTapped"));
  EXPECT_OCMOCK_VERIFY(base_navigation_controller);
}

// Tests that starting `GeminiSuggestionsCoordinator` pushes
// `GeminiSuggestionsViewController` and records the opened metrics with its
// entry point.
TEST_F(GeminiSettingsCoordinatorTest, StartSuggestionsCoordinator) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  id base_navigation_controller =
      OCMPartialMock([[SettingsNavigationController alloc] init]);

  GeminiSuggestionsCoordinator* coordinator = [[GeminiSuggestionsCoordinator
      alloc]
      initWithBaseNavigationController:base_navigation_controller
                               browser:browser_.get()
                            entryPoint:IOSGeminiSuggestionsSettingsEntryPoint::
                                           kContextualCueSheet];

  OCMExpect([base_navigation_controller
      pushViewController:[OCMArg isKindOfClass:[GeminiSuggestionsViewController
                                                   class]]
                animated:YES]);

  [coordinator start];

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiSuggestionsSettingsOpened"));
  histogram_tester.ExpectUniqueSample(
      kGeminiSuggestionsSettingsOpenedHistogram,
      IOSGeminiSuggestionsSettingsEntryPoint::kContextualCueSheet, 1);
  EXPECT_OCMOCK_VERIFY(base_navigation_controller);
  [coordinator stop];
}

// Tests that selecting the suggestions row in `GeminiSettingsViewController`
// starts `GeminiSuggestionsCoordinator`, pushes
// `GeminiSuggestionsViewController`, and records the Gemini settings entry
// point metric.
TEST_F(GeminiSettingsCoordinatorTest,
       DidSelectSuggestionsStartsSuggestionsCoordinator) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  id base_navigation_controller =
      OCMPartialMock([[SettingsNavigationController alloc] init]);

  GeminiSettingsCoordinator* coordinator = [[GeminiSettingsCoordinator alloc]
      initWithBaseNavigationController:base_navigation_controller
                               browser:browser_.get()];

  __block GeminiSettingsViewController* settings_view_controller = nil;
  OCMExpect([base_navigation_controller
      pushViewController:[OCMArg checkWithBlock:^BOOL(id view_controller) {
        if ([view_controller
                isKindOfClass:[GeminiSettingsViewController class]]) {
          settings_view_controller = view_controller;
          return YES;
        }
        return NO;
      }]
                animated:YES]);
  [coordinator start];

  OCMExpect([base_navigation_controller
      pushViewController:[OCMArg isKindOfClass:[GeminiSuggestionsViewController
                                                   class]]
                animated:YES]);
  id<GeminiSettingsViewControllerPresentationDelegate> presentationDelegate =
      static_cast<id<GeminiSettingsViewControllerPresentationDelegate>>(
          coordinator);
  [presentationDelegate geminiSettingsViewControllerDidSelectSuggestions:
                            settings_view_controller];

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiSuggestionsSettingsOpened"));
  histogram_tester.ExpectUniqueSample(
      kGeminiSuggestionsSettingsOpenedHistogram,
      IOSGeminiSuggestionsSettingsEntryPoint::kGeminiSettings, 1);
  EXPECT_OCMOCK_VERIFY(base_navigation_controller);
  [coordinator stop];
}

// Tests that starting `GeminiAutoBrowseCoordinator` pushes
// `GeminiAutoBrowseViewController` and records the opened metrics with its
// entry point.
TEST_F(GeminiSettingsCoordinatorTest, StartAutoBrowseCoordinator) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  id base_navigation_controller =
      OCMPartialMock([[SettingsNavigationController alloc] init]);

  GeminiAutoBrowseCoordinator* coordinator = [[GeminiAutoBrowseCoordinator
      alloc]
      initWithBaseNavigationController:base_navigation_controller
                               browser:browser_.get()
                            entryPoint:IOSGeminiAutoBrowseSettingsEntryPoint::
                                           kGeminiSettings];

  OCMExpect([base_navigation_controller
      pushViewController:[OCMArg isKindOfClass:[GeminiAutoBrowseViewController
                                                   class]]
                animated:YES]);

  [coordinator start];

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiAutoBrowseSettingsOpened"));
  histogram_tester.ExpectUniqueSample(
      kGeminiAutoBrowseSettingsOpenedHistogram,
      IOSGeminiAutoBrowseSettingsEntryPoint::kGeminiSettings, 1);
  EXPECT_OCMOCK_VERIFY(base_navigation_controller);
  [coordinator stop];
}

// Tests that selecting the Auto Browse row in `GeminiSettingsViewController`
// starts `GeminiAutoBrowseCoordinator`, records the Gemini settings entry point
// metric, ignores duplicate selections while active, and tears down the child
// coordinator when its view controller is removed.
TEST_F(GeminiSettingsCoordinatorTest,
       DidSelectAutoBrowseStartsAutoBrowseCoordinator) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  id base_navigation_controller =
      OCMPartialMock([[SettingsNavigationController alloc] init]);

  GeminiSettingsCoordinator* coordinator = [[GeminiSettingsCoordinator alloc]
      initWithBaseNavigationController:base_navigation_controller
                               browser:browser_.get()];

  __block GeminiSettingsViewController* settings_view_controller = nil;
  OCMExpect([base_navigation_controller
      pushViewController:[OCMArg checkWithBlock:^BOOL(id view_controller) {
        if ([view_controller
                isKindOfClass:[GeminiSettingsViewController class]]) {
          settings_view_controller = view_controller;
          return YES;
        }
        return NO;
      }]
                animated:YES]);
  [coordinator start];

  __block GeminiAutoBrowseViewController* auto_browse_view_controller = nil;
  __block int auto_browse_push_count = 0;
  OCMStub([base_navigation_controller
      pushViewController:[OCMArg checkWithBlock:^BOOL(id view_controller) {
        if ([view_controller
                isKindOfClass:[GeminiAutoBrowseViewController class]]) {
          auto_browse_view_controller = view_controller;
          ++auto_browse_push_count;
          return YES;
        }
        return NO;
      }]
                animated:YES]);
  id<GeminiSettingsViewControllerPresentationDelegate> presentation_delegate =
      static_cast<id<GeminiSettingsViewControllerPresentationDelegate>>(
          coordinator);
  [presentation_delegate
      geminiSettingsViewControllerDidSelectAutoBrowse:settings_view_controller];
  ASSERT_TRUE(auto_browse_view_controller);
  EXPECT_EQ(1, auto_browse_push_count);

  // Rapid duplicate selection while active should not push a second controller.
  [presentation_delegate
      geminiSettingsViewControllerDidSelectAutoBrowse:settings_view_controller];
  EXPECT_EQ(1, auto_browse_push_count);

  // Removing the Auto Browse view controller notifies its delegate and tears
  // down the child coordinator, allowing subsequent selection to push again.
  [auto_browse_view_controller didMoveToParentViewController:nil];

  [presentation_delegate
      geminiSettingsViewControllerDidSelectAutoBrowse:settings_view_controller];
  EXPECT_EQ(2, auto_browse_push_count);

  EXPECT_EQ(2, user_action_tester.GetActionCount(
                   "MobileGeminiAutoBrowseSettingsOpened"));
  histogram_tester.ExpectUniqueSample(
      kGeminiAutoBrowseSettingsOpenedHistogram,
      IOSGeminiAutoBrowseSettingsEntryPoint::kGeminiSettings, 2);
  EXPECT_OCMOCK_VERIFY(base_navigation_controller);
  [coordinator stop];
}
