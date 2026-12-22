// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_entry_flow_coordinator.h"

#import <memory>
#import <utility>
#import <vector>

#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/types/expected.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_coordinator.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_coordinator_delegate.h"
#import "ios/chrome/browser/authentication/account_menu/public/account_menu_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/do_nothing_continuation.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_context_style.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/fake_gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_capabilities_manager_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_variations_service.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

class GeminiEntryFlowCoordinatorTest : public PlatformTest {
 public:
  GeminiEntryFlowCoordinatorTest() {
    feature_list_.InitAndEnableFeature(kPageActionMenu);

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        GeminiServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<FakeGeminiService>));

    scoped_variations_service_.Get()->OverrideStoredPermanentCountry("us");
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    gemini::UpdateUserConsentPrefs(true, profile_->GetPrefs());
    fake_gemini_service_ = static_cast<FakeGeminiService*>(
        GeminiServiceFactory::GetForProfile(profile_));
    auth_service_ = AuthenticationServiceFactory::GetForProfile(profile_);

    browser_ = std::make_unique<TestBrowser>(profile_);
    BrowserListFactory::GetForProfile(profile_)->AddBrowser(browser_.get());
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());
    GeminiBrowserAgent::CreateForBrowser(
        browser_.get(), IdentityManagerFactory::GetForProfile(profile_.get()),
        AuthenticationServiceFactory::GetForProfile(profile_.get()),
        feature_engagement::TrackerFactory::GetForProfile(profile_.get()),
        GeminiCapabilitiesManagerFactory::GetForProfile(profile_.get()));

    root_view_controller_ = [[UIViewController alloc] init];
    scoped_key_window_.Get().rootViewController = root_view_controller_;
    [scoped_key_window_.Get() makeKeyAndVisible];

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    mock_snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));
    [dispatcher startDispatchingToTarget:mock_snackbar_handler_
                             forProtocol:@protocol(SnackbarCommands)];
    [dispatcher
        startDispatchingToTarget:OCMProtocolMock(@protocol(GeminiCommands))
                     forProtocol:@protocol(GeminiCommands)];
    [dispatcher
        startDispatchingToTarget:OCMProtocolMock(@protocol(HelpCommands))
                     forProtocol:@protocol(HelpCommands)];
    [dispatcher
        startDispatchingToTarget:OCMProtocolMock(@protocol(SceneCommands))
                     forProtocol:@protocol(SceneCommands)];

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state_ = web_state.get();
    web_state_->SetBrowserState(profile_);
    web_state_->WasShown();
    web_state_->SetCurrentURL(GURL("https://www.google.com"));
    web_state_->SetContentsMimeType("text/html");
    GeminiTabHelper::CreateForWebState(web_state_);
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
  }

  ~GeminiEntryFlowCoordinatorTest() override {
    [coordinator_ stop];
    coordinator_ = nil;
    for (auto it = class_mocks_.rbegin(); it != class_mocks_.rend(); ++it) {
      [*it stopMocking];
    }
    class_mocks_.clear();
    web_state_ = nullptr;
    BrowserListFactory::GetForProfile(profile_)->RemoveBrowser(browser_.get());
    browser_.reset();
    auth_service_ = nullptr;
    fake_gemini_service_ = nullptr;
    profile_ = nullptr;
  }

  // Adds `identity` to the device and IdentityManager without signing in.
  void AddAccountOnDevice(id<SystemIdentity> identity) {
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    if (!system_identity_manager->ContainsIdentity(identity)) {
      system_identity_manager->AddIdentity(identity);
    }

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_);
    signin::AccountAvailabilityOptionsBuilder builder;
    builder.WithGaiaId(identity.gaiaId);
    signin::MakeAccountAvailable(
        identity_manager,
        builder.Build(base::SysNSStringToUTF8(identity.userEmail)));
  }

  void SignIn(id<SystemIdentity> identity) {
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    if (!system_identity_manager->ContainsIdentity(identity)) {
      system_identity_manager->AddIdentity(identity);
    }

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_);
    signin::AccountAvailabilityOptionsBuilder builder;
    builder.WithGaiaId(identity.gaiaId)
        .AsPrimary(signin::ConsentLevel::kSignin);
    signin::MakeAccountAvailable(
        identity_manager,
        builder.Build(base::SysNSStringToUTF8(identity.userEmail)));

    if ([identity.userEmail hasSuffix:@"@google.com"] ||
        [identity.userEmail hasSuffix:@"@foo.com"]) {
      CoreAccountInfo account_info = identity_manager->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
      signin::SimulateSuccessfulFetchOfAccountInfo(
          identity_manager, account_info.account_id,
          base::SysNSStringToUTF8(identity.userEmail), identity.gaiaId,
          "foo.com", "Full Name", "Given Name", "en", "http://picture");
    }

    auth_service_->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
  }

  // Creates and starts `coordinator_` for `startup_state`.
  void StartCoordinator(GeminiStartupState* startup_state) {
    coordinator_ = [[GeminiEntryFlowCoordinator alloc]
        initWithBaseViewController:root_view_controller_
                           browser:browser_.get()
                      startupState:startup_state
          showSnackbarOnCompletion:YES
                        completion:^(GeminiEntryFlowResult result) {
                          flow_result_ = result;
                          flow_completed_ = true;
                        }];
    [coordinator_ start];
  }

  // Expects `mock_snackbar_handler_` to display a snackbar with `message_id`.
  void ExpectSnackbarWithMessageID(int message_id) {
    NSString* expected_title = l10n_util::GetNSString(message_id);
    OCMExpect([mock_snackbar_handler_
        showSnackbarMessage:[OCMArg checkWithBlock:^BOOL(
                                        SnackbarMessage* message) {
          return [message.title isEqualToString:expected_title];
        }]]);
  }

  // Tracks an `OCMClassMock` so `stopMocking` always runs during fixture
  // teardown even if a fatal `ASSERT_*` aborts a test early.
  id TrackClassMock(id mock) {
    class_mocks_.push_back(mock);
    return mock;
  }

  // Sets up a `SigninCoordinator` class mock expecting the consistency promo
  // sign-in coordinator with `kGeminiMagicStackTip`, capturing its completion
  // callback into `*out_completion`. Automatically stopped in fixture teardown.
  SigninCoordinator* ExpectConsistencyPromoSignIn(
      __strong SigninCoordinatorCompletionCallback* out_completion) {
    id signin_coordinator_class_mock =
        TrackClassMock(OCMClassMock([SigninCoordinator class]));
    OCMExpect(
        [signin_coordinator_class_mock
            consistencyPromoSigninCoordinatorWithBaseViewController:
                root_view_controller_
                                                            browser:browser_
                                                                        .get()
                                                       contextStyle:
                                                           SigninContextStyle::
                                                               kDefault
                                                        accessPoint:
                                                            signin_metrics::
                                                                AccessPoint::
                                                                    kGeminiMagicStackTip
                                                     prefilledEmail:nil
                                               confirmChangeProfile:nil
                                               prepareChangeProfile:nil
                                               continuationProvider:
                                                   DoNothingContinuationProvider()])
        .ignoringNonObjectArgs()
        .andDo(^(NSInvocation* invocation) {
          signin_metrics::AccessPoint access_point;
          [invocation getArgument:&access_point atIndex:5];
          EXPECT_EQ(signin_metrics::AccessPoint::kGeminiMagicStackTip,
                    access_point);
        })
        .andReturn(signin_coordinator_class_mock);

    SigninCoordinator* signin_coordinator = signin_coordinator_class_mock;
    OCMExpect([signin_coordinator
        setSigninCompletion:[OCMArg checkWithBlock:^BOOL(
                                        SigninCoordinatorCompletionCallback
                                            completion) {
          *out_completion = [completion copy];
          return YES;
        }]]);
    OCMExpect([signin_coordinator start]);
    return signin_coordinator;
  }

  // Sets up a `SigninCoordinator` class mock expecting the instant sign-in
  // coordinator with `kGeminiMagicStackTip`, capturing its completion callback
  // into `*out_completion`. Automatically stopped in fixture teardown.
  SigninCoordinator* ExpectInstantSignIn(
      __strong SigninCoordinatorCompletionCallback* out_completion) {
    id signin_coordinator_class_mock =
        TrackClassMock(OCMClassMock([SigninCoordinator class]));
    OCMExpect(
        [signin_coordinator_class_mock
            instantSigninCoordinatorWithBaseViewController:root_view_controller_
                                                   browser:browser_.get()
                                                  identity:nil
                                              contextStyle:SigninContextStyle::
                                                               kDefault
                                               accessPoint:
                                                   signin_metrics::AccessPoint::
                                                       kGeminiMagicStackTip
                                               promoAction:
                                                   signin_metrics::PromoAction::
                                                       PROMO_ACTION_NO_SIGNIN_PROMO
                                      continuationProvider:
                                          DoNothingContinuationProvider()])
        .ignoringNonObjectArgs()
        .andDo(^(NSInvocation* invocation) {
          signin_metrics::AccessPoint access_point;
          [invocation getArgument:&access_point atIndex:6];
          EXPECT_EQ(signin_metrics::AccessPoint::kGeminiMagicStackTip,
                    access_point);
        })
        .andReturn(signin_coordinator_class_mock);

    SigninCoordinator* signin_coordinator = signin_coordinator_class_mock;
    OCMExpect([signin_coordinator
        setSigninCompletion:[OCMArg checkWithBlock:^BOOL(
                                        SigninCoordinatorCompletionCallback
                                            completion) {
          *out_completion = [completion copy];
          return YES;
        }]]);
    OCMExpect([signin_coordinator start]);
    return signin_coordinator;
  }

  // Sets up an `AccountMenuCoordinator` class mock expecting presentation and
  // captures its delegate into `*out_delegate`. Automatically stopped in
  // fixture teardown.
  AccountMenuCoordinator* ExpectAccountMenuPresentation(
      __strong id<AccountMenuCoordinatorDelegate>* out_delegate) {
    AccountMenuCoordinator* account_menu_mock =
        TrackClassMock(OCMClassMock([AccountMenuCoordinator class]));
    OCMExpect([((id)account_menu_mock) alloc]).andReturn(account_menu_mock);
    OCMExpect(
        [account_menu_mock
            initWithBaseViewController:root_view_controller_
                               browser:browser_.get()
                            anchorView:[OCMArg any]
                           accessPoint:AccountMenuAccessPoint::kGeminiEntryFlow
                                   URL:GURL()])
        .ignoringNonObjectArgs()
        .andReturn(account_menu_mock);
    OCMExpect([account_menu_mock
        setDelegate:[OCMArg checkWithBlock:^BOOL(
                                id<AccountMenuCoordinatorDelegate> delegate) {
          *out_delegate = delegate;
          return YES;
        }]]);
    OCMExpect([account_menu_mock start]);
    return account_menu_mock;
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  IOSChromeScopedTestingVariationsService scoped_variations_service_;
  base::test::ScopedFeatureList feature_list_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<FakeGeminiService> fake_gemini_service_ = nullptr;
  raw_ptr<AuthenticationService> auth_service_ = nullptr;
  raw_ptr<web::FakeWebState> web_state_ = nullptr;
  UIViewController* root_view_controller_;
  ScopedKeyWindow scoped_key_window_;
  id mock_snackbar_handler_;
  GeminiEntryFlowCoordinator* coordinator_;
  std::vector<id> class_mocks_;
  GeminiEntryFlowResult flow_result_ = kGeminiEntryFlowResultUnknown;
  bool flow_completed_ = false;
};

// Tests that when policy check is pending during cold start, evaluation awaits
// policy check completion before routing.
TEST_F(GeminiEntryFlowCoordinatorTest, ColdStartPolicyCheckPending) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(true);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        flow_completed_ = true;
                      }];

  [coordinator_ start];

  // While policy check is pending, flow has not completed yet.
  EXPECT_FALSE(flow_completed_);

  // Simulate policy check completion.
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);
  fake_gemini_service_->SetIsEligible(true);

  // Evaluation completes with success once policy check completes.
  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultSuccess, flow_result_);
  EXPECT_FALSE(startup_state.isFirstSession);
}

// Tests that intermediate capability updates while the policy check is
// still pending do not cause re-entrant routing or complete prematurely.
TEST_F(GeminiEntryFlowCoordinatorTest,
       IntermediateUpdateWhilePolicyCheckPendingDoesNotComplete) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(true);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        flow_completed_ = true;
                      }];

  [coordinator_ start];

  EXPECT_FALSE(flow_completed_);

  // Trigger an intermediate eligibility change (e.g. from account capability
  // update) while the enterprise check is still pending.
  fake_gemini_service_->SetIsEligible(false);

  // The coordinator should ignore the intermediate change while pending and
  // not complete.
  EXPECT_FALSE(flow_completed_);

  // Now resolve the enterprise policy check.
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultSuccess, flow_result_);
}

// Test that a signed-in eligible user completes the entry flow successfully.
TEST_F(GeminiEntryFlowCoordinatorTest, ColdStartSignedInEligible) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        flow_completed_ = true;
                      }];

  base::HistogramTester histogram_tester;
  [coordinator_ start];

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultSuccess, flow_result_);
  EXPECT_FALSE(startup_state.isFirstSession);
  histogram_tester.ExpectUniqueSample(
      kGeminiInvocationPageTypeHistogram,
      IOSGeminiInvocationPageType::kExtractableWebPage, 1);
}

// Test that invoking the entry flow with no active WebState completes with
// kGeminiEntryFlowResultPageIneligible.
TEST_F(GeminiEntryFlowCoordinatorTest, NoActiveWebState) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);

  web_state_ = nullptr;
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        flow_completed_ = true;
                      }];

  [coordinator_ start];

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultPageIneligible, flow_result_);
}

// Tests that when the user has not consented to Gemini, the First Run
// coordinator is started instead of immediately completing the entry flow.
TEST_F(GeminiEntryFlowCoordinatorTest, FirstRunStartedWhenNoConsent) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  gemini::UpdateUserConsentPrefs(false, profile_->GetPrefs());
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        flow_completed_ = true;
                      }];

  [coordinator_ start];

  EXPECT_FALSE(flow_completed_);
  EXPECT_TRUE(startup_state.isFirstSession);
  EXPECT_NE(nil, root_view_controller_.presentedViewController);

  [coordinator_ stop];
  coordinator_ = nil;
  // Stopping the flow while the First Run is presented reports a cancellation.
  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultCancelled, flow_result_);
}

// Tests that an account ineligible due to enterprise policy completes with
// kGeminiEntryFlowResultAccountIneligibleByEnterprise.
TEST_F(GeminiEntryFlowCoordinatorTest, ColdStartAccountIneligibleEnterprise) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);

  gemini::IneligibilityReasons reasons;
  reasons.chrome_enterprise = true;
  fake_gemini_service_->SetIneligibilityReasons(reasons);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        flow_completed_ = true;
                      }];

  [coordinator_ start];

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultAccountIneligibleByEnterprise, flow_result_);
}

// Tests that an account ineligible due to account capability restriction
// completes with `kGeminiEntryFlowResultAccountCapabilityRestricted`.
TEST_F(GeminiEntryFlowCoordinatorTest, ColdStartAccountIneligibleNormal) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);

  gemini::IneligibilityReasons reasons;
  reasons.account_capability = true;
  fake_gemini_service_->SetIneligibilityReasons(reasons);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  StartCoordinator(startup_state);

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultAccountCapabilityRestricted, flow_result_);
}

// Tests that a signed-out `MagicStackTip` flow with accounts on device presents
// the consistency promo sign-in bottom sheet and completes with
// `kGeminiEntryFlowResultCancelled` if cancelled.
TEST_F(GeminiEntryFlowCoordinatorTest,
       MagicStackTipSignedOutUsesConsistencyPromoSignIn) {
  AddAccountOnDevice([FakeSystemIdentity fakeIdentity1]);

  SigninCoordinatorCompletionCallback signin_completion = nil;
  SigninCoordinator* signin_coordinator =
      ExpectConsistencyPromoSignIn(&signin_completion);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::MagicStackTip];

  StartCoordinator(startup_state);

  EXPECT_FALSE(flow_completed_);
  ASSERT_TRUE(signin_completion);

  OCMExpect([signin_coordinator stop]);
  signin_completion(signin_coordinator,
                    base::unexpected(SigninCoordinatorResultCanceledByUser));

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultCancelled, flow_result_);
  EXPECT_OCMOCK_VERIFY((id)signin_coordinator);
}

// Tests that a signed-out `MagicStackTip` flow with no accounts on device falls
// back to the instant sign-in coordinator without History Sync.
TEST_F(GeminiEntryFlowCoordinatorTest,
       MagicStackTipSignedOutWithoutAccountsUsesInstantSignIn) {
  SigninCoordinatorCompletionCallback signin_completion = nil;
  SigninCoordinator* signin_coordinator =
      ExpectInstantSignIn(&signin_completion);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::MagicStackTip];

  StartCoordinator(startup_state);

  ASSERT_TRUE(signin_completion);
  OCMExpect([signin_coordinator stop]);
  signin_completion(signin_coordinator,
                    base::unexpected(SigninCoordinatorResultCanceledByUser));

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultCancelled, flow_result_);
  EXPECT_OCMOCK_VERIFY((id)signin_coordinator);
}

// Tests that signing into an account with `can_use_gemini_in_chrome = false`
// from `MagicStackTip` shows the ineligible account snackbar, presents the
// account menu, and returns
// `kGeminiEntryFlowResultAccountCapabilityRestricted` after dismissal.
TEST_F(
    GeminiEntryFlowCoordinatorTest,
    MagicStackTipSignsIntoCapabilityRestrictedAccountShowsSnackbarAndReturnsRestricted) {
  id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1];
  AddAccountOnDevice(identity);

  SigninCoordinatorCompletionCallback signin_completion = nil;
  SigninCoordinator* signin_coordinator =
      ExpectConsistencyPromoSignIn(&signin_completion);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::MagicStackTip];

  StartCoordinator(startup_state);
  ASSERT_TRUE(signin_completion);

  id<AccountMenuCoordinatorDelegate> account_menu_delegate = nil;
  AccountMenuCoordinator* account_menu_mock =
      ExpectAccountMenuPresentation(&account_menu_delegate);
  ExpectSnackbarWithMessageID(IDS_IOS_AI_HUB_INELIGIBLE_ACCOUNT_SNACKBAR);
  OCMExpect([signin_coordinator stop]);

  // Simulate signing into a capability-restricted account.
  SignIn(identity);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);
  gemini::IneligibilityReasons reasons;
  reasons.account_capability = true;
  fake_gemini_service_->SetIneligibilityReasons(reasons);
  signin_completion(signin_coordinator, identity);

  EXPECT_FALSE(flow_completed_);
  ASSERT_TRUE(account_menu_delegate);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
  EXPECT_OCMOCK_VERIFY((id)signin_coordinator);
  EXPECT_OCMOCK_VERIFY((id)account_menu_mock);

  // Dismiss the account menu while still on the restricted account.
  OCMExpect([account_menu_mock stop]);
  [account_menu_delegate
      accountMenuCoordinatorWantsToBeStopped:account_menu_mock];

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultAccountCapabilityRestricted, flow_result_);
  EXPECT_OCMOCK_VERIFY((id)account_menu_mock);
}

// Tests that switching accounts via `AccountMenuCoordinator` from a capability-
// restricted account to an eligible account continues and completes the entry
// flow.
TEST_F(GeminiEntryFlowCoordinatorTest,
       MagicStackTipAccountSwitchFromRestrictedToEligibleCompletesFlow) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);
  gemini::IneligibilityReasons reasons;
  reasons.account_capability = true;
  fake_gemini_service_->SetIneligibilityReasons(reasons);

  id<AccountMenuCoordinatorDelegate> account_menu_delegate = nil;
  AccountMenuCoordinator* account_menu_mock =
      ExpectAccountMenuPresentation(&account_menu_delegate);
  ExpectSnackbarWithMessageID(IDS_IOS_AI_HUB_INELIGIBLE_ACCOUNT_SNACKBAR);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::MagicStackTip];

  StartCoordinator(startup_state);

  EXPECT_FALSE(flow_completed_);
  ASSERT_TRUE(account_menu_delegate);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
  EXPECT_OCMOCK_VERIFY((id)account_menu_mock);

  // Simulate switching to an eligible account before dismissing account menu.
  fake_gemini_service_->SetIsEligible(true);
  OCMExpect([account_menu_mock stop]);
  [account_menu_delegate
      accountMenuCoordinatorWantsToBeStopped:account_menu_mock];

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultSuccess, flow_result_);
  EXPECT_OCMOCK_VERIFY((id)account_menu_mock);
}

// Tests that dismissing `AccountMenuCoordinator` while still workspace-
// ineligible finishes with `kGeminiEntryFlowResultAccountIneligibleByGemini`.
TEST_F(GeminiEntryFlowCoordinatorTest,
       MagicStackTipWorkspaceIneligibleDismissalReturnsIneligibleByGemini) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);
  gemini::IneligibilityReasons reasons;
  reasons.workspace = true;
  fake_gemini_service_->SetIneligibilityReasons(reasons);

  id<AccountMenuCoordinatorDelegate> account_menu_delegate = nil;
  AccountMenuCoordinator* account_menu_mock =
      ExpectAccountMenuPresentation(&account_menu_delegate);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::MagicStackTip];

  StartCoordinator(startup_state);
  ASSERT_TRUE(account_menu_delegate);

  OCMExpect([account_menu_mock stop]);
  [account_menu_delegate
      accountMenuCoordinatorWantsToBeStopped:account_menu_mock];

  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultAccountIneligibleByGemini, flow_result_);
  EXPECT_OCMOCK_VERIFY((id)account_menu_mock);
}

// Tests that stopping the flow while the policy check is pending reports a
// cancellation once, and that the later policy check result is not routed.
TEST_F(GeminiEntryFlowCoordinatorTest, StopWhilePolicyCheckPending) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(true);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  __block int completion_count = 0;
  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        ++completion_count;
                      }];

  [coordinator_ start];
  EXPECT_EQ(0, completion_count);

  [coordinator_ stop];
  EXPECT_EQ(1, completion_count);
  EXPECT_EQ(kGeminiEntryFlowResultCancelled, flow_result_);

  // An ineligible result would show a snackbar if it were still routed.
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);
  gemini::IneligibilityReasons reasons;
  reasons.account_capability = true;
  fake_gemini_service_->SetIneligibilityReasons(reasons);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);

  EXPECT_EQ(1, completion_count);
  EXPECT_EQ(kGeminiEntryFlowResultCancelled, flow_result_);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

// Tests that stopping a flow that already reported a result does not report
// again.
TEST_F(GeminiEntryFlowCoordinatorTest, StopAfterCompletionDoesNotReport) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  __block int completion_count = 0;
  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        ++completion_count;
                      }];

  [coordinator_ start];
  EXPECT_EQ(1, completion_count);
  EXPECT_EQ(kGeminiEntryFlowResultSuccess, flow_result_);

  [coordinator_ stop];
  EXPECT_EQ(1, completion_count);
  EXPECT_EQ(kGeminiEntryFlowResultSuccess, flow_result_);
}

// Tests that `-stopWithCompletion:` runs its completion when no first run UI
// is presented, and reports a cancellation.
TEST_F(GeminiEntryFlowCoordinatorTest, StopWithCompletionRunsCompletion) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(true);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        flow_completed_ = true;
                      }];

  [coordinator_ start];
  EXPECT_FALSE(flow_completed_);

  __block bool stop_completion_called = false;
  [coordinator_ stopWithCompletion:^{
    stop_completion_called = true;
  }];
  EXPECT_TRUE(stop_completion_called);
  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultCancelled, flow_result_);
}

// Tests that `-stopWithCompletion:` reports a cancellation right away while the
// First Run is presented, and runs its completion once the First Run is
// dismissed.
TEST_F(GeminiEntryFlowCoordinatorTest, StopWithCompletionWaitsForFirstRun) {
  SignIn([FakeSystemIdentity fakeIdentity1]);
  gemini::UpdateUserConsentPrefs(false, profile_->GetPrefs());
  fake_gemini_service_->SetIsEligible(true);
  fake_gemini_service_->SetWorkspacePolicyCheckPending(false);

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ExternalAppStoreEvent];

  coordinator_ = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                    startupState:startup_state
        showSnackbarOnCompletion:YES
                      completion:^(GeminiEntryFlowResult result) {
                        flow_result_ = result;
                        flow_completed_ = true;
                      }];

  [coordinator_ start];
  ASSERT_NE(nil, root_view_controller_.presentedViewController);

  __block bool stop_completion_called = false;
  [coordinator_ stopWithCompletion:^{
    stop_completion_called = true;
  }];
  EXPECT_TRUE(flow_completed_);
  EXPECT_EQ(kGeminiEntryFlowResultCancelled, flow_result_);

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return stop_completion_called;
      }));
  EXPECT_EQ(nil, root_view_controller_.presentedViewController);
}

// Tests that `AppSwitcherAISummarizationV2` presents sign-in with the
// dedicated `kAppSwitcherAISummarizationV2` access point when signed out.
TEST_F(GeminiEntryFlowCoordinatorTest,
       AppSwitcherV2UsesDedicatedSigninAccessPoint) {
  constexpr auto expected_access_point =
      signin_metrics::AccessPoint::kAppSwitcherAISummarizationV2;
  constexpr auto expected_promo_action =
      signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO;
  id signin_coordinator_class_mock =
      TrackClassMock(OCMClassMock([SigninCoordinator class]));
  OCMExpect(
      [signin_coordinator_class_mock
          signinAndHistorySyncCoordinatorWithBaseViewController:
              root_view_controller_
                                                        browser:browser_.get()
                                                   contextStyle:
                                                       SigninContextStyle::
                                                           kDefault
                                                    accessPoint:
                                                        expected_access_point
                                                    promoAction:
                                                        expected_promo_action
                                            optionalHistorySync:YES
                                                fullscreenPromo:NO
                                           continuationProvider:
                                               DoNothingContinuationProvider()])
      .ignoringNonObjectArgs()
      .andDo(^(NSInvocation* invocation) {
        signin_metrics::AccessPoint access_point;
        [invocation getArgument:&access_point atIndex:5];
        EXPECT_EQ(expected_access_point, access_point);
      })
      .andReturn(signin_coordinator_class_mock);
  SigninCoordinator* signin_coordinator = signin_coordinator_class_mock;
  OCMExpect([signin_coordinator setSigninCompletion:[OCMArg any]]);
  OCMExpect([signin_coordinator start]);
  OCMExpect([signin_coordinator stop]);

  StartCoordinator([[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::AppSwitcherAISummarizationV2]);
  [coordinator_ stop];
  coordinator_ = nil;
  EXPECT_OCMOCK_VERIFY(signin_coordinator_class_mock);
}

}  // namespace
