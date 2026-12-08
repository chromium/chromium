// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/lens_overlay/coordinator/lens_overlay_coordinator.h"

#import <vector>

#import "base/apple/foundation_util.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/lens/lens_overlay_permission_utils.h"
#import "components/sync/test/test_sync_service.h"
#import "components/variations/scoped_variations_ids_provider.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/autocomplete/model/autocomplete_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_tab_helper.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_consent_view_controller.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_container_view_controller.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_focus_browser_agent.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/lens_overlay_state_notifier.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/qr_scanner_commands.h"
#import "ios/chrome/browser/shared/public/commands/quick_delete_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/toolbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/snapshots/model/fake_snapshot_generator_delegate.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/fullscreen/toolbars_size_browser_agent.h"
#import "ios/chrome/browser/web/model/web_state_delegate_browser_agent.h"
#import "ios/chrome/browser/web/model/web_view_proxy/web_view_proxy_tab_helper.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/public/provider/chrome/browser/lens/lens_api.h"
#import "ios/public/provider/chrome/browser/lens/lens_overlay_api.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/test/ios/ui_image_test_utils.h"

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

@interface LensOverlayCoordinator ()
- (BOOL)isUICreated;
- (BOOL)isLensOverlayVisible;
- (void)loadResultsURL:(GURL)url
           httpHeaders:(NSDictionary<NSString*, NSString*>*)httpHeaders;
- (void)openURLInNewTab:(GURL)URL;
@end

namespace {

constexpr CGFloat kTestAppBarHeight = 68.0;
constexpr CGFloat kLayoutTolerance = 1.0;

// A fake WebState that overrides `TakeSnapshot` to instantly return a solid
// blue UIImage.
class LensOverlayFakeWebState : public web::FakeWebState {
 public:
  void TakeSnapshot(const CGRect rect, SnapshotCallback callback) override {
    std::move(callback).Run(
        ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
            CGSizeMake(1, 1), [UIColor whiteColor]));
  }
};

class LensOverlayCoordinatorTest : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();

    if (ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_PHONE) {
      GTEST_SKIP() << "Feature unsupported on iPad";
    }

    root_view_controller_ = [[UIViewController alloc] init];
    root_view_controller_.definesPresentationContext = YES;
    scoped_window_.Get().rootViewController = root_view_controller_;

    // Browser state
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    AuthenticationService* authentication_service =
        AuthenticationServiceFactory::GetForProfile(profile_);

    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    profile_state_.profile = profile_.get();
    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.window = scoped_window_.Get();
    scene_state_.profileState = profile_state_;
    Browser* browser = scene_state_.browserProviderInterface.mainBrowser;

    id mockLayoutGuideSceneAgent = OCMClassMock([LayoutGuideSceneAgent class]);
    OCMStub(
        ClassMethod([mockLayoutGuideSceneAgent agentFromScene:scene_state_]))
        .andReturn(mockLayoutGuideSceneAgent);
    layout_guide_center_ = [[LayoutGuideCenter alloc] init];
    OCMStub([mockLayoutGuideSceneAgent regularLayoutGuideCenter])
        .andReturn(layout_guide_center_);

    dispatcher_ = [[CommandDispatcher alloc] init];

    profile_->GetPrefs()->SetInteger(
        lens::prefs::kLensOverlaySettings,
        static_cast<int>(
            lens::prefs::LensOverlaySettingsPolicyValue::kEnabled));

    base_view_controller_ = [[UIViewController alloc] init];

    AutocompleteBrowserAgent::CreateForBrowser(browser);
    TabInsertionBrowserAgent::CreateForBrowser(browser);
    WebStateDelegateBrowserAgent::CreateForBrowser(browser);
    OmniboxFocusBrowserAgent::CreateForBrowser(browser);
    // FullscreenController depends on ToolbarsSizeBrowserAgent, so the agent
    // must be created first. Please maintain this order.
    ToolbarsSizeBrowserAgent::CreateForBrowser(browser);
    FullscreenController::CreateForBrowser(browser);
    FullscreenBrowserAgent::CreateForBrowser(browser);

    // LensOverlayCoordinator
    coordinator_ = [[LensOverlayCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser];

    [dispatcher_ startDispatchingToTarget:coordinator_
                              forProtocol:@protocol(LensOverlayCommands)];

    lens_commands_handler_ = OCMProtocolMock(@protocol(LensCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:lens_commands_handler_
                     forProtocol:@protocol(LensCommands)];

    application_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:application_handler_
                     forProtocol:@protocol(SceneCommands)];

    browser_coordinator_commands_handler_ =
        OCMProtocolMock(@protocol(BrowserCoordinatorCommands));

    [browser->GetCommandDispatcher()
        startDispatchingToTarget:browser_coordinator_commands_handler_
                     forProtocol:@protocol(BrowserCoordinatorCommands)];

    toolbar_commands_handler_ = OCMProtocolMock(@protocol(ToolbarCommands));

    [browser->GetCommandDispatcher()
        startDispatchingToTarget:toolbar_commands_handler_
                     forProtocol:@protocol(ToolbarCommands)];

    gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));

    [browser->GetCommandDispatcher()
        startDispatchingToTarget:gemini_handler_
                     forProtocol:@protocol(GeminiCommands)];

    fullscreen_handler_ = OCMProtocolMock(@protocol(FullscreenCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:fullscreen_handler_
                     forProtocol:@protocol(FullscreenCommands)];

    snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:snackbar_handler_
                     forProtocol:@protocol(SnackbarCommands)];

    qr_scanner_handler_ = OCMProtocolMock(@protocol(QRScannerCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:qr_scanner_handler_
                     forProtocol:@protocol(QRScannerCommands)];

    settings_handler_ = OCMProtocolMock(@protocol(SettingsCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:settings_handler_
                     forProtocol:@protocol(SettingsCommands)];

    quick_delete_handler_ = OCMProtocolMock(@protocol(QuickDeleteCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:quick_delete_handler_
                     forProtocol:@protocol(QuickDeleteCommands)];

    help_handler_ = OCMProtocolMock(@protocol(HelpCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:help_handler_
                     forProtocol:@protocol(HelpCommands)];

    // Tab helper
    std::unique_ptr<LensOverlayFakeWebState> web_state =
        std::make_unique<LensOverlayFakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetCanTakeSnapshot(true);
    LensOverlayTabHelper::CreateForWebState(web_state.get());
    SnapshotTabHelper::CreateForWebState(web_state.get());
    SnapshotSourceTabHelper::CreateForWebState(web_state.get());
    WebViewProxyTabHelper::CreateForWebState(web_state.get());
    tab_helper_ = LensOverlayTabHelper::FromWebState(web_state.get());

    // Attach SnapshotTabHelper to allow snapshot generation.
    delegate_ = [[FakeSnapshotGeneratorDelegate alloc] init];
    SnapshotTabHelper::FromWebState(web_state.get())->SetDelegate(delegate_);

    // Add a fake view to the delgate, which will be used to capture snapshots.
    CGRect frame = {CGPointZero, CGSizeMake(300, 400)};
    delegate_.view = [[UIView alloc] initWithFrame:frame];
    delegate_.view.backgroundColor = [UIColor blueColor];
    [scoped_window_.Get() addSubview:delegate_.view];

    // Mark the only web state as active.
    browser->GetWebStateList()->InsertWebState(std::move(web_state));
    browser->GetWebStateList()->ActivateWebStateAt(0);

    // Increment the fullscreen disabled counter.
    FullscreenController* fullscreen_controller =
        FullscreenController::FromBrowser(browser);
    fullscreen_controller->IncrementDisabledCounter();

    // Log in with a fake identity.
    id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* fake_system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    fake_system_identity_manager->AddIdentity(identity);
    authentication_service->SignIn(identity,
                                   signin_metrics::AccessPoint::kStartPage);

    // Wait for the base view controller to be presented.
    base_view_controller_.modalPresentationStyle =
        UIModalPresentationOverCurrentContext;
    __block bool presentation_finished = NO;
    [root_view_controller_ presentViewController:base_view_controller_
                                        animated:NO
                                      completion:^{
                                        presentation_finished = YES;
                                      }];
    EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
      return presentation_finished;
    }));
  }

  void TearDown() override {
    [delegate_.view removeFromSuperview];

    if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE) {
      // Dismisses `base_view_controller_` and waits for the dismissal to
      // finish.
      __block bool dismissal_finished = NO;
      [root_view_controller_ dismissViewControllerAnimated:NO
                                                completion:^{
                                                  dismissal_finished = YES;
                                                }];
      EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
        return dismissal_finished;
      }));
    }

    [coordinator_ stop];

    tab_helper_ = nullptr;
    [scene_state_ shutdown];
    profile_state_ = nil;
    scene_state_ = nil;

    PlatformTest::TearDown();
  }

 protected:
  LensOverlayCoordinatorTest() = default;

  // Initializes `feature_list_` before `task_environment_` starts its threads.
  explicit LensOverlayCoordinatorTest(
      const std::vector<base::test::FeatureRef>& enabled_features)
      : feature_list_(enabled_features, {}) {}

  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::IOThreadType::REAL_THREAD};
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  base::RunLoop run_loop_;
  FakeSnapshotGeneratorDelegate* delegate_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  LensOverlayCoordinator* coordinator_;
  raw_ptr<TestProfileIOS> profile_;
  ProfileState* profile_state_;
  FakeSceneState* scene_state_;
  LayoutGuideCenter* layout_guide_center_;
  UIViewController* base_view_controller_;
  ScopedKeyWindow scoped_window_;
  UIViewController* root_view_controller_ = nil;
  id dispatcher_;
  raw_ptr<LensOverlayTabHelper> tab_helper_;
  id<SceneCommands> application_handler_;
  id<LensCommands> lens_commands_handler_;
  id<BrowserCoordinatorCommands> browser_coordinator_commands_handler_;
  id<ToolbarCommands> toolbar_commands_handler_;
  id<GeminiCommands> gemini_handler_;
  id<FullscreenCommands> fullscreen_handler_;
  id<SnackbarCommands> snackbar_handler_;
  id<QRScannerCommands> qr_scanner_handler_;
  id<SettingsCommands> settings_handler_;
  id<QuickDeleteCommands> quick_delete_handler_;
  id<HelpCommands> help_handler_;

  void DeliverMemoryWarningNotification() {
    [[NSNotificationCenter defaultCenter]
        postNotificationName:UIApplicationDidReceiveMemoryWarningNotification
                      object:nil];
  }
};

// The overlay should appear shown only after the UI is created.
TEST_F(LensOverlayCoordinatorTest, ShouldMarkOverlayShownWhenUICreated) {
  // Given a started `LensOverlayCoordinator`.
  [coordinator_ start];

  // Then the UI should not be shown to the user.
  EXPECT_FALSE(tab_helper_->IsLensOverlayUIAttachedAndAlive());

  // When the coordinator is asked to create and show the UI.
  [HandlerForProtocol(dispatcher_, LensOverlayCommands)
      createAndShowLensUI:NO
               entrypoint:LensOverlayEntrypoint::kLocationBar
               completion:nil];

  // Then the UI should appear created and shown to the user.
  EXPECT_TRUE(tab_helper_->IsLensOverlayUIAttachedAndAlive());
}

// When the UI is destroyed the overlay should not appear shown.
TEST_F(LensOverlayCoordinatorTest, ShouldDestroyTheUIUponRequest) {
  // Given a started `LensOverlayCoordinator`.
  [coordinator_ start];

  // When the coordinator is asked to create and show the UI.
  [HandlerForProtocol(dispatcher_, LensOverlayCommands)
      createAndShowLensUI:NO
               entrypoint:LensOverlayEntrypoint::kLocationBar
               completion:nil];

  // Then the UI should appear created and shown to the user.
  EXPECT_TRUE(tab_helper_->IsLensOverlayUIAttachedAndAlive());

  // When the destroy command is dispatched.
  [HandlerForProtocol(dispatcher_, LensOverlayCommands)
      destroyLensUI:NO
             reason:lens::LensOverlayDismissalSource::kOverlayCloseButton];

  // Then the UI should not appear shown anymore.
  EXPECT_FALSE(tab_helper_->IsLensOverlayUIAttachedAndAlive());
}

// When the UI is not created the `show` command should do nothing.
TEST_F(LensOverlayCoordinatorTest, ShouldNotShowTheOverlayWhenUIIsNotCreated) {
  // Given a started `LensOverlayCoordinator` without a created UI.
  [coordinator_ start];

  // When the coordinator is asked to show the UI.
  [HandlerForProtocol(dispatcher_, LensOverlayCommands) showLensUI:NO];

  // Then nothing should be presented.
  EXPECT_FALSE(coordinator_.isLensOverlayVisible);
}

// Showing the overlay should present the container view controller.
TEST_F(LensOverlayCoordinatorTest, ShouldPresentVCOnShowCommandDispatched) {
  // Given a started `LensOverlayCoordinator` without a created UI.
  [coordinator_ start];

  // Before showing anything nothing should appear presented.
  EXPECT_FALSE(coordinator_.isLensOverlayVisible);

  // Dispatch the create & show command.
  [HandlerForProtocol(dispatcher_, LensOverlayCommands)
      createAndShowLensUI:NO
               entrypoint:LensOverlayEntrypoint::kLocationBar
               completion:nil];

  // After dispatching the create & show command, a view controller should
  // appear presented.
  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
        return coordinator_.isLensOverlayVisible;
      }));
}

// Hiding the overlay should trigger dismissing the container VC.
TEST_F(LensOverlayCoordinatorTest, ShouldDismissVCOnHideCommandDispatched) {
  // Given a started `LensOverlayCoordinator` with a created and shown UI.
  [coordinator_ start];

  // Dispatch the create & show command.
  [HandlerForProtocol(dispatcher_, LensOverlayCommands)
      createAndShowLensUI:NO
               entrypoint:LensOverlayEntrypoint::kLocationBar
               completion:nil];

  // After dispatching the create & show command, a view controller should
  // appear presented.
  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
        return coordinator_.isLensOverlayVisible;
      }));

  __block BOOL completion_called = NO;
  [HandlerForProtocol(dispatcher_, LensOverlayCommands) hideLensUI:NO
                                                        completion:^{
                                                          completion_called =
                                                              YES;
                                                        }];

  // The presented view controller is set to `nil` when the dismiss is over.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
    return !coordinator_.isLensOverlayVisible;
  }));

  // The completion is called.
  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
        return completion_called;
      }));
}

// When the UI is created but not shown, then the memory warning should destroy
// the UI.
TEST_F(LensOverlayCoordinatorTest,
       ShouldDestroyUIOnMemoryWarningWhenUIIsNotShown) {
  // Given a started `LensOverlayCoordinator`.
  [coordinator_ start];

  // When the coordinator is asked to create and show the UI.
  __block BOOL presentation_success = NO;
  [HandlerForProtocol(dispatcher_, LensOverlayCommands)
      createAndShowLensUI:NO
               entrypoint:LensOverlayEntrypoint::kOverflowMenu
               completion:^(BOOL success) {
                 presentation_success = success;
                 run_loop_.Quit();
               }];
  run_loop_.Run();
  EXPECT_TRUE(presentation_success);

  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
        return coordinator_.isLensOverlayVisible;
      }));

  // Then the UI should appear created.
  EXPECT_TRUE([coordinator_ isUICreated]);

  __block bool completion_called = NO;

  // Given a hidden lens overlay.
  [HandlerForProtocol(dispatcher_, LensOverlayCommands) hideLensUI:NO
                                                        completion:^{
                                                          completion_called =
                                                              YES;
                                                        }];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
    return !coordinator_.isLensOverlayVisible;
  }));

  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
    return completion_called;
  }));

  // When UIKit delivers a low-memory warning notification.
  DeliverMemoryWarningNotification();

  // Then the UI should get destroyed.
  EXPECT_FALSE([coordinator_ isUICreated]);
}

// When the UI is created and visible to the user the memory warning should not
// destroy the UI.
TEST_F(LensOverlayCoordinatorTest,
       ShouldNotDestroyUIOnMemoryWarningWhenUIIsShown) {
  // Given a started `LensOverlayCoordinator`.
  [coordinator_ start];

  // When the coordinator is asked to create and show the UI.
  __block BOOL presentation_success = NO;
  [HandlerForProtocol(dispatcher_, LensOverlayCommands)
      createAndShowLensUI:NO
               entrypoint:LensOverlayEntrypoint::kOverflowMenu
               completion:^(BOOL success) {
                 presentation_success = success;
                 run_loop_.Quit();
               }];
  run_loop_.Run();
  EXPECT_TRUE(presentation_success);
  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
        return coordinator_.isLensOverlayVisible;
      }));

  // Then the UI should appear created and shown to the user.
  EXPECT_TRUE(tab_helper_->IsLensOverlayUIAttachedAndAlive());
  EXPECT_TRUE([coordinator_ isUICreated]);

  // When UIKit delivers a low-memory warning notification.
  DeliverMemoryWarningNotification();

  // Then the UI should not be destroyed.
  EXPECT_TRUE([coordinator_ isUICreated]);
}

// When the user consent have not been received yet, lens coordinator should
// present the consent view controller.
TEST_F(LensOverlayCoordinatorTest, ShouldPresentConsentDialog) {
  profile_->GetPrefs()->SetBoolean(prefs::kLensOverlayConditionsAccepted,
                                   false);

  // Given a started `LensOverlayCoordinator`.
  [coordinator_ start];

  // When the coordinator is asked to create and show the UI.
  __block BOOL presentation_success = NO;
  [HandlerForProtocol(dispatcher_, LensOverlayCommands)
      createAndShowLensUI:NO
               entrypoint:LensOverlayEntrypoint::kOverflowMenu
               completion:^(BOOL success) {
                 presentation_success = success;
                 run_loop_.Quit();
               }];
  run_loop_.Run();
  EXPECT_TRUE(presentation_success);

  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
        return coordinator_.isLensOverlayVisible;
      }));

  // After the overlay is displayed, wait once more for the constent dialog to
  // be presented.
  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
        return [base_view_controller_.childViewControllers.firstObject
                    .presentedViewController
            isKindOfClass:[LensOverlayConsentViewController class]];
      }));
}

// When the user consent accepted TOS, lens coordinator shouldn't present the
// consent view controller.
TEST_F(LensOverlayCoordinatorTest, DoesntPromptForConsentWhenAlreadyReceived) {
  profile_->GetPrefs()->SetBoolean(prefs::kLensOverlayConditionsAccepted, true);

  // Given a started `LensOverlayCoordinator`.
  [coordinator_ start];

  // When the coordinator is asked to create and show the UI.
  __block BOOL presentation_success = NO;
  [HandlerForProtocol(dispatcher_, LensOverlayCommands)
      createAndShowLensUI:NO
               entrypoint:LensOverlayEntrypoint::kOverflowMenu
               completion:^(BOOL success) {
                 presentation_success = success;
                 run_loop_.Quit();
               }];
  run_loop_.Run();
  EXPECT_TRUE(presentation_success);

  EXPECT_TRUE(
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
        return coordinator_.isLensOverlayVisible;
      }));

  EXPECT_TRUE([coordinator_ isUICreated]);
  UIViewController* presentedVC =
      [coordinator_.viewController presentedViewController];

  EXPECT_FALSE(
      [presentedVC isKindOfClass:[LensOverlayConsentViewController class]]);
}

// Tests that timing metrics are recorded.
TEST_F(LensOverlayCoordinatorTest, TimingMetricsRecorded) {
  base::HistogramTester histogram_tester;
  // Given a started `LensOverlayCoordinator`.
  [coordinator_ start];

  // No metrics should be emitted before anything happens.
  histogram_tester.ExpectTotalCount("Lens.Overlay.SessionDuration",
                                    /*expected_count=*/0);
  histogram_tester.ExpectTotalCount("Lens.Overlay.SessionForegroundDuration",
                                    /*expected_count=*/0);

  id<LensOverlayCommands> lens_overlay_handler =
      HandlerForProtocol(dispatcher_, LensOverlayCommands);

  // Create and show lens UI.
  __block BOOL presentation_success = NO;
  [lens_overlay_handler createAndShowLensUI:NO
                                 entrypoint:LensOverlayEntrypoint::kOverflowMenu
                                 completion:^(BOOL success) {
                                   presentation_success = success;
                                   run_loop_.Quit();
                                 }];
  run_loop_.Run();
  EXPECT_TRUE(presentation_success);

  // Destroy Lens UI.
  [lens_overlay_handler
      destroyLensUI:NO
             reason:lens::LensOverlayDismissalSource::kOverlayCloseButton];

  histogram_tester.ExpectTotalCount("Lens.Overlay.SessionDuration",
                                    /*expected_count=*/1);
  histogram_tester.ExpectTotalCount("Lens.Overlay.SessionForegroundDuration",
                                    /*expected_count=*/1);
}

// Tests that Mobile.LensOverlay.CameraSearch.Performed user action is recorded
// for camera searches.
TEST_F(LensOverlayCoordinatorTest, CameraSearchUserActionRecorded) {
  [coordinator_ start];

  base::UserActionTester user_action_tester;

  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "Mobile.LensOverlay.CameraSearch.Performed"));

  id<LensOverlayCommands> lens_overlay_handler =
      HandlerForProtocol(dispatcher_, LensOverlayCommands);

  // 1. Trigger Lens Search (via LocationBar entrypoint - webpage search)
  __block BOOL presentation_success = NO;
  [lens_overlay_handler createAndShowLensUI:NO
                                 entrypoint:LensOverlayEntrypoint::kLocationBar
                                 completion:^(BOOL success) {
                                   presentation_success = success;
                                   run_loop_.Quit();
                                 }];
  run_loop_.Run();
  ASSERT_TRUE(presentation_success);

  // Simulate loading results URL
  [coordinator_ loadResultsURL:GURL("https://google.com/search")
                   httpHeaders:nil];

  // Verify action is NOT recorded for webpage search
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "Mobile.LensOverlay.CameraSearch.Performed"));

  [lens_overlay_handler
      destroyLensUI:NO
             reason:lens::LensOverlayDismissalSource::kOverlayCloseButton];

  // 2. Trigger Camera Search (via LVFCameraCapture entrypoint)
  base::RunLoop run_loop2;
  base::RepeatingClosure quit_closure2 = run_loop2.QuitClosure();
  presentation_success = NO;
  id mockMetadata =
      [OCMockObject niceMockForProtocol:@protocol(LensImageMetadata)];
  [[[mockMetadata stub] andReturnValue:@YES] isCameraImage];

  [lens_overlay_handler
      searchWithLensImageMetadata:mockMetadata
                       entrypoint:LensOverlayEntrypoint::kLVFCameraCapture
          initialPresentationBase:nil
                       completion:^(BOOL success) {
                         presentation_success = success;
                         quit_closure2.Run();
                       }];
  run_loop2.Run();
  ASSERT_TRUE(presentation_success);

  // Verify action IS recorded for camera search
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "Mobile.LensOverlay.CameraSearch.Performed"));

  [lens_overlay_handler
      destroyLensUI:NO
             reason:lens::LensOverlayDismissalSource::kOverlayCloseButton];
}

// Test that stopping the coordinator and destroying the Browser while an
// animated exit is in progress does not access `self.browser` after stop.
TEST_F(LensOverlayCoordinatorTest, StopDuringAnimatedExit) {
  [coordinator_ start];

  id<LensOverlayCommands> lens_overlay_handler =
      HandlerForProtocol(dispatcher_, LensOverlayCommands);

  __block BOOL presentation_success = NO;
  [lens_overlay_handler createAndShowLensUI:NO
                                 entrypoint:LensOverlayEntrypoint::kLocationBar
                                 completion:^(BOOL success) {
                                   presentation_success = success;
                                   run_loop_.Quit();
                                 }];
  run_loop_.Run();
  ASSERT_TRUE(presentation_success);

  __weak UIViewController* weak_container_vc = nil;
  @autoreleasepool {
    weak_container_vc = coordinator_.viewController;
    ASSERT_TRUE(weak_container_vc);

    // Start an animated exit, then immediately stop the coordinator and shut
    // down the scene (destroying the Browser) before the animation completes.
    [lens_overlay_handler
        destroyLensUI:YES
               reason:lens::LensOverlayDismissalSource::kOverlayCloseButton];
    [coordinator_ stop];
    tab_helper_ = nullptr;
    [scene_state_ shutdown];
  }

  // Wait for the container view controller and any pending UIKit exit
  // animation blocks to be cleaned up.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
    return weak_container_vc == nil;
  }));
  EXPECT_FALSE([coordinator_ isUICreated]);
}

// Test that openURLInNewTab creates an OpenNewTabCommand with fromChrome set
// to NO.
TEST_F(LensOverlayCoordinatorTest, OpenURLInNewTabHasFromChromeNo) {
  [coordinator_ start];

  GURL test_url("https://www.example.com");
  OCMExpect([application_handler_
      openURLInNewTab:[OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
        EXPECT_EQ(command.URL, test_url);
        EXPECT_FALSE(command.fromChrome);
        EXPECT_FALSE(command.inIncognito);
        EXPECT_FALSE(command.inBackground);
        EXPECT_EQ(command.appendTo, OpenPosition::kLastTab);
        return YES;
      }]]);

  [coordinator_ openURLInNewTab:test_url];

  EXPECT_OCMOCK_VERIFY((id)application_handler_);
}

// Tests that detaching the active `WebState` while Lens Overlay is shown
// cleans up the tab helper's snapshot controller so destroying the `WebState`
// after the originating `Browser` shuts down does not dereference dangling
// `Browser` pointers.
TEST_F(LensOverlayCoordinatorTest,
       DetachingActiveWebStateClearsTabHelperSnapshotController) {
  [coordinator_ start];
  id<LensOverlayCommands> lens_overlay_handler =
      HandlerForProtocol(dispatcher_, LensOverlayCommands);
  base::test::TestFuture<BOOL> future;
  [lens_overlay_handler
      createAndShowLensUI:NO
               entrypoint:LensOverlayEntrypoint::kLocationBar
               completion:base::CallbackToBlock(future.GetCallback())];
  ASSERT_TRUE(future.Wait());
  ASSERT_TRUE(future.Get());
  ASSERT_TRUE(tab_helper_->IsLensOverlayUIAttachedAndAlive());

  Browser* browser = scene_state_.browserProviderInterface.mainBrowser;
  std::unique_ptr<web::WebState> detached_web_state =
      browser->GetWebStateList()->DetachWebStateAt(0);
  [coordinator_ stop];
  [scene_state_ shutdown];

  EXPECT_FALSE(tab_helper_->IsLensOverlayUIAttachedAndAlive());
  EXPECT_FALSE([coordinator_ isUICreated]);
  tab_helper_ = nullptr;
  detached_web_state.reset();
}

class LensOverlayCoordinatorChromeNextIATest
    : public LensOverlayCoordinatorTest {
 public:
  LensOverlayCoordinatorChromeNextIATest()
      : LensOverlayCoordinatorTest({kChromeNextIa, kFullscreenRefactoring}) {}

  void TearDown() override {
    [app_bar_view_ removeFromSuperview];
    app_bar_view_ = nil;
    LensOverlayCoordinatorTest::TearDown();
  }

 protected:
  // Adds a mock bottom App Bar to `scoped_window_` under `kAppBarGuide`.
  UIView* CreateBottomAppBarViewInWindow() {
    UIWindow* window = scoped_window_.Get();
    app_bar_view_ = [[UIView alloc] init];
    app_bar_view_.translatesAutoresizingMaskIntoConstraints = NO;
    [window addSubview:app_bar_view_];
    AddSameConstraintsToSides(app_bar_view_, window,
                              LayoutSides::kBottom | LayoutSides::kHorizontal);
    [app_bar_view_.heightAnchor constraintEqualToConstant:kTestAppBarHeight]
        .active = YES;
    [layout_guide_center_ referenceView:app_bar_view_ underName:kAppBarGuide];
    return app_bar_view_;
  }

  // Returns the active selection view controller.
  UIViewController<ChromeLensOverlay>* SelectionViewController() {
    return base::apple::ObjCCastStrict<LensOverlayContainerViewController>(
               coordinator_.viewController)
        .selectionViewController;
  }

  // Presents Lens Overlay via the overflow menu entrypoint.
  void PresentLensOverlay() {
    profile_->GetPrefs()->SetBoolean(prefs::kLensOverlayConditionsAccepted,
                                     true);
    [coordinator_ start];
    base::test::TestFuture<BOOL> future;
    [HandlerForProtocol(dispatcher_, LensOverlayCommands)
        createAndShowLensUI:NO
                 entrypoint:LensOverlayEntrypoint::kOverflowMenu
                 completion:base::CallbackToBlock(future.GetCallback())];
    ASSERT_TRUE(future.Wait());
    ASSERT_TRUE(future.Get());
    ASSERT_TRUE(
        WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
          return [coordinator_ isLensOverlayVisible];
        }));
    ASSERT_TRUE(SelectionViewController().visibleAreaLayoutGuide);
  }

  // Hides and re-shows Lens Overlay.
  void HideAndShowLensOverlay() {
    base::test::TestFuture<void> hide_future;
    [HandlerForProtocol(dispatcher_, LensOverlayCommands)
        hideLensUI:NO
        completion:base::CallbackToBlock(hide_future.GetCallback())];
    ASSERT_TRUE(hide_future.Wait());
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
      return ![coordinator_ isLensOverlayVisible];
    }));
    [HandlerForProtocol(dispatcher_, LensOverlayCommands) showLensUI:NO];
    ASSERT_TRUE(
        WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, true, ^bool {
          return [coordinator_ isLensOverlayVisible];
        }));
  }

  // Sets `appBarPosition` on `scene_state_.layoutState`.
  void SetAppBarPosition(AppBarPosition position) {
    [scene_state_.layoutState
        setAppBarPosition:position
                  passKey:layout_state::LayoutStateTestPassKeyFactory::
                              CreateSceneKey()];
  }

  // Returns `view`'s frame in `scoped_window_` coordinates after laying out.
  CGRect FrameInWindow(UIView* view) {
    UIWindow* window = scoped_window_.Get();
    [window layoutIfNeeded];
    return [view convertRect:view.bounds toView:window];
  }

  // Returns `visibleAreaLayoutGuide`'s bottom Y in window coordinates.
  CGFloat VisibleAreaMaxY() {
    UIWindow* window = scoped_window_.Get();
    [window layoutIfNeeded];
    UIViewController<ChromeLensOverlay>* selection_vc =
        SelectionViewController();
    CGRect visible_rect = [selection_vc.view
        convertRect:selection_vc.visibleAreaLayoutGuide.layoutFrame
             toView:window];
    return CGRectGetMaxY(visible_rect);
  }

 private:
  UIView* app_bar_view_ = nil;
};

// Tests that `visibleAreaLayoutGuide` snaps above the bottom App Bar, updates
// when the App Bar moves, and re-attaches after hide/show.
TEST_F(LensOverlayCoordinatorChromeNextIATest,
       VisibleAreaLayoutGuideTracksBottomAppBar) {
  UIView* app_bar_view = CreateBottomAppBarViewInWindow();
  SetAppBarPosition(AppBarPosition::kBottom);
  ASSERT_NO_FATAL_FAILURE(PresentLensOverlay());

  CGFloat app_bar_min_y = CGRectGetMinY(FrameInWindow(app_bar_view));
  CGFloat selection_max_y =
      CGRectGetMaxY(FrameInWindow(SelectionViewController().view));
  ASSERT_LT(app_bar_min_y, selection_max_y);
  EXPECT_NEAR(VisibleAreaMaxY(), app_bar_min_y, kLayoutTolerance);

  SetAppBarPosition(AppBarPosition::kLeft);
  EXPECT_NEAR(VisibleAreaMaxY(), selection_max_y, kLayoutTolerance);

  SetAppBarPosition(AppBarPosition::kBottom);
  EXPECT_NEAR(VisibleAreaMaxY(), app_bar_min_y, kLayoutTolerance);

  ASSERT_NO_FATAL_FAILURE(HideAndShowLensOverlay());
  EXPECT_NEAR(VisibleAreaMaxY(), app_bar_min_y, kLayoutTolerance);
}

}  // namespace
