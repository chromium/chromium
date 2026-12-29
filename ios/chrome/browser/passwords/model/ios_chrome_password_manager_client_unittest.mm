// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/ios_chrome_password_manager_client.h"

#import <Foundation/Foundation.h>

#import <memory>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/password_form_fill_data.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/device_reauth/device_authenticator.h"
#import "components/device_reauth/mock_device_auth_availability_checker.h"
#import "components/device_reauth/mock_device_authenticator.h"
#import "components/enterprise/connectors/core/features.h"
#import "components/infobars/core/infobar.h"
#import "components/infobars/core/infobar_delegate.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/password_manager/core/browser/mock_password_form_manager_for_ui.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_form_manager.h"
#import "components/password_manager/core/browser/password_form_manager_for_ui.h"
#import "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#import "components/password_manager/core/browser/undo_password_change_controller.h"
#import "components/password_manager/core/common/password_manager_pref_names.h"
#import "components/password_manager/ios/ios_password_manager_driver.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "components/prefs/testing_pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/sync/test/test_sync_service.h"
#import "components/translate/core/browser/language_state.h"
#import "components/translate/core/browser/translate_manager.h"
#import "components/ukm/test_ukm_recorder.h"
#import "ios/chrome/browser/autofill/ui_bundled/chrome_autofill_client_ios.h"
#import "ios/chrome/browser/enterprise/common/test/mock_reporting_event_router.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_reporting_event_router_factory.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/passwords/model/features.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_reuse_manager_factory.h"
#import "ios/chrome/browser/passwords/model/password_controller.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/credential_provider_promo_commands.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/translate/model/chrome_ios_translate_client.h"
#import "ios/chrome/browser/web/model/chrome_web_client.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/metrics/public/cpp/metrics_utils.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

using ::actor::ActorControlState;
using ::password_manager::MockPasswordFormManagerForUI;
using ::password_manager::PasswordFormManager;
using ::password_manager::PasswordFormManagerForUI;
using ::password_manager::PasswordManagerClient;
using ::password_manager::prefs::kCredentialsEnableService;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;

// TODO(crbug.com/41456340): this file is initiated because of needing test for
// ios policy. More unit test of the client should be added.
class IOSChromePasswordManagerClientTest : public PlatformTest {
 public:
  IOSChromePasswordManagerClientTest()
      : web_client_(std::make_unique<ChromeWebClient>()),
        store_(new testing::NiceMock<
               password_manager::MockPasswordStoreInterface>()) {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        enterprise_connectors::IOSReportingEventRouterFactory::GetInstance(),
        base::BindOnce(
            &MockReportingEventRouter::BuildMockReportingEventRouter));
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        IOSChromePasswordReuseManagerFactory::GetInstance(),
        base::BindOnce([](ProfileIOS&) -> std::unique_ptr<KeyedService> {
          return nullptr;
        }));
    profile_ = std::move(builder).Build();
    reporting_event_router_ = static_cast<MockReportingEventRouter*>(
        enterprise_connectors::IOSReportingEventRouterFactory::GetForProfile(
            profile_.get()));
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);
    web_state_->GetView();
    web_state_->SetKeepRenderProcessAlive(true);
  }

  ~IOSChromePasswordManagerClientTest() override {
    store_->ShutdownOnUIThread();
  }

  void SetUp() override {
    PlatformTest::SetUp();
    ON_CALL(*store_, GetError)
        .WillByDefault(Return(password_manager::ActionableError::kNoError));

    // When waiting for predictions is on, it makes tests more complicated.
    // Disable waiting, since most tests have nothing to do with predictions.
    // All tests that test working with prediction should explicitly turn
    // predictions on.
    PasswordFormManager::set_wait_for_server_predictions_for_filling(false);

    passwordController_ =
        [[PasswordController alloc] initWithWebState:web_state()];
  }

  web::WebState* web_state() { return web_state_.get(); }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::ScopedTestingWebClient web_client_;
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<Browser> browser_;
  std::unique_ptr<web::WebState> web_state_;
  raw_ptr<MockReportingEventRouter> reporting_event_router_;

  // PasswordController for testing.
  PasswordController* passwordController_;

  scoped_refptr<password_manager::MockPasswordStoreInterface> store_;
};

// Tests that saving password behaves properly with the
// kCredentialsEnableService pref.
TEST_F(IOSChromePasswordManagerClientTest, PasswordManagerEnabledPolicyTest) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  GURL url = GURL("http://foo.example.com");

  // Password Manager is enabled by default. IsSavingAndFillingEnabled should be
  // true when PasswordManagerEnabled policy is not set.
  EXPECT_TRUE(client->IsSavingAndFillingEnabled(url::Origin::Create(url)));

  // The pref kCredentialsEnableService should be false when disable the policy.
  client->GetPrefs()->SetBoolean(kCredentialsEnableService, false);
  // IsSavingAndFillingEnabled should return false, which means the password
  // won't be saved anymore.
  EXPECT_FALSE(client->IsSavingAndFillingEnabled(url::Origin::Create(url)));

  // The pref kCredentialsEnableService should be true when enable the policy.
  client->GetPrefs()->SetBoolean(kCredentialsEnableService, true);
  // IsSavingAndFillingEnabled should return true, which means the password
  // should be saved.
  EXPECT_TRUE(client->IsSavingAndFillingEnabled(url::Origin::Create(url)));
}

// Tests that `NotifySuccessfulLoginWithExistingPassword` dispatches
// `CredentialProviderPromoCommands`.
TEST_F(IOSChromePasswordManagerClientTest,
       NotifySuccessfulLoginWithExistingPasswordTest) {
  // Create a dispatcher for the client, register the command handler for
  // `CredentialProviderPromoCommands`
  id mock_credential_provider_promo_handler =
      OCMStrictProtocolMock(@protocol(CredentialProviderPromoCommands));

  id dispatcher = [[CommandDispatcher alloc] init];
  [dispatcher
      startDispatchingToTarget:mock_credential_provider_promo_handler
                   forProtocol:@protocol(CredentialProviderPromoCommands)];
  passwordController_.dispatcher = dispatcher;

  // Expect the call with correct trigger type.
  [[mock_credential_provider_promo_handler expect]
      showCredentialProviderPromoWithTrigger:
          CredentialProviderPromoTrigger::SuccessfulLoginUsingExistingPassword];

  // Set up the param for the `NotifySuccessfulLoginWithExistingPassword` call.
  password_manager::PasswordForm form;
  auto manager = std::make_unique<NiceMock<MockPasswordFormManagerForUI>>();
  ON_CALL(*manager, GetPendingCredentials)
      .WillByDefault(testing::ReturnRef(form));
  ON_CALL(*manager, IsMovableToAccountStore).WillByDefault(Return(true));

  // Call the tested function.
  (passwordController_.passwordManagerClient)
      ->NotifySuccessfulLoginWithExistingPassword(std::move(manager));

  // Verify.
  EXPECT_OCMOCK_VERIFY(mock_credential_provider_promo_handler);

  passwordController_.dispatcher = nil;
}

// Tests that the AutofillCrowdsourcingManager can be retrieved for PWM when the
// feature is enabled.
TEST_F(IOSChromePasswordManagerClientTest,
       GetAutofillCrowdsourcingManager_Enabled) {
  base::test::ScopedFeatureList scoped_feature_list{
      kPasswordManagerEnableCrowdsourcingUploads};

  InfoBarManagerImpl::CreateForWebState(web_state_.get());
  auto autofill_client = std::make_unique<
      autofill::WithFakedFromWebState<autofill::ChromeAutofillClientIOS>>(
      profile_.get(), web_state_.get(),
      InfoBarManagerImpl::FromWebState(web_state_.get()), nil);

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  ASSERT_TRUE(client->GetAutofillCrowdsourcingManager());

  // Destroy the webstate now so WebStateDestroyed() is called before destroying
  // the autofill client, so the expected teardown order is respected.
  web_state_.reset();
}

// Tests that the AutofillCrowdsourcingManager is not retrieved for PWM when the
// feature is disabled.
TEST_F(IOSChromePasswordManagerClientTest,
       GetAutofillCrowdsourcingManager_Disabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kPasswordManagerEnableCrowdsourcingUploads);

  InfoBarManagerImpl::CreateForWebState(web_state_.get());
  auto autofill_client = std::make_unique<
      autofill::WithFakedFromWebState<autofill::ChromeAutofillClientIOS>>(
      profile_.get(), web_state_.get(),
      InfoBarManagerImpl::FromWebState(web_state_.get()), nil);

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  ASSERT_FALSE(client->GetAutofillCrowdsourcingManager());

  // Destroy the webstate now so WebStateDestroyed() is called before destroying
  // the autofill client, so the expected teardown order is respected.
  web_state_.reset();
}

// Tests that MaybeReportEnterpriseLoginEvent invoked router->OnLoginEvent as
// expected.
TEST_F(IOSChromePasswordManagerClientTest, OnLogInInvoked) {

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  EXPECT_CALL(*reporting_event_router_, OnLoginEvent);
  client->MaybeReportEnterpriseLoginEvent(GURL("https://www.example.com/"),
                                          url::SchemeHostPort().IsValid(),
                                          url::SchemeHostPort(), u"Fakeuser");
}

// Tests that MaybeReportEnterprisePasswordBreachEvent invoked
// router->OnPasswordBreach as expected.
TEST_F(IOSChromePasswordManagerClientTest, OnPasswordBreachInvoked) {

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  std::vector<std::pair<GURL, std::u16string>> expected_data;
  expected_data.emplace_back(GURL("https://first.example.com"),
                             u"first_user_name");
  EXPECT_CALL(*reporting_event_router_,
              OnPasswordBreach(_, testing::Eq(expected_data)))
      .Times(1);
  client->MaybeReportEnterprisePasswordBreachEvent(expected_data);
}

// Tests that `IsReauthBeforeFillingRequired` returns true when the
// checker can authenticate with biometric or screen lock.
TEST_F(IOSChromePasswordManagerClientTest,
       IsReauthBeforeFillingRequired_ReauthRequired) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  auto checker =
      std::make_unique<device_reauth::MockDeviceAuthAvailabilityChecker>();

  EXPECT_CALL(*checker, CanAuthenticateWithBiometricOrScreenLock)
      .WillOnce(Return(true));
  EXPECT_TRUE(client->IsReauthBeforeFillingRequired(checker.get()));
}

// Tests that `IsReauthBeforeFillingRequiredLegacy` returns true when the
// authenticator can authenticate with biometric or screen lock.
TEST_F(IOSChromePasswordManagerClientTest,
       IsReauthBeforeFillingRequiredLegacy_ReauthRequired) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();

  EXPECT_CALL(*authenticator, CanAuthenticateWithBiometricOrScreenLock)
      .WillOnce(Return(true));
  EXPECT_TRUE(client->IsReauthBeforeFillingRequiredLegacy(authenticator.get()));
}

// Tests that `IsReauthBeforeFillingRequired` returns false when the
// checker cannot authenticate with biometric or screen lock.
TEST_F(IOSChromePasswordManagerClientTest,
       IsReauthBeforeFillingRequired_ReauthNotRequired) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  auto checker =
      std::make_unique<device_reauth::MockDeviceAuthAvailabilityChecker>();

  EXPECT_CALL(*checker, CanAuthenticateWithBiometricOrScreenLock)
      .WillOnce(Return(false));
  EXPECT_FALSE(client->IsReauthBeforeFillingRequired(checker.get()));
}

// Tests that `IsReauthBeforeFillingRequiredLegacy` returns false when the
// authenticator cannot authenticate with biometric or screen lock.
TEST_F(IOSChromePasswordManagerClientTest,
       IsReauthBeforeFillingRequiredLegacy_ReauthNotRequired) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();

  EXPECT_CALL(*authenticator, CanAuthenticateWithBiometricOrScreenLock)
      .WillOnce(Return(false));
  EXPECT_FALSE(client->IsReauthBeforeFillingRequiredLegacy(authenticator.get()));
}

// Tests that `GetDeviceAuthenticator` returns a valid device authenticator.
TEST_F(IOSChromePasswordManagerClientTest, GetDeviceAuthenticator) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator =
      client->GetDeviceAuthenticator();
  EXPECT_TRUE(authenticator);
}

// Tests that `GetDeviceAuthAvailabilityChecker` returns a valid checker.
TEST_F(IOSChromePasswordManagerClientTest, GetDeviceAuthAvailabilityChecker) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
      client->GetDeviceAuthAvailabilityChecker();
  EXPECT_TRUE(checker);
}

// Tests that `AutomaticPasswordSave` displays the password saved infobar.
TEST_F(IOSChromePasswordManagerClientTest, AutomaticPasswordSaveTest) {
  syncer::TestSyncService* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  CoreAccountInfo account_info;
  account_info.email = "user@example.com";
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin, account_info);

  InfoBarManagerImpl::CreateForWebState(web_state());
  PasswordManagerClient* client = passwordController_.passwordManagerClient;

  password_manager::PasswordForm form;
  auto mock_form_manager =
      std::make_unique<password_manager::MockPasswordFormManagerForUI>();
  EXPECT_CALL(*mock_form_manager, GetPendingCredentials())
      .WillRepeatedly(ReturnRef(form));

  client->AutomaticPasswordSave(std::move(mock_form_manager),
                                /*is_update_confirmation=*/false);

  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state());
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);
  EXPECT_EQ(infobar_manager->infobars()[0]->delegate()->GetIdentifier(),
            infobars::InfoBarDelegate::PASSWORD_SAVED_INFOBAR_DELEGATE_IOS);
}

// Tests that `AutomaticPasswordSave` does not display the password saved
// infobar when `kPasswordSavedInfobar` is disabled.
TEST_F(IOSChromePasswordManagerClientTest, AutomaticPasswordSaveTest_Disabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kPasswordSavedInfobar);

  syncer::TestSyncService* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  CoreAccountInfo account_info;
  account_info.email = "user@example.com";
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin, account_info);

  InfoBarManagerImpl::CreateForWebState(web_state());
  PasswordManagerClient* client = passwordController_.passwordManagerClient;

  client->AutomaticPasswordSave(nullptr, /*is_update_confirmation=*/false);

  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state());
  EXPECT_EQ(infobar_manager->infobars().size(), 0u);
}

// Tests that `AutomaticPasswordSave` does not display the password saved
// infobar when the user is signed out.
TEST_F(IOSChromePasswordManagerClientTest,
       AutomaticPasswordSaveTest_SignedOut) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kPasswordSavedInfobar);

  syncer::TestSyncService* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  sync_service->SetSignedOut();

  InfoBarManagerImpl::CreateForWebState(web_state());
  PasswordManagerClient* client = passwordController_.passwordManagerClient;

  client->AutomaticPasswordSave(nullptr, /*is_update_confirmation=*/false);

  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state());
  EXPECT_EQ(infobar_manager->infobars().size(), 0u);
}

// Tests that `NotifyOnSuccessfulLogin` records Touch to Fill submission metrics
// when submission is successful within the time threshold.
TEST_F(IOSChromePasswordManagerClientTest,
       TestTouchToFillSuccessfulSubmissionWasObserved) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  const std::u16string username = u"test_user";

  client->StartSubmissionTrackingAfterTouchToFill(username);
  task_environment_.FastForwardBy(base::Seconds(5));
  client->NotifyOnSuccessfulLogin(username);

  histogram_tester.ExpectUniqueSample(
      kTouchToFillSuccessfulSubmissionWasObservedHistogram, true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      kTouchToFillTimeToSuccessfulLoginHistogram, base::Seconds(5), 1);

  const auto entries = test_ukm_recorder.GetEntriesByName(
      ukm::builders::TouchToFill_TimeToSuccessfulLogin::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entries[0],
      ukm::builders::TouchToFill_TimeToSuccessfulLogin::
          kTimeToSuccessfulLoginName,
      ukm::GetExponentialBucketMinForUserTiming(5000));

  // Subsequent reset should not record duplicate metrics.
  client->ResetSubmissionTrackingAfterTouchToFill();
  histogram_tester.ExpectTotalCount(
      kTouchToFillSuccessfulSubmissionWasObservedHistogram, 1);
}

// Tests that `ResetSubmissionTrackingAfterTouchToFill` records false for
// `SuccessfulSubmissionWasObserved` and resets tracking.
TEST_F(IOSChromePasswordManagerClientTest,
       TestTouchToFillResetSubmissionTracking) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  const std::u16string username = u"test_user";

  client->StartSubmissionTrackingAfterTouchToFill(username);
  client->ResetSubmissionTrackingAfterTouchToFill();

  histogram_tester.ExpectUniqueSample(
      kTouchToFillSuccessfulSubmissionWasObservedHistogram, false, 1);
  histogram_tester.ExpectTotalCount(kTouchToFillTimeToSuccessfulLoginHistogram,
                                    0);
  EXPECT_TRUE(
      test_ukm_recorder
          .GetEntriesByName(
              ukm::builders::TouchToFill_TimeToSuccessfulLogin::kEntryName)
          .empty());

  // Subsequent reset does not record again.
  client->ResetSubmissionTrackingAfterTouchToFill();
  histogram_tester.ExpectTotalCount(
      kTouchToFillSuccessfulSubmissionWasObservedHistogram, 1);
}

// Tests that `NotifyOnSuccessfulLogin` resets tracking when submitted username
// does not match the filled username.
TEST_F(IOSChromePasswordManagerClientTest, TestTouchToFillUsernameMismatch) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  client->StartSubmissionTrackingAfterTouchToFill(u"filled_user");
  client->NotifyOnSuccessfulLogin(u"different_user");

  histogram_tester.ExpectUniqueSample(
      kTouchToFillSuccessfulSubmissionWasObservedHistogram, false, 1);
  histogram_tester.ExpectTotalCount(kTouchToFillTimeToSuccessfulLoginHistogram,
                                    0);
  EXPECT_TRUE(
      test_ukm_recorder
          .GetEntriesByName(
              ukm::builders::TouchToFill_TimeToSuccessfulLogin::kEntryName)
          .empty());
}

// Tests that `NotifyOnSuccessfulLogin` treats login after more than 1 minute
// as unrelated and records false for `SuccessfulSubmissionWasObserved`.
TEST_F(IOSChromePasswordManagerClientTest, TestTouchToFillSubmissionTimeout) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  const std::u16string username = u"test_user";

  client->StartSubmissionTrackingAfterTouchToFill(username);
  task_environment_.FastForwardBy(base::Minutes(2));
  client->NotifyOnSuccessfulLogin(username);

  histogram_tester.ExpectUniqueSample(
      kTouchToFillSuccessfulSubmissionWasObservedHistogram, false, 1);
  histogram_tester.ExpectTotalCount(kTouchToFillTimeToSuccessfulLoginHistogram,
                                    0);
  EXPECT_TRUE(
      test_ukm_recorder
          .GetEntriesByName(
              ukm::builders::TouchToFill_TimeToSuccessfulLogin::kEntryName)
          .empty());
}

// Tests that `NotifyOnSuccessfulLogin` does nothing when Touch to Fill tracking
// was never started.
TEST_F(IOSChromePasswordManagerClientTest, TestTouchToFillNoTracking) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  client->NotifyOnSuccessfulLogin(u"some_user");

  histogram_tester.ExpectTotalCount(
      kTouchToFillSuccessfulSubmissionWasObservedHistogram, 0);
  histogram_tester.ExpectTotalCount(kTouchToFillTimeToSuccessfulLoginHistogram,
                                    0);
  EXPECT_TRUE(
      test_ukm_recorder
          .GetEntriesByName(
              ukm::builders::TouchToFill_TimeToSuccessfulLogin::kEntryName)
          .empty());
}

// Tests that starting Touch to Fill tracking while a session is already pending
// overwrites the previous session without logging, matching Android.
TEST_F(IOSChromePasswordManagerClientTest, TestTouchToFillConsecutiveFills) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  client->StartSubmissionTrackingAfterTouchToFill(u"user_1");

  // Second fill before submission of user_1 overwrites tracking.
  client->StartSubmissionTrackingAfterTouchToFill(u"user_2");
  histogram_tester.ExpectTotalCount(
      kTouchToFillSuccessfulSubmissionWasObservedHistogram, 0);
  histogram_tester.ExpectTotalCount(kTouchToFillTimeToSuccessfulLoginHistogram,
                                    0);

  // Submitting user_2 should now succeed and record true.
  task_environment_.FastForwardBy(base::Seconds(3));
  client->NotifyOnSuccessfulLogin(u"user_2");

  histogram_tester.ExpectUniqueSample(
      kTouchToFillSuccessfulSubmissionWasObservedHistogram, true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      kTouchToFillTimeToSuccessfulLoginHistogram, base::Seconds(3), 1);

  const auto entries = test_ukm_recorder.GetEntriesByName(
      ukm::builders::TouchToFill_TimeToSuccessfulLogin::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entries[0],
      ukm::builders::TouchToFill_TimeToSuccessfulLogin::
          kTimeToSuccessfulLoginName,
      ukm::GetExponentialBucketMinForUserTiming(3000));
}

// Tests that `IsActorTaskActive` reflects the actuation state of the tab's
// `ActorTabHelper`.
TEST_F(IOSChromePasswordManagerClientTest, TestIsActorTaskActive) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  EXPECT_FALSE(client->IsActorTaskActive());

  ActorTabHelper::CreateForWebState(web_state());
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(web_state());
  ASSERT_TRUE(actor_tab_helper);

  actor_tab_helper->SetControlState(ActorControlState::kInactive);
  EXPECT_FALSE(client->IsActorTaskActive());

  actor_tab_helper->SetControlState(ActorControlState::kActorControlled);
  EXPECT_TRUE(client->IsActorTaskActive());

  actor_tab_helper->SetControlState(ActorControlState::kInactive);
  EXPECT_FALSE(client->IsActorTaskActive());
}

// Tests that `HasActorTaskOnTab` is true whenever an actor task is attached to
// the tab (both actor-controlled and user-controlled/paused states).
TEST_F(IOSChromePasswordManagerClientTest, TestHasActorTaskOnTab) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  EXPECT_FALSE(client->HasActorTaskOnTab());

  ActorTabHelper::CreateForWebState(web_state());
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(web_state());
  ASSERT_TRUE(actor_tab_helper);

  actor_tab_helper->SetControlState(ActorControlState::kInactive);
  EXPECT_FALSE(client->HasActorTaskOnTab());

  actor_tab_helper->SetControlState(ActorControlState::kActorControlled);
  EXPECT_TRUE(client->HasActorTaskOnTab());

  actor_tab_helper->SetControlState(ActorControlState::kUserControlled);
  EXPECT_TRUE(client->HasActorTaskOnTab());

  actor_tab_helper->SetControlState(ActorControlState::kInactive);
  EXPECT_FALSE(client->HasActorTaskOnTab());
}

// Tests that `GetPageLanguage()` returns an empty language when no translate
// client is attached to the WebState.
TEST_F(IOSChromePasswordManagerClientTest,
       GetPageLanguageWithoutTranslateClient) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  EXPECT_TRUE(client->GetPageLanguage().value().empty());
}

// Tests that `GetPageLanguage()` returns the source language of the page
// determined by the WebState's translate client.
TEST_F(IOSChromePasswordManagerClientTest, GetPageLanguageFromTranslateClient) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  InfoBarManagerImpl::CreateForWebState(web_state());
  ChromeIOSTranslateClient::CreateForWebState(
      web_state(), InfoBarManagerImpl::FromWebState(web_state()));
  translate::LanguageState* language_state =
      ChromeIOSTranslateClient::FromWebState(web_state())
          ->GetTranslateManager()
          ->GetLanguageState();

  language_state->SetSourceLanguage("fr");
  EXPECT_EQ("fr", client->GetPageLanguage().value());
}

// Tests that `GetPageLanguage()` returns an empty language when the client's
// bridge has no WebState.
TEST_F(IOSChromePasswordManagerClientTest, GetPageLanguageWithoutWebState) {
  // Unstubbed methods of the nice protocol mock, like `webState`, return nil.
  id bridge = OCMProtocolMock(@protocol(IOSChromePasswordManagerClientBridge));
  OCMStub([bridge profile]).andReturn(profile_.get());
  IOSChromePasswordManagerClient client(bridge);

  EXPECT_TRUE(client.GetPageLanguage().value().empty());
}

// Tests that main-frame navigations reset `UndoPasswordChangeController` on
// cross-origin navigations and `WebStateDestroyed` tears it down before
// `PasswordManager` destroys its observed `PasswordFormCache`.
TEST_F(IOSChromePasswordManagerClientTest,
       UndoPasswordChangeControllerNavigationAndTeardown) {
  PasswordManagerClient* client = passwordController_.passwordManagerClient;
  password_manager::UndoPasswordChangeController* undo_controller =
      client->GetUndoPasswordChangeController();
  ASSERT_TRUE(undo_controller);

  web::test::LoadHtml(@"<html></html>", GURL("https://example.com/login"),
                      web_state());

  autofill::PasswordAndMetadata credential;
  credential.username_value = u"alice";
  credential.password_value = u"primary";
  credential.backup_password_value = u"backup";
  undo_controller->OnSuggestionSelected(credential);
  EXPECT_EQ(password_manager::PasswordRecoveryState::kTroubleSigningIn,
            undo_controller->GetState(u"alice"));

  // Same-origin navigation preserves recovery state.
  web::test::LoadHtml(@"<html></html>", GURL("https://example.com/other"),
                      web_state());
  EXPECT_EQ(password_manager::PasswordRecoveryState::kTroubleSigningIn,
            undo_controller->GetState(u"alice"));

  // Cross-origin navigation resets recovery state.
  web::test::LoadHtml(@"<html></html>", GURL("https://other.example/login"),
                      web_state());
  EXPECT_EQ(password_manager::PasswordRecoveryState::kRegularFlow,
            undo_controller->GetState(u"alice"));

  // Subscribe `undo_controller` to `PasswordFormCache` and ensure destroying
  // the `WebState` resets it cleanly before `PasswordManager`.
  web::WebFramesManager* frames_manager =
      autofill::AutofillJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state());
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return frames_manager->GetMainWebFrame() != nullptr;
      }));
  web::WebFrame* main_frame = frames_manager->GetMainWebFrame();
  ASSERT_TRUE(main_frame);
  IOSPasswordManagerDriver* driver =
      IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(web_state(),
                                                               main_frame);
  ASSERT_TRUE(driver);

  autofill::FormFieldData password_field;
  password_field.set_renderer_id(autofill::FieldRendererId(10));
  password_field.set_is_focusable(true);
  password_manager::PasswordForm login_form;
  login_form.password_element_renderer_id = password_field.renderer_id();
  login_form.form_data.set_fields({password_field});
  undo_controller->OnLoginPotentiallyFailed(driver, login_form);

  web_state_.reset();
}
