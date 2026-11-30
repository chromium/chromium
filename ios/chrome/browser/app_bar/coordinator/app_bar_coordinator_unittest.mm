// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_bar/coordinator/app_bar_coordinator.h"

#import <memory>

#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/open_from_clipboard/fake_clipboard_recent_content.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "ios/chrome/browser/app_bar/coordinator/app_bar_mediator.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_container_view_controller.h"
#import "ios/chrome/browser/browsing_data/model/browsing_data_remover_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/test/test_fullscreen_controller.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/qr_scanner_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_grid_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_groups_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/mock_sync_service_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_paging.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

// Window subclass that tracks `safeAreaInsets` calls and returns configurable
// insets for testing.
@interface AppBarCoordinatorTestSafeAreaWindow : UIWindow
@property(nonatomic, assign) UIEdgeInsets fakeSafeAreaInsets;
@property(nonatomic, assign) int safeAreaInsetsCallCount;
@end

@implementation AppBarCoordinatorTestSafeAreaWindow
- (UIEdgeInsets)safeAreaInsets {
  self.safeAreaInsetsCallCount++;
  return self.fakeSafeAreaInsets;
}
@end

// View subclass that returns configurable `safeAreaInsets` for testing.
@interface AppBarCoordinatorTestSafeAreaView : UIView
@property(nonatomic, assign) UIEdgeInsets fakeSafeAreaInsets;
@end

@implementation AppBarCoordinatorTestSafeAreaView
- (UIEdgeInsets)safeAreaInsets {
  return self.fakeSafeAreaInsets;
}
@end

class AppBarCoordinatorTest : public PlatformTest {
 protected:
  AppBarCoordinatorTest() {
    scoped_feature_list_.InitAndEnableFeature(kChromeNextIa);
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateMockSyncService));
    regular_profile_ = std::move(builder).Build();
    incognito_profile_ = TestProfileIOS::Builder().Build();
    scene_state_ = [[SceneState alloc] init];
    regular_browser_ =
        std::make_unique<TestBrowser>(regular_profile_.get(), scene_state_);
    incognito_browser_ =
        std::make_unique<TestBrowser>(incognito_profile_.get(), scene_state_);

    TestFullscreenController::CreateForBrowser(regular_browser_.get());
    TestFullscreenController::CreateForBrowser(incognito_browser_.get());
    FullscreenBrowserAgent::CreateForBrowser(regular_browser_.get());
    FullscreenBrowserAgent::CreateForBrowser(incognito_browser_.get());
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(regular_browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(regular_browser_.get());

    coordinator_ = [[AppBarCoordinator alloc]
        initWithRegularBrowser:regular_browser_.get()
              incognitoBrowser:incognito_browser_.get()];

    ClipboardRecentContent::SetInstance(
        std::make_unique<FakeClipboardRecentContent>());

    scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:scene_handler_
                     forProtocol:@protocol(SceneCommands)];
    [incognito_browser_->GetCommandDispatcher()
        startDispatchingToTarget:scene_handler_
                     forProtocol:@protocol(SceneCommands)];

    tab_grid_handler_ = OCMProtocolMock(@protocol(TabGridCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:tab_grid_handler_
                     forProtocol:@protocol(TabGridCommands)];

    tab_group_handler_ = OCMProtocolMock(@protocol(TabGroupsCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:tab_group_handler_
                     forProtocol:@protocol(TabGroupsCommands)];
    [incognito_browser_->GetCommandDispatcher()
        startDispatchingToTarget:tab_group_handler_
                     forProtocol:@protocol(TabGroupsCommands)];

    gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:gemini_handler_
                     forProtocol:@protocol(GeminiCommands)];

    settings_handler_ = OCMProtocolMock(@protocol(SettingsCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:settings_handler_
                     forProtocol:@protocol(SettingsCommands)];

    browser_coordinator_handler_ =
        OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:browser_coordinator_handler_
                     forProtocol:@protocol(BrowserCoordinatorCommands)];
    [incognito_browser_->GetCommandDispatcher()
        startDispatchingToTarget:browser_coordinator_handler_
                     forProtocol:@protocol(BrowserCoordinatorCommands)];

    qr_scanner_handler_ = OCMProtocolMock(@protocol(QRScannerCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:qr_scanner_handler_
                     forProtocol:@protocol(QRScannerCommands)];
    [incognito_browser_->GetCommandDispatcher()
        startDispatchingToTarget:qr_scanner_handler_
                     forProtocol:@protocol(QRScannerCommands)];

    lens_handler_ = OCMProtocolMock(@protocol(LensOverlayCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:lens_handler_
                     forProtocol:@protocol(LensOverlayCommands)];
    [incognito_browser_->GetCommandDispatcher()
        startDispatchingToTarget:lens_handler_
                     forProtocol:@protocol(LensOverlayCommands)];

    fullscreen_handler_ = OCMProtocolMock(@protocol(FullscreenCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:fullscreen_handler_
                     forProtocol:@protocol(FullscreenCommands)];
    [incognito_browser_->GetCommandDispatcher()
        startDispatchingToTarget:fullscreen_handler_
                     forProtocol:@protocol(FullscreenCommands)];

    snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));
    [incognito_browser_->GetCommandDispatcher()
        startDispatchingToTarget:snackbar_handler_
                     forProtocol:@protocol(SnackbarCommands)];

    actor_overlay_handler_ = OCMProtocolMock(@protocol(ActorOverlayCommands));
    [regular_browser_->GetCommandDispatcher()
        startDispatchingToTarget:actor_overlay_handler_
                     forProtocol:@protocol(ActorOverlayCommands)];
  }

  ~AppBarCoordinatorTest() override { [coordinator_ stop]; }

  base::test::ScopedFeatureList scoped_feature_list_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> regular_profile_;
  std::unique_ptr<TestProfileIOS> incognito_profile_;
  SceneState* scene_state_;
  std::unique_ptr<TestBrowser> regular_browser_;
  std::unique_ptr<TestBrowser> incognito_browser_;
  AppBarCoordinator* coordinator_;
  id scene_handler_;
  id tab_grid_handler_;
  id tab_group_handler_;
  id gemini_handler_;
  id settings_handler_;
  id browser_coordinator_handler_;
  id qr_scanner_handler_;
  id lens_handler_;
  id fullscreen_handler_;
  id snackbar_handler_;
  id actor_overlay_handler_;
};

// Tests that the coordinator creates a view controller when started.
TEST_F(AppBarCoordinatorTest, TestStart) {
  [coordinator_ start];
  EXPECT_TRUE(coordinator_.viewController);
  EXPECT_TRUE([coordinator_.viewController
      isKindOfClass:[AppBarContainerViewController class]]);
}

// Tests that tapping the assistant button in incognito tab shows a snackbar and
// switches to regular tab grid mode when the snackbar action is triggered.
TEST_F(AppBarCoordinatorTest, TestAssistantButtonTappedInIncognitoTab) {
  [coordinator_ start];

  scene_state_.tabGridState.tabGridVisible = NO;

  __block void (^capturedMessageAction)();
  OCMExpect([snackbar_handler_
      showSnackbarWithMessage:
          l10n_util::GetNSString(IDS_IOS_APP_BAR_GEMINI_NOT_AVAILABLE_INCOGNITO)
                   buttonText:l10n_util::GetNSString(
                                  IDS_IOS_APP_BAR_SWITCH_MODES)
                messageAction:[OCMArg checkWithBlock:^BOOL(void (^action)()) {
                  capturedMessageAction = [action copy];
                  return YES;
                }]
             completionAction:[OCMArg any]]);

  base::UserActionTester user_action_tester;
  [(id<AppBarMediatorDelegate>)
          coordinator_ appBarMediatorDidTapAssistantInIncognito];

  EXPECT_OCMOCK_VERIFY(snackbar_handler_);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "MobileToolbarAssistantIncognitoTapped"),
            1);

  OCMExpect([scene_handler_ displayTabGridInMode:TabGridOpeningMode::kRegular]);
  ASSERT_TRUE(capturedMessageAction != nil);
  capturedMessageAction();
  EXPECT_OCMOCK_VERIFY(scene_handler_);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "MobileToolbarAssistantIncognitoSwitchModesTapped"),
            1);
}

// Tests that tapping the assistant button in incognito tab grid shows a
// snackbar and switches to the regular tabs page when the snackbar action is
// triggered.
TEST_F(AppBarCoordinatorTest, TestAssistantButtonTappedInIncognitoTabGrid) {
  [coordinator_ start];

  scene_state_.tabGridState.tabGridVisible = YES;

  __block void (^capturedMessageAction)();
  OCMExpect([snackbar_handler_
      showSnackbarWithMessage:
          l10n_util::GetNSString(IDS_IOS_APP_BAR_GEMINI_NOT_AVAILABLE_INCOGNITO)
                   buttonText:l10n_util::GetNSString(
                                  IDS_IOS_APP_BAR_SWITCH_MODES)
                messageAction:[OCMArg checkWithBlock:^BOOL(void (^action)()) {
                  capturedMessageAction = [action copy];
                  return YES;
                }]
             completionAction:[OCMArg any]]);

  base::UserActionTester user_action_tester;
  [(id<AppBarMediatorDelegate>)
          coordinator_ appBarMediatorDidTapAssistantInIncognito];

  EXPECT_OCMOCK_VERIFY(snackbar_handler_);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "MobileToolbarAssistantIncognitoTapped"),
            1);

  OCMExpect([tab_grid_handler_ showPage:TabGridPageRegularTabs animated:YES]);
  ASSERT_TRUE(capturedMessageAction != nil);
  capturedMessageAction();
  EXPECT_OCMOCK_VERIFY(tab_grid_handler_);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "MobileToolbarAssistantIncognitoSwitchModesTapped"),
            1);
}

// Tests that `AppBarContainerViewController` reports only the App Bar height
// above the bottom safe area inset to `FullscreenBrowserAgent` in portrait.
TEST_F(AppBarCoordinatorTest,
       TestObscuredInsetRangeExcludesSafeAreaInPortrait) {
  static constexpr CGFloat kSafeAreaTop = 59.0;
  static constexpr CGFloat kSafeAreaBottom = 34.0;

  [scene_state_.layoutState
      setAppBarPosition:AppBarPosition::kBottom
                passKey:layout_state::LayoutStateTestPassKeyFactory::
                            CreateSceneKey()];

  [coordinator_ start];
  ASSERT_TRUE(coordinator_.viewController);

  AppBarCoordinatorTestSafeAreaWindow* window =
      [[AppBarCoordinatorTestSafeAreaWindow alloc]
          initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  // Use a distinct window inset so a fallback to `window.safeAreaInsets` fails.
  window.fakeSafeAreaInsets = UIEdgeInsetsMake(kSafeAreaTop, 0.0, 10.0, 0.0);
  UIViewController* root_view_controller = [[UIViewController alloc] init];
  AppBarCoordinatorTestSafeAreaView* root_view =
      [[AppBarCoordinatorTestSafeAreaView alloc] init];
  root_view.fakeSafeAreaInsets =
      UIEdgeInsetsMake(kSafeAreaTop, 0.0, kSafeAreaBottom, 0.0);
  root_view_controller.view = root_view;
  window.rootViewController = root_view_controller;
  [window addSubview:root_view];
  [root_view addSubview:coordinator_.viewController.view];
  ASSERT_EQ(coordinator_.viewController.view.window, window);

  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(regular_browser_.get());
  ASSERT_TRUE(fullscreen_agent);
  window.safeAreaInsetsCallCount = 0;
  fullscreen_agent->InvalidateInsetRange();

  CGFloat expected_max_inset = AppBarHeightPortrait() - kSafeAreaBottom;
  EXPECT_EQ(window.safeAreaInsetsCallCount, 0);
  EXPECT_EQ(fullscreen_agent->min_insets().bottom, 0.0);
  EXPECT_EQ(fullscreen_agent->max_insets().bottom, expected_max_inset);
  EXPECT_EQ(fullscreen_agent->insets().bottom, expected_max_inset);
  EXPECT_LE(fullscreen_agent->min_insets().bottom,
            fullscreen_agent->max_insets().bottom);
}
