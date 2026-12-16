// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/promos_manager/coordinator/promos_manager_coordinator.h"

#import <Foundation/Foundation.h>

#import "base/apple/foundation_util.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/field_trial.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/app/application_delegate/fake_startup_information.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_test_utils.h"
#import "ios/chrome/browser/default_browser/promo/post_restore/public/metrics.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/public/features.h"
#import "ios/chrome/browser/promos_manager/coordinator/bannered_promo_view_provider.h"
#import "ios/chrome/browser/promos_manager/coordinator/promos_manager_coordinator+Testing.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_action_handler.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/credential_provider_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/docking_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/new_tab_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/commands/promos_manager_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_view_controller.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/chrome/test/testing_application_context.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Simulates a tap on `action`. `UIAlertAction` has no public API to trigger
// its handler, so this reads it through key-value coding.
void TapAlertAction(UIAlertAction* action) {
  void (^handler)(UIAlertAction*) = [action valueForKey:@"handler"];
  ASSERT_TRUE(handler);
  handler(action);
}

class PromosManagerCoordinatorTest : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    profile_ = std::move(builder).Build();
    mock_tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

    view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:view_controller_];
    TestingApplicationContext::GetGlobal()->SetLastShutdownClean(true);

    startup_information_ = [[FakeStartupInformation alloc] init];
    [startup_information_ setIsColdStart:YES];

    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
    profile_state_.profile = profile_.get();

    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.profileState = profile_state_;
    scene_state_.scene = static_cast<UIWindowScene*>(
        [[[UIApplication sharedApplication] connectedScenes] anyObject]);
  }

  void TearDown() override {
    [coordinator_ stop];
    [scene_state_ shutdown];
    coordinator_ = nil;
    mock_pip_handler_ = nil;
    mock_promos_manager_handler_ = nil;
    mock_tracker_ = nullptr;
    mock_whats_new_handler_ = nil;
    mock_new_tab_page_handler_ = nil;
    mock_credential_provider_promo_handler_ = nil;
    scene_state_ = nil;
    profile_state_ = nil;
    [[NSUserDefaults standardUserDefaults]
        removeObjectForKey:@"NextPromoForDisplayOverride"];
    PlatformTest::TearDown();
  }

  // Initializes a new `PromosManagerCoordinator` for testing.
  void CreatePromosManagerCoordinator() {
    Browser* browser = scene_state_.browserProviderInterface.mainBrowser;
    mock_pip_handler_ = OCMProtocolMock(@protocol(PictureInPictureCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_pip_handler_
                     forProtocol:@protocol(PictureInPictureCommands)];
    mock_promos_manager_handler_ =
        OCMProtocolMock(@protocol(PromosManagerCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_promos_manager_handler_
                     forProtocol:@protocol(PromosManagerCommands)];
    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];
    mock_scene_sign_in_handler_ =
        OCMProtocolMock(@protocol(SceneSignInCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_sign_in_handler_
                     forProtocol:@protocol(SceneSignInCommands)];
    mock_whats_new_handler_ = OCMProtocolMock(@protocol(WhatsNewCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_whats_new_handler_
                     forProtocol:@protocol(WhatsNewCommands)];
    mock_new_tab_page_handler_ = OCMProtocolMock(@protocol(NewTabPageCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_new_tab_page_handler_
                     forProtocol:@protocol(NewTabPageCommands)];
    mock_credential_provider_promo_handler_ =
        OCMProtocolMock(@protocol(CredentialProviderPromoCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_credential_provider_promo_handler_
                     forProtocol:@protocol(CredentialProviderPromoCommands)];

    coordinator_ = [[PromosManagerCoordinator alloc]
        initWithBaseViewController:view_controller_
                           browser:browser
                      sceneHandler:OCMStrictProtocolMock(
                                       @protocol(SceneCommands))];
  }

  // Forces the test promo for display.
  void ForceTestPromo() {
    [[NSUserDefaults standardUserDefaults]
        setObject:@"promos_manager::Promo::Test"
           forKey:@"NextPromoForDisplayOverride"];
  }

  // Sets up the UI to be ready for promo display.
  void SetupUIForPromoDisplay() {
    scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  }

  // Displays the Post-Restore Default Browser promo and returns its alert.
  // This promo is used because it is always registered and its cancel action
  // only records a histogram.
  UIAlertController* DisplayPostRestoreDefaultBrowserAlert() {
    [coordinator_
        displayPromo:PromoDisplayData{.promo = promos_manager::Promo::
                                          PostRestoreDefaultBrowserAlert,
                                      .was_forced = true}];
    return base::apple::ObjCCast<UIAlertController>(
        view_controller_.presentedViewController);
  }

  // Displays the Default Browser promo. This promo is used because it is
  // always registered and its display handler only sends a command to
  // `mock_promos_manager_handler_`.
  void DisplayDefaultBrowserPromo() {
    [coordinator_
        displayPromo:PromoDisplayData{
                         .promo = promos_manager::Promo::DefaultBrowser,
                         .was_forced = true}];
  }

  // Returns the `PromosManager` of the profile.
  PromosManager* GetPromosManager() {
    return PromosManagerFactory::GetForProfile(profile_.get());
  }

 protected:
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  PromosManagerCoordinator* coordinator_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<feature_engagement::test::MockTracker> mock_tracker_;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* view_controller_;
  FakeStartupInformation* startup_information_;
  ProfileState* profile_state_;
  FakeSceneState* scene_state_;
  id mock_pip_handler_;
  id mock_promos_manager_handler_;
  id mock_scene_handler_;
  id mock_scene_sign_in_handler_;
  id mock_whats_new_handler_;
  id mock_new_tab_page_handler_;
  id mock_credential_provider_promo_handler_;
};

}  // namespace

// Tests a provider's standardPromoDismissAction is called when a
// viewController's dismiss button is pressed.
TEST_F(PromosManagerCoordinatorTest,
       ViewControllerDismissesUsingDismissButton) {
  CreatePromosManagerCoordinator();

  id provider = OCMProtocolMock(@protocol(StandardPromoViewProvider));
  coordinator_.provider = provider;

  OCMExpect([provider standardPromoDismissAction]);

  [coordinator_ dismissPromo];

  EXPECT_OCMOCK_VERIFY(provider);
}

// Tests a banneredProvider's standardPromoDismissAction is called when a
// banneredViewController's dismiss button is pressed.
TEST_F(PromosManagerCoordinatorTest,
       BanneredViewControllerDismissesUsingSecondaryButton) {
  CreatePromosManagerCoordinator();

  id banneredProvider = OCMProtocolMock(@protocol(BanneredPromoViewProvider));
  coordinator_.banneredProvider = banneredProvider;

  OCMExpect([banneredProvider standardPromoDismissAction]);

  [coordinator_ dismissPromo];

  EXPECT_OCMOCK_VERIFY(banneredProvider);
}

// Tests standardPromoDismissSwipe is called when a viewController is
// dismissed via swipe.
TEST_F(PromosManagerCoordinatorTest, ViewControllerDismissesViaSwipe) {
  CreatePromosManagerCoordinator();

  id provider = OCMProtocolMock(@protocol(StandardPromoViewProvider));
  coordinator_.provider = provider;

  OCMExpect([provider standardPromoDismissSwipe]);

  [coordinator_ presentationControllerDidDismiss:nil];

  EXPECT_OCMOCK_VERIFY(provider);
}

// Tests standardPromoDismissSwipe is called when a banneredViewController is
// dismissed via swipe.
TEST_F(PromosManagerCoordinatorTest, BanneredViewControllerDismissesViaSwipe) {
  CreatePromosManagerCoordinator();

  id banneredProvider = OCMProtocolMock(@protocol(BanneredPromoViewProvider));
  coordinator_.banneredProvider = banneredProvider;

  OCMExpect([banneredProvider standardPromoDismissSwipe]);

  [coordinator_ presentationControllerDidDismiss:nil];

  EXPECT_OCMOCK_VERIFY(banneredProvider);
}

// Tests that promo will be displayed if UI is available.
TEST_F(PromosManagerCoordinatorTest, DisplayPromoCallbackTest) {
  // Prepare UI for promo display.
  SetupUIForPromoDisplay();

  CreatePromosManagerCoordinator();
  id mockCoordinator = OCMPartialMock(coordinator_);

  // Force test promos so there at least one promo to display.
  ForceTestPromo();

  // Check that test promo will be displayed.
  PromoDisplayData promoDisplayData = PromoDisplayData{
      .promo = promos_manager::Promo::Test, .was_forced = true};
  OCMExpect([mockCoordinator displayPromo:promoDisplayData]);

  [mockCoordinator displayPromoCallback];

  EXPECT_OCMOCK_VERIFY(mockCoordinator);
}

// Tests that promo will not be displayed if UI is not available.
TEST_F(PromosManagerCoordinatorTest, DisplayPromoCallbackUINotAvailableTest) {
  // Prepare UI for promo display.
  SetupUIForPromoDisplay();
  CreatePromosManagerCoordinator();

  id mockCoordinator = OCMPartialMock(coordinator_);

  // Force test promos so there at least one promo to display.
  ForceTestPromo();

  // Check that test promo will not be displayed.
  PromoDisplayData promoDisplayData = PromoDisplayData{
      .promo = promos_manager::Promo::Test, .was_forced = true};
  OCMReject([mockCoordinator displayPromo:promoDisplayData]);

  // Set UI not available for promo display before calling
  // ```displayPromoCallback```
  scene_state_.activationLevel = SceneActivationLevelBackground;
  [mockCoordinator displayPromoCallback];

  EXPECT_OCMOCK_VERIFY(mockCoordinator);
}

// Tests that promo will not be displayed if the base view controller is
// already presenting another view controller.
TEST_F(PromosManagerCoordinatorTest, DisplayPromoCallbackBaseVCPresentingTest) {
  // Prepare UI for promo display.
  SetupUIForPromoDisplay();
  CreatePromosManagerCoordinator();

  id mockCoordinator = OCMPartialMock(coordinator_);

  // Force test promos so there at least one promo to display.
  ForceTestPromo();

  // Check that test promo will not be displayed.
  PromoDisplayData promoDisplayData = PromoDisplayData{
      .promo = promos_manager::Promo::Test, .was_forced = true};
  OCMReject([mockCoordinator displayPromo:promoDisplayData]);

  // Simulate that the base view controller is already presenting another view
  // controller.
  id mockViewController = OCMPartialMock(view_controller_);
  UIViewController* dummyPresentedVC = [[UIViewController alloc] init];
  OCMStub([mockViewController presentedViewController])
      .andReturn(dummyPresentedVC);

  [mockCoordinator displayPromoCallback];

  EXPECT_OCMOCK_VERIFY(mockCoordinator);
}

// Tests that promo will not be displayed if the base view controller is
// not in the view hierarchy.
TEST_F(PromosManagerCoordinatorTest,
       DisplayPromoCallbackBaseVCNotInHierarchyTest) {
  // Prepare UI for promo display.
  SetupUIForPromoDisplay();
  CreatePromosManagerCoordinator();

  id mockCoordinator = OCMPartialMock(coordinator_);

  // Force test promos so there at least one promo to display.
  ForceTestPromo();

  // Check that test promo will not be displayed.
  PromoDisplayData promoDisplayData = PromoDisplayData{
      .promo = promos_manager::Promo::Test, .was_forced = true};
  OCMReject([mockCoordinator displayPromo:promoDisplayData]);

  // Simulate that the view controller is not in the view hierarchy.
  id mockView = OCMPartialMock(view_controller_.view);
  OCMStub([mockView window]).andReturn(nil);

  [mockCoordinator displayPromoCallback];

  EXPECT_OCMOCK_VERIFY(mockCoordinator);
}

// Tests that confirmationAlertPrimaryAction safely handles when the promo
// coordinator is stopped (clearing self.provider) during
// standardPromoPrimaryAction.
TEST_F(PromosManagerCoordinatorTest,
       ConfirmationAlertPrimaryActionStopsCoordinator) {
  CreatePromosManagerCoordinator();

  id provider = OCMProtocolMock(@protocol(StandardPromoViewProvider));
  coordinator_.provider = provider;

  OCMStub([provider standardPromoPrimaryAction])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        // In production, calling `-stop` clears `_viewProviderPromos`, setting
        // the weak `provider` property on the coordinator to nil.
        coordinator_.provider = nil;
      });

  // Calling confirmationAlertPrimaryAction should not crash or DCHECK when
  // `stop` clears `coordinator_.provider`.
  [coordinator_ confirmationAlertPrimaryAction];
}

// Tests that tapping the cancel action of an alert promo runs the cancel
// action of the promo's provider.
TEST_F(PromosManagerCoordinatorTest, AlertPromoCancelActionRunsProviderAction) {
  CreatePromosManagerCoordinator();
  base::HistogramTester histogram_tester;

  UIAlertController* alert = DisplayPostRestoreDefaultBrowserAlert();
  ASSERT_TRUE(alert);
  ASSERT_EQ(2u, alert.actions.count);
  UIAlertAction* cancel_action = alert.actions[1];
  EXPECT_EQ(UIAlertActionStyleCancel, cancel_action.style);
  TapAlertAction(cancel_action);

  histogram_tester.ExpectUniqueSample(
      post_restore_default_browser::kPromptActionHistogramName,
      post_restore_default_browser::PromptActionType::kNoThanks, 1);
}

// Tests that the default action of an alert promo can stop and release the
// coordinator while it runs, and that the alert does not keep the coordinator
// alive.
TEST_F(PromosManagerCoordinatorTest,
       AlertPromoDefaultActionCanStopCoordinator) {
  if (!IsDefaultAppsDestinationAvailable()) {
    GTEST_SKIP() << "Before iOS 18.3, the default action of this promo opens "
                    "the Settings app instead of dismissing the promo.";
  }
  CreatePromosManagerCoordinator();
  base::HistogramTester histogram_tester;
  // Mirrors `-[BrowserModalHost dismissCurrentPromo]`, which the default
  // action of this promo reaches through `PromosManagerCommands`.
  OCMStub([mock_promos_manager_handler_ dismissCurrentPromo])
      .andDo(^(NSInvocation* invocation) {
        [coordinator_ stop];
        coordinator_ = nil;
      });

  UIAlertController* alert = nil;
  __weak PromosManagerCoordinator* weak_coordinator = nil;
  @autoreleasepool {
    alert = DisplayPostRestoreDefaultBrowserAlert();
    ASSERT_TRUE(alert);
    ASSERT_EQ(2u, alert.actions.count);
    weak_coordinator = coordinator_;
    TapAlertAction(alert.actions[0]);
  }

  EXPECT_FALSE(weak_coordinator);
  histogram_tester.ExpectUniqueSample(
      post_restore_default_browser::kPromptActionHistogramName,
      post_restore_default_browser::PromptActionType::kGoToSettings, 1);
}

// Tests that tapping an alert action after the coordinator has been stopped and
// released is ignored and does not run the provider's action.
TEST_F(PromosManagerCoordinatorTest, AlertPromoActionAfterStopIsIgnored) {
  CreatePromosManagerCoordinator();
  base::HistogramTester histogram_tester;

  UIAlertController* alert = nil;
  __weak PromosManagerCoordinator* weak_coordinator = nil;
  @autoreleasepool {
    alert = DisplayPostRestoreDefaultBrowserAlert();
    ASSERT_TRUE(alert);
    ASSERT_EQ(2u, alert.actions.count);
    weak_coordinator = coordinator_;
    [coordinator_ stop];
    coordinator_ = nil;
  }

  EXPECT_FALSE(weak_coordinator);
  TapAlertAction(alert.actions[0]);
  TapAlertAction(alert.actions[1]);
  histogram_tester.ExpectTotalCount(
      post_restore_default_browser::kPromptActionHistogramName, 0);
}

// Tests that `Promo::DeferredFirstRun` is registered when
// `prefs::kFirstRunDeferredScreens` is non-empty and FRE ablation is enabled.
TEST_F(PromosManagerCoordinatorTest,
       RegistersDeferredFirstRunPromoWhenDeferredScreensNonEmpty) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(first_run::kFREAblation);

  base::ListValue deferred_screens;
  deferred_screens.Append(1);
  GetApplicationContext()->GetLocalState()->SetList(
      prefs::kFirstRunDeferredScreens, std::move(deferred_screens));

  CreatePromosManagerCoordinator();

  OCMExpect([mock_promos_manager_handler_ showDeferredFirstRunPromo]);
  PromoDisplayData promo_display_data = {
      .promo = promos_manager::Promo::DeferredFirstRun, .was_forced = true};
  [coordinator_ displayPromo:promo_display_data];

  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
}

// Tests that `Promo::DeferredFirstRun` is not registered and the `kFREAblation`
// trial stays inactive when `prefs::kFirstRunDeferredScreens` is empty, even if
// FRE ablation is enabled.
TEST_F(PromosManagerCoordinatorTest,
       DoesNotRegisterDeferredFirstRunPromoWhenDeferredScreensEmpty) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{first_run::kFREAblation,
        {{first_run::kFREAblationParam,
          first_run::kFREAblationParamSkipAllExceptSignInAndChoice}}}},
      {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(first_run::kFREAblation);
  ASSERT_NE(trial, nullptr);

  CreatePromosManagerCoordinator();

  OCMReject([mock_promos_manager_handler_ showDeferredFirstRunPromo]);
  PromoDisplayData promo_display_data = {
      .promo = promos_manager::Promo::DeferredFirstRun, .was_forced = true};
  [coordinator_ displayPromo:promo_display_data];

  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

// Tests that `Promo::DeferredFirstRun` is not registered when FRE ablation is
// disabled, even if `prefs::kFirstRunDeferredScreens` is non-empty.
TEST_F(PromosManagerCoordinatorTest,
       DoesNotRegisterDeferredFirstRunPromoWhenFREAblationDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(first_run::kFREAblation);

  base::ListValue deferred_screens;
  deferred_screens.Append(1);
  GetApplicationContext()->GetLocalState()->SetList(
      prefs::kFirstRunDeferredScreens, std::move(deferred_screens));

  CreatePromosManagerCoordinator();

  OCMReject([mock_promos_manager_handler_ showDeferredFirstRunPromo]);
  PromoDisplayData promo_display_data = {
      .promo = promos_manager::Promo::DeferredFirstRun, .was_forced = true};
  [coordinator_ displayPromo:promo_display_data];

  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
}

// Tests that an alert promo is the current promo of the profile while it is
// displayed, and no longer is once one of its actions is tapped.
TEST_F(PromosManagerCoordinatorTest, AlertPromoIsCurrentPromoUntilDismissed) {
  CreatePromosManagerCoordinator();

  UIAlertController* alert = DisplayPostRestoreDefaultBrowserAlert();
  ASSERT_TRUE(alert);
  EXPECT_EQ(promos_manager::Promo::PostRestoreDefaultBrowserAlert,
            GetPromosManager()->CurrentPromo());

  ASSERT_EQ(2u, alert.actions.count);
  TapAlertAction(alert.actions[1]);

  EXPECT_FALSE(GetPromosManager()->CurrentPromo().has_value());
}

// Tests that a promo whose dismissal is reported while it is being displayed
// is not left as the current promo of the profile.
TEST_F(PromosManagerCoordinatorTest, PromoDismissedDuringDisplayIsNotCurrent) {
  CreatePromosManagerCoordinator();
  // Mirrors `-[BrowserModalHost showAppStoreReviewPrompt]`, which reports the
  // dismissal of its promo as soon as it is requested.
  OCMStub([mock_promos_manager_handler_ showDefaultBrowserPromo])
      .andDo(base::CallbackToBlock(base::IgnoreArgs<NSInvocation*>(
          base::BindRepeating(&PromosManager::PromoWasDismissed,
                              GetPromosManager()->AsWeakPtr()))));

  DisplayDefaultBrowserPromo();

  EXPECT_FALSE(GetPromosManager()->CurrentPromo().has_value());
}

// Tests that stopping the coordinator reports the dismissal of a promo it
// presented directly.
TEST_F(PromosManagerCoordinatorTest,
       StopReportsDismissalOfCoordinatorPresentedPromo) {
  CreatePromosManagerCoordinator();
  ASSERT_TRUE(DisplayPostRestoreDefaultBrowserAlert());
  ASSERT_EQ(promos_manager::Promo::PostRestoreDefaultBrowserAlert,
            GetPromosManager()->CurrentPromo());

  [coordinator_ stop];

  EXPECT_FALSE(GetPromosManager()->CurrentPromo().has_value());
}

// Tests that stopping the coordinator leaves a display-handler promo active, as
// display-handler promos own reporting their own dismissal.
TEST_F(PromosManagerCoordinatorTest, StopKeepsDisplayHandlerPromo) {
  CreatePromosManagerCoordinator();
  DisplayDefaultBrowserPromo();
  ASSERT_EQ(promos_manager::Promo::DefaultBrowser,
            GetPromosManager()->CurrentPromo());

  [coordinator_ stop];

  EXPECT_EQ(promos_manager::Promo::DefaultBrowser,
            GetPromosManager()->CurrentPromo());
}

// Tests that stopping the coordinator keeps a coordinator-presented promo shown
// again in another window after this coordinator's instance was dismissed.
TEST_F(PromosManagerCoordinatorTest,
       StopKeepsCoordinatorPresentedPromoDisplayedAgainInAnotherWindow) {
  CreatePromosManagerCoordinator();
  UIAlertController* alert = DisplayPostRestoreDefaultBrowserAlert();
  ASSERT_TRUE(alert);
  ASSERT_EQ(2u, alert.actions.count);
  TapAlertAction(alert.actions[1]);
  GetPromosManager()->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::PostRestoreDefaultBrowserAlert);

  [coordinator_ stop];

  EXPECT_EQ(promos_manager::Promo::PostRestoreDefaultBrowserAlert,
            GetPromosManager()->CurrentPromo());
}

// Tests that stopping a coordinator that did not display a promo keeps the
// current promo of the profile, which is displayed in another window.
TEST_F(PromosManagerCoordinatorTest, StopKeepsPromoDisplayedInAnotherWindow) {
  CreatePromosManagerCoordinator();
  GetPromosManager()->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::DefaultBrowser);

  [coordinator_ stop];

  EXPECT_EQ(promos_manager::Promo::DefaultBrowser,
            GetPromosManager()->CurrentPromo());
}

// Tests that stopping the coordinator keeps the promo displayed in another
// window when the promo displayed by the coordinator was already dismissed
// without going through the coordinator.
TEST_F(PromosManagerCoordinatorTest,
       StopKeepsOtherPromoAfterOwnPromoWasDismissed) {
  CreatePromosManagerCoordinator();
  DisplayDefaultBrowserPromo();
  GetPromosManager()->PromoWasDismissed();
  GetPromosManager()->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::WhatsNew);

  [coordinator_ stop];

  EXPECT_EQ(promos_manager::Promo::WhatsNew,
            GetPromosManager()->CurrentPromo());
}

// Tests that promo will not be displayed if another promo is already
// displayed, in any window of the profile.
TEST_F(PromosManagerCoordinatorTest,
       DisplayPromoCallbackSkipsWhenAnotherPromoIsDisplayed) {
  // Prepare UI for promo display.
  SetupUIForPromoDisplay();
  CreatePromosManagerCoordinator();

  id mock_coordinator = OCMPartialMock(coordinator_);

  // Force test promos so there at least one promo to display.
  ForceTestPromo();

  // Check that test promo will not be displayed.
  PromoDisplayData promo_display_data = {.promo = promos_manager::Promo::Test,
                                         .was_forced = true};
  OCMReject([mock_coordinator displayPromo:promo_display_data]);

  // Simulate a promo displayed in another window of the profile.
  GetPromosManager()->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::DefaultBrowser);

  [mock_coordinator displayPromoCallback];

  EXPECT_OCMOCK_VERIFY(mock_coordinator);
}

// Tests that stopping the coordinator keeps the same promo when it was already
// dismissed and later displayed again in another window.
TEST_F(PromosManagerCoordinatorTest,
       StopKeepsSamePromoDisplayedAgainInAnotherWindow) {
  CreatePromosManagerCoordinator();
  DisplayDefaultBrowserPromo();
  GetPromosManager()->PromoWasDismissed();
  GetPromosManager()->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::DefaultBrowser);

  [coordinator_ stop];

  EXPECT_EQ(promos_manager::Promo::DefaultBrowser,
            GetPromosManager()->CurrentPromo());
}

// Tests that a non-forced promo selected by `displayPromoCallback` is tracked
// as the current promo and reports dismissal to the Feature Engagement Tracker
// when its dismissal is reported.
TEST_F(PromosManagerCoordinatorTest,
       DisplayPromoCallbackNonForcedPromoReportsDismissalToTracker) {
  SetupUIForPromoDisplay();
  CreatePromosManagerCoordinator();

  GetPromosManager()->RegisterPromoForSingleDisplay(
      promos_manager::Promo::DefaultBrowser);
  EXPECT_CALL(
      *mock_tracker_,
      WouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature)))
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(
      *mock_tracker_,
      ShouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature)))
      .WillOnce(testing::Return(true));
  OCMExpect([mock_promos_manager_handler_ showDefaultBrowserPromo]);

  [coordinator_ displayPromoCallback];

  EXPECT_OCMOCK_VERIFY(mock_promos_manager_handler_);
  ASSERT_EQ(promos_manager::Promo::DefaultBrowser,
            GetPromosManager()->CurrentPromo());

  EXPECT_CALL(
      *mock_tracker_,
      Dismissed(testing::Ref(
          feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature)));
  GetPromosManager()->PromoWasDismissed();

  EXPECT_FALSE(GetPromosManager()->CurrentPromo().has_value());
}

// Tests that a promo that is not registered with the coordinator, and thus
// cannot be displayed, is not left as the current promo of the profile.
TEST_F(PromosManagerCoordinatorTest, UnregisteredPromoIsNotCurrentPromo) {
  CreatePromosManagerCoordinator();

  [coordinator_
      displayPromo:PromoDisplayData{.promo = promos_manager::Promo::Test,
                                    .was_forced = true}];

  EXPECT_FALSE(GetPromosManager()->CurrentPromo().has_value());
}

// Tests that displaying the What's New promo sends `showWhatsNewPromo` to the
// `WhatsNewCommands` handler, as What's New only reports its dismissal when it
// is shown with that command.
TEST_F(PromosManagerCoordinatorTest,
       DisplayWhatsNewPromoSendsShowWhatsNewPromoCommand) {
  CreatePromosManagerCoordinator();

  OCMExpect([mock_whats_new_handler_ showWhatsNewPromo]);
  [coordinator_
      displayPromo:PromoDisplayData{.promo = promos_manager::Promo::WhatsNew,
                                    .was_forced = true}];

  EXPECT_OCMOCK_VERIFY(mock_whats_new_handler_);
}

// TODO(crbug.com/40241101): Add unit tests for promoWasDisplayed being
// called when promo is displayed.
