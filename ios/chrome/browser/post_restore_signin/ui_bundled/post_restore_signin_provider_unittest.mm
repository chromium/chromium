// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/post_restore_signin/ui_bundled/post_restore_signin_provider.h"

#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/signin/public/base/signin_switches.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/post_restore_signin/ui_bundled/metrics.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/show_signin_command.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/signin_util.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {
const char kFakePreRestoreAccountEmail[] = "person@example.org";
const char kFakePreRestoreAccountGaiaId[] = "fake_gaia";
const char kFakePreRestoreAccountGivenName[] = "Given";
const char kFakePreRestoreAccountFullName[] = "Full Name";
}  // namespace

// Tests the PostRestoreSignInProvider.
class PostRestoreSignInProviderTest : public PlatformTest {
 public:
  explicit PostRestoreSignInProviderTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    pref_service_ = profile_->GetPrefs();
    auth_service_ = AuthenticationServiceFactory::GetForProfile(profile_);

    SetFakePreRestoreAccountInfo();
    RecreateProvider();
  }

  void TearDown() override {
    provider_ = nil;
    mock_scene_sign_in_handler_ = nil;
    auth_service_ = nullptr;
    pref_service_ = nullptr;
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  void RecreateProvider() {
    provider_ = [[PostRestoreSignInProvider alloc]
        initWithAuthenticationService:auth_service_
                      identityManager:IdentityManagerFactory::GetForProfile(
                                          profile_)
                          prefService:pref_service_];
  }

  void SetFakePreRestoreAccountInfo(bool history_sync_enabled = false) {
    AccountInfo account_info =
        AccountInfo::Builder(GaiaId(kFakePreRestoreAccountGaiaId),
                             kFakePreRestoreAccountEmail)
            .SetGivenName(kFakePreRestoreAccountGivenName)
            .SetFullName(kFakePreRestoreAccountFullName)
            .Build();
    StorePreRestoreIdentity(pref_service_, account_info, history_sync_enabled);
  }

  void ClearUserName() {
    AccountInfo account_info =
        AccountInfo::Builder(GaiaId(kFakePreRestoreAccountGaiaId),
                             kFakePreRestoreAccountEmail)
            .Build();
    StorePreRestoreIdentity(pref_service_, account_info,
                            /*history_sync_enabled=*/false);
    // Reinstantiate a provider so that it picks up the changes.
    RecreateProvider();
  }

  void SetupMockHandler() {
    mock_scene_sign_in_handler_ =
        OCMProtocolMock(@protocol(SceneSignInCommands));
    provider_.sceneSignInHandler = mock_scene_sign_in_handler_;
  }

  // Signs in a fake identity.
  void SignIn() {
    FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(fake_identity);
    auth_service_->SignIn(fake_identity,
                          signin_metrics::AccessPoint::kStartPage);
  }

  void ExpectShowSigninWithOptionalHistorySync(bool expected_optional) {
    OCMExpect([mock_scene_sign_in_handler_
                showSignin:[OCMArg checkWithBlock:^BOOL(
                                       ShowSigninCommand* command) {
                  return command.operation ==
                             AuthenticationOperation::kResignin &&
                         command.accessPoint ==
                             signin_metrics::AccessPoint::
                                 kPostDeviceRestoreSigninPromo &&
                         command.optionalHistorySync == expected_optional &&
                         command.completion == nil;
                }]
        baseViewController:nil]);
  }

 protected:
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::WebTaskEnvironment task_environment_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  raw_ptr<PrefService> pref_service_ = nullptr;
  raw_ptr<AuthenticationService> auth_service_ = nullptr;
  base::test::ScopedFeatureList scoped_feature_list_;
  id mock_scene_sign_in_handler_;
  PostRestoreSignInProvider* provider_;
};

// Tests `hasIdentifierAlert` method.
TEST_F(PostRestoreSignInProviderTest, hasIdentifierAlert) {
  EXPECT_EQ(provider_.config.identifier,
            promos_manager::Promo::PostRestoreSignInAlert);
}

// Tests that the default action requests optional history sync when history
// sync was disabled before restore.
TEST_F(PostRestoreSignInProviderTest,
       DefaultActionRequestsOptionalHistorySyncWhenDisabled) {
  SetupMockHandler();
  ExpectShowSigninWithOptionalHistorySync(/*expected_optional=*/true);
  [provider_ standardPromoAlertDefaultAction];
  EXPECT_OCMOCK_VERIFY(mock_scene_sign_in_handler_);
}

// Tests that the default action requests required history sync when history
// sync was enabled before restore.
TEST_F(PostRestoreSignInProviderTest,
       DefaultActionRequestsRequiredHistorySyncWhenEnabled) {
  SetFakePreRestoreAccountInfo(/*history_sync_enabled=*/true);
  RecreateProvider();
  SetupMockHandler();
  ExpectShowSigninWithOptionalHistorySync(/*expected_optional=*/false);
  [provider_ standardPromoAlertDefaultAction];
  EXPECT_OCMOCK_VERIFY(mock_scene_sign_in_handler_);
}

// Test the title text.
TEST_F(PostRestoreSignInProviderTest, title) {
  EXPECT_NSEQ(
      [provider_ title],
      l10n_util::GetNSString(IDS_IOS_POST_RESTORE_SIGN_IN_ALERT_PROMO_TITLE));
}

// Tests the alert message.
TEST_F(PostRestoreSignInProviderTest, message) {
  NSString* expected;
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    expected = @"You were signed out of your account, person@example.org, as "
               @"part of your iPad reset. To sign back in, tap \"Continue\" "
               @"below.";
  } else {
    expected = @"You were signed out of your account, person@example.org, as "
               @"part of your iPhone reset. To sign back in, tap \"Continue\" "
               @"below.";
  }
  EXPECT_NSEQ([provider_ message], expected);
}

// Tests the text for the default action button.
TEST_F(PostRestoreSignInProviderTest, defaultActionButtonText) {
  EXPECT_NSEQ([provider_ defaultActionButtonText], @"Continue as Given");

  ClearUserName();
  EXPECT_NSEQ([provider_ defaultActionButtonText], @"Continue");
}

// Tests the text for the cancel button.
TEST_F(PostRestoreSignInProviderTest, cancelActionButtonText) {
  EXPECT_NSEQ([provider_ cancelActionButtonText], @"Ignore");
}

// Tests that a histogram is recorded when the user chooses to dismiss.
TEST_F(PostRestoreSignInProviderTest, recordsChoiceDismissed) {
  base::HistogramTester histogram_tester;

  [provider_ standardPromoAlertCancelAction];
  histogram_tester.ExpectBucketCount(kIOSPostRestoreSigninChoiceHistogram,
                                     IOSPostRestoreSigninChoice::Dismiss, 1);
}

// Tests that a histogram is recorded when the user chooses to continue.
TEST_F(PostRestoreSignInProviderTest, recordsChoiceContinue) {
  base::HistogramTester histogram_tester;
  SetupMockHandler();
  OCMStub([mock_scene_sign_in_handler_ showSignin:[OCMArg any]
                               baseViewController:nil]);
  [provider_ standardPromoAlertDefaultAction];
  histogram_tester.ExpectBucketCount(kIOSPostRestoreSigninChoiceHistogram,
                                     IOSPostRestoreSigninChoice::Continue, 1);
}

// Tests that a histogram is recorded when the promo is displayed.
TEST_F(PostRestoreSignInProviderTest, recordsDisplayed) {
  base::HistogramTester histogram_tester;
  [provider_ promoWasDisplayed];
  histogram_tester.ExpectBucketCount(kIOSPostRestoreSigninDisplayedHistogram,
                                     true, 1);
}

// Tests that the provider clears the pre-restore identity.
TEST_F(PostRestoreSignInProviderTest, clearsPreRestoreIdentity) {
  // Test cancel.
  SetFakePreRestoreAccountInfo();
  EXPECT_TRUE(GetPreRestoreIdentity(pref_service_).has_value());
  [provider_ standardPromoAlertCancelAction];
  EXPECT_FALSE(GetPreRestoreIdentity(pref_service_).has_value());

  // Test that it is cleared when the user chooses to sign in.
  SetFakePreRestoreAccountInfo();
  EXPECT_TRUE(GetPreRestoreIdentity(pref_service_).has_value());
  SetupMockHandler();
  [provider_ standardPromoAlertDefaultAction];
  EXPECT_FALSE(GetPreRestoreIdentity(pref_service_).has_value());
}

// Tests that when tapping "continue" when signed-in does not attempt to
// re-signin.
TEST_F(PostRestoreSignInProviderTest, AlreadySignedIn) {
  __block bool didCallShowSignIn = false;
  SetupMockHandler();
  OCMStub([mock_scene_sign_in_handler_ showSignin:[OCMArg any]
                               baseViewController:nil])
      .andDo(^(NSInvocation* inv) {
        didCallShowSignIn = true;
      });

  SignIn();
  [provider_ standardPromoAlertDefaultAction];

  EXPECT_FALSE(didCallShowSignIn);
}

// Tests that when tapping "continue" when signed-in does not attempt to
// re-signin.
TEST_F(PostRestoreSignInProviderTest, SigninDisabled) {
  GetApplicationContext()->GetLocalState()->SetInteger(
      prefs::kBrowserSigninPolicy,
      static_cast<int>(BrowserSigninMode::kDisabled));
  __block bool didCallShowSignIn = false;
  SetupMockHandler();
  OCMStub([mock_scene_sign_in_handler_ showSignin:[OCMArg any]
                               baseViewController:nil])
      .andDo(^(NSInvocation* inv) {
        didCallShowSignIn = true;
      });

  [provider_ standardPromoAlertDefaultAction];

  EXPECT_FALSE(didCallShowSignIn);
}
