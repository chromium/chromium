// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/first_run/coordinator/gemini_first_run_coordinator.h"

#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>

#import <memory>
#import <optional>

#import "base/apple/foundation_util.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/user_metrics.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/coordinator/gemini_first_run_mediator_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_view_controller.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_first_run_page_view_controller.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_lightweight_view_controller.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_capabilities_manager_factory.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_variations_service.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

constexpr char kGeminiLiveFREOutcomeHistogram[] = "IOS.Gemini.Live.FREOutcome";

}  // namespace

class GeminiFirstRunCoordinatorTest : public PlatformTest {
 public:
  GeminiFirstRunCoordinatorTest() {
    page_action_menu_feature_list_.InitAndEnableFeature(kPageActionMenu);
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
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());

    // Set a default country for the variations service.
    scoped_variations_service_.Get()->OverrideStoredPermanentCountry("us");
    ProfileIOS* personal_profile =
        profile_manager_.AddProfileWithBuilder(std::move(builder));

    browser_ = std::make_unique<TestBrowser>(personal_profile);
    browser_list_ = BrowserListFactory::GetForProfile(personal_profile);
    browser_list_->AddBrowser(browser_.get());
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());
    GeminiBrowserAgent::CreateForBrowser(
        browser_.get(), IdentityManagerFactory::GetForProfile(personal_profile),
        AuthenticationServiceFactory::GetForProfile(personal_profile),
        feature_engagement::TrackerFactory::GetForProfile(personal_profile),
        GeminiCapabilitiesManagerFactory::GetForProfile(personal_profile));

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    mock_fullscreen_handler_ = OCMProtocolMock(@protocol(FullscreenCommands));
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    mock_help_command_handler_ = OCMProtocolMock(@protocol(HelpCommands));
    id mock_scene_commands_handler = OCMProtocolMock(@protocol(SceneCommands));

    [dispatcher startDispatchingToTarget:mock_fullscreen_handler_
                             forProtocol:@protocol(FullscreenCommands)];
    [dispatcher startDispatchingToTarget:mock_gemini_handler_
                             forProtocol:@protocol(GeminiCommands)];
    [dispatcher startDispatchingToTarget:mock_help_command_handler_
                             forProtocol:@protocol(HelpCommands)];
    [dispatcher startDispatchingToTarget:mock_scene_commands_handler
                             forProtocol:@protocol(SceneCommands)];
  }

  void StartCoordinator(
      gemini::EntryPoint entry_point,
      GeminiFirstRunType first_run_type = GeminiFirstRunType::kNewUser,
      void (^completion_handler)(BOOL success) = nil) {
    base_view_controller_ = [[UIViewController alloc] init];
    scoped_window_ = std::make_unique<ScopedKeyWindow>();
    [scoped_window_->Get() setRootViewController:base_view_controller_];
    [scoped_window_->Get() makeKeyAndVisible];

    coordinator_ = [[GeminiFirstRunCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()
                    fromEntryPoint:entry_point
                      firstRunType:first_run_type
                 completionHandler:completion_handler];
    coordinator_.animatedPresentation = NO;
    [coordinator_ start];
  }

  void StartCoordinatorWithEntryPoint(gemini::EntryPoint entryPoint) {
    StartCoordinator(entryPoint);
    EXPECT_NE(base_view_controller_.presentedViewController, nil);
    [base_view_controller_.presentedViewController viewDidAppear:NO];
  }

  // Stubs `AVCaptureDevice` audio authorization status (and optionally its
  // access request result) and returns a cleanup runner that stops mocking.
  base::ScopedClosureRunner StubMicrophoneAuthorization(
      AVAuthorizationStatus status,
      std::optional<bool> request_result = std::nullopt) {
    id mock_device = OCMClassMock([AVCaptureDevice class]);
    OCMStub([mock_device authorizationStatusForMediaType:AVMediaTypeAudio])
        .andReturn(status);
    if (request_result.has_value()) {
      bool granted = *request_result;
      __block void (^mic_handler)(BOOL) = nil;
      OCMStub([mock_device
                  requestAccessForMediaType:AVMediaTypeAudio
                          completionHandler:[OCMArg checkWithBlock:^BOOL(
                                                        void (^handler)(BOOL)) {
                            mic_handler = handler;
                            return YES;
                          }]])
          .andDo(^(NSInvocation* invocation) {
            if (mic_handler) {
              mic_handler(granted);
            }
          });
    }
    return base::ScopedClosureRunner(
        base::BindOnce([](id mock) { [mock stopMocking]; }, mock_device));
  }

  // Invokes `geminiFirstRunMediator:dismissFirstRunUIWithConsent:completion:`
  // on `coordinator_` and waits for its completion result.
  std::optional<bool> DismissFirstRunUIWithConsent(bool consented) {
    base::test::TestFuture<bool> future;
    [(id<GeminiFirstRunMediatorDelegate>)coordinator_
              geminiFirstRunMediator:nil
        dismissFirstRunUIWithConsent:consented
                          completion:base::CallbackToBlock(
                                         base::BindLambdaForTesting(
                                             [&](BOOL success) {
                                               future.SetValue(success);
                                             }))];
    if (!future.Wait()) {
      return std::nullopt;
    }
    return future.Get();
  }

 protected:
  base::test::ScopedFeatureList page_action_menu_feature_list_;
  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  IOSChromeScopedTestingVariationsService scoped_variations_service_;
  TestProfileManagerIOS profile_manager_;
  std::unique_ptr<Browser> browser_;
  raw_ptr<BrowserList> browser_list_;
  UIViewController* base_view_controller_;
  GeminiFirstRunCoordinator* coordinator_;
  id mock_fullscreen_handler_;
  id mock_help_command_handler_;
  id mock_gemini_handler_;
  std::unique_ptr<ScopedKeyWindow> scoped_window_;
};

// Tests fullscreen mode not exiting when promo shows from the AI Hub entry
// point.
TEST_F(GeminiFirstRunCoordinatorTest, FullscreenNotExitedOnAIHubEntryPoint) {
  auto* tracker = static_cast<feature_engagement::test::MockTracker*>(
      feature_engagement::TrackerFactory::GetForProfile(
          browser_->GetProfile()));

  OCMReject([mock_fullscreen_handler_
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                       animated:YES]);

  EXPECT_CALL(
      *tracker,
      NotifyEvent(feature_engagement::events::kIOSPageActionMenuIPHUsed));

  StartCoordinatorWithEntryPoint(gemini::EntryPoint::AIHub);

  EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler_);
}

// Tests that starting the coordinator with kLive starts the Live FRE, showing
// only the consent step.
TEST_F(GeminiFirstRunCoordinatorTest, TestLiveFirstRunStarts) {
  StartCoordinator(gemini::EntryPoint::AIHub, GeminiFirstRunType::kLive);

  EXPECT_NE(base_view_controller_.presentedViewController, nil);

  GeminiFirstRunPageViewController* pageVC =
      base::apple::ObjCCast<GeminiFirstRunPageViewController>(
          base_view_controller_.presentedViewController);
  ASSERT_NE(pageVC, nil);
  EXPECT_EQ(1u, pageVC.childViewControllers.count);
  EXPECT_TRUE([pageVC.childViewControllers.firstObject
      isKindOfClass:[GeminiConsentViewController class]]);

  [coordinator_ stop];
}

// Tests that starting the coordinator with default NewUser configuration
// creates a GeminiLightweightViewController step.
TEST_F(GeminiFirstRunCoordinatorTest, TestLightweightFirstRunStarts) {
  StartCoordinatorWithEntryPoint(gemini::EntryPoint::AIHub);

  GeminiFirstRunPageViewController* pageVC =
      base::apple::ObjCCast<GeminiFirstRunPageViewController>(
          base_view_controller_.presentedViewController);
  ASSERT_NE(pageVC, nil);
  ASSERT_EQ(1u, pageVC.childViewControllers.count);
  EXPECT_TRUE([pageVC.childViewControllers.firstObject
      isKindOfClass:[GeminiLightweightViewController class]]);

  [coordinator_ stop];
}

// Tests that stopping the coordinator with a completion handler that
// deallocates the coordinator synchronously does not crash.
TEST_F(GeminiFirstRunCoordinatorTest, SynchronousDeallocOnStopDoesNotCrash) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(kGeminiCoordinatorTeardownFix);

  base_view_controller_ = [[UIViewController alloc] init];
  scoped_window_ = std::make_unique<ScopedKeyWindow>();
  [scoped_window_->Get() setRootViewController:base_view_controller_];
  [scoped_window_->Get() makeKeyAndVisible];

  __block GeminiFirstRunCoordinator* localCoordinator =
      [[GeminiFirstRunCoordinator alloc]
          initWithBaseViewController:base_view_controller_
                             browser:browser_.get()
                      fromEntryPoint:gemini::EntryPoint::AIHub
                        firstRunType:GeminiFirstRunType::kNewUser
                   completionHandler:^(BOOL success) {
                     localCoordinator = nil;
                   }];
  localCoordinator.animatedPresentation = NO;
  [localCoordinator start];

  EXPECT_NE(base_view_controller_.presentedViewController, nil);

  [localCoordinator stopWithCompletion:nil];
  EXPECT_EQ(localCoordinator, nil);
}

// Tests that the page action menu IPH is not presented after the first run.
TEST_F(GeminiFirstRunCoordinatorTest, TestPageActionMenuIPHNotPresented) {
  OCMReject([mock_help_command_handler_
      presentInProductHelpWithType:InProductHelpType::kPageActionMenu]);

  StartCoordinatorWithEntryPoint(gemini::EntryPoint::OverflowMenu);
  [coordinator_ stop];

  EXPECT_OCMOCK_VERIFY(mock_help_command_handler_);
}

// Tests that geminiFirstRunMediator:dismissFirstRunUIWithConsent:completion:
// for kLive when user consented and microphone permission is granted logs
// kSuccess and invokes completion with YES.
TEST_F(GeminiFirstRunCoordinatorTest,
       TestDismissGeminiFirstRunUI_LiveConsented_MicGranted) {
  base::HistogramTester histogram_tester;
  ProfileIOS* profile = browser_->GetProfile();
  profile->GetPrefs()->SetBoolean(prefs::kIOSGeminiLiveMicrophoneSetting, true);

  base::ScopedClosureRunner stop_mocking =
      StubMicrophoneAuthorization(AVAuthorizationStatusAuthorized);

  StartCoordinator(gemini::EntryPoint::AIHub, GeminiFirstRunType::kLive);

  std::optional<bool> result = DismissFirstRunUIWithConsent(true);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(*result);
  histogram_tester.ExpectUniqueSample(kGeminiLiveFREOutcomeHistogram,
                                      IOSGeminiLiveFREOutcome::kSuccess, 1);
  [coordinator_ stop];
}

// Tests that geminiFirstRunMediator:dismissFirstRunUIWithConsent:completion:
// for kLive when user consented and microphone permission is denied logs
// kDeniedOSMicPermission and invokes completion with NO.
TEST_F(GeminiFirstRunCoordinatorTest,
       TestDismissGeminiFirstRunUI_LiveConsented_MicDenied) {
  base::HistogramTester histogram_tester;

  base::ScopedClosureRunner stop_mocking = StubMicrophoneAuthorization(
      AVAuthorizationStatusNotDetermined, /*request_result=*/false);

  StartCoordinator(gemini::EntryPoint::AIHub, GeminiFirstRunType::kLive);

  std::optional<bool> result = DismissFirstRunUIWithConsent(true);
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(*result);
  histogram_tester.ExpectUniqueSample(
      kGeminiLiveFREOutcomeHistogram,
      IOSGeminiLiveFREOutcome::kDeniedOSMicPermission, 1);

  [coordinator_ stop];
  coordinator_ = nil;
}

// Tests that stopping the coordinator while the microphone permission request
// is pending invokes the completion handler exactly once with NO.
TEST_F(GeminiFirstRunCoordinatorTest, TestStopWhileLiveMicPermissionPending) {
  base::ScopedClosureRunner stop_mocking =
      StubMicrophoneAuthorization(AVAuthorizationStatusNotDetermined);

  __block int fre_completion_call_count = 0;
  __block bool fre_completion_success = true;
  StartCoordinator(gemini::EntryPoint::AIHub, GeminiFirstRunType::kLive,
                   ^(BOOL success) {
                     fre_completion_call_count++;
                     fre_completion_success = success;
                   });

  __block int consent_completion_call_count = 0;
  __block bool consent_completion_success = true;
  [(id<GeminiFirstRunMediatorDelegate>)coordinator_
            geminiFirstRunMediator:nil
      dismissFirstRunUIWithConsent:YES
                        completion:^(BOOL success) {
                          consent_completion_call_count++;
                          consent_completion_success = success;
                        }];

  EXPECT_EQ(0, consent_completion_call_count);
  EXPECT_EQ(0, fre_completion_call_count);

  [coordinator_ stop];
  coordinator_ = nil;

  EXPECT_EQ(1, consent_completion_call_count);
  EXPECT_FALSE(consent_completion_success);
  EXPECT_EQ(1, fre_completion_call_count);
  EXPECT_FALSE(fre_completion_success);
}

// Tests presentationControllerDidDismiss: for kLive flow.
TEST_F(GeminiFirstRunCoordinatorTest, TestPresentationControllerDidDismiss) {
  base::HistogramTester histogram_tester;
  __block int completion_call_count = 0;
  __block bool completion_success = true;
  StartCoordinator(gemini::EntryPoint::AIHub, GeminiFirstRunType::kLive,
                   ^(BOOL success) {
                     completion_call_count++;
                     completion_success = success;
                   });

  UIPresentationController* presentationController =
      base_view_controller_.presentedViewController.presentationController;
  [(id<UISheetPresentationControllerDelegate>)coordinator_
      presentationControllerDidDismiss:presentationController];
  EXPECT_EQ(1, completion_call_count);
  EXPECT_FALSE(completion_success);
  histogram_tester.ExpectUniqueSample(
      kGeminiLiveFREOutcomeHistogram,
      IOSGeminiLiveFREOutcome::kDismissedOnConsent, 1);
  [coordinator_ stop];
  EXPECT_EQ(1, completion_call_count);
}

// Tests that dismissGeminiFlowForLinkClick for kLive flow logs kLinkClick
// outcome.
TEST_F(GeminiFirstRunCoordinatorTest,
       TestDismissGeminiFlowForLinkClickLogsLinkClickOutcomeForLive) {
  base::HistogramTester histogram_tester;
  StartCoordinator(gemini::EntryPoint::AIHub, GeminiFirstRunType::kLive);

  OCMExpect(
      [mock_gemini_handler_ dismissGeminiFlowWithCompletion:[OCMArg any]]);
  [(id<GeminiFirstRunMediatorDelegate>)
          coordinator_ dismissGeminiFlowForLinkClick];

  histogram_tester.ExpectUniqueSample(kGeminiLiveFREOutcomeHistogram,
                                      IOSGeminiLiveFREOutcome::kLinkClick, 1);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
  [coordinator_ stop];
}

// Tests that starting the coordinator with kActor records the Actor FRE shown
// user action and does not record the standard FRE shown user action.
TEST_F(GeminiFirstRunCoordinatorTest, TestActorFirstRunStartsRecordsShown) {
  base::UserActionTester user_action_tester;
  base::test::TestFuture<void> shown_action_future;
  base::ActionCallback action_callback = base::BindLambdaForTesting(
      [&](const std::string& action, base::TimeTicks) {
        if (action == "MobileGeminiActorFREShown" &&
            !shown_action_future.IsReady()) {
          shown_action_future.SetValue();
        }
      });
  base::AddActionCallback(action_callback);
  base::ScopedClosureRunner remove_callback(
      base::BindOnce(&base::RemoveActionCallback, action_callback));

  StartCoordinator(gemini::EntryPoint::AIHub, GeminiFirstRunType::kActor);

  EXPECT_TRUE(shown_action_future.Wait());
  EXPECT_EQ(1, user_action_tester.GetActionCount("MobileGeminiActorFREShown"));
  EXPECT_EQ(0, user_action_tester.GetActionCount("MobileGeminiFREShown"));
  [coordinator_ stop];
}
