// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/remote_actor_credential_bottom_sheet_mediator.h"

#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/test/with_feature_override.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/device_reauth/device_authenticator_common.h"
#import "components/password_manager/core/browser/features/password_features.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_config.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_controller.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_service.h"
#import "components/password_manager/core/common/password_manager_pref_names.h"
#import "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#import "components/password_manager/ios/features.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/sync/base/user_selectable_type.h"
#import "components/sync/service/sync_user_settings.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/favicon/model/test_favicon_loader.h"
#import "ios/chrome/browser/passwords/bottom_sheet/ui/remote_actor_credential_bottom_sheet_consumer.h"
#import "ios/chrome/browser/passwords/model/remote_actor/proto/remote_actor_password_upload_request.pb.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_credential_sharing_delegate_bridge.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_metrics.h"
#import "ios/chrome/browser/passwords/model/remote_actor/test/fake_remote_actor_credential_sharing_service.h"
#import "ios/chrome/common/ui/reauthentication/fake_reauthentication_module.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

using CredentialOrError = password_manager::
    RemoteActorCredentialSharingController::Delegate::CredentialOrError;
using password_manager::RemoteActorCredentialSharingResult;

constexpr char kTestOrigin[] = "https://instacart.com";
constexpr char kTestDomain[] = "instacart.com";
constexpr char kTestSignonRealm[] = "https://instacart.com/";
constexpr char16_t kUsername1[] = u"camille.c.walsh@gmail.com";
constexpr char16_t kPassword1[] = u"secret1";
constexpr char16_t kUsername2[] = u"camille.walsh@work.com";
constexpr char16_t kPassword2[] = u"secret2";
// Credential provided by the remote actor in `new_credential_options`.
constexpr char kProvidedUsername[] = "new_user@example.com";
constexpr char16_t kProvidedUsername16[] = u"new_user@example.com";
constexpr char kProvidedPassword[] = "new_secret";

// Creates a `PasswordForm` for `username` and `password`.
std::unique_ptr<password_manager::PasswordForm> CreateTestForm(
    std::u16string username,
    std::u16string password) {
  auto form = std::make_unique<password_manager::PasswordForm>();
  form->url = GURL(kTestOrigin);
  form->signon_realm = kTestSignonRealm;
  form->username_value = std::move(username);
  form->password_value = password_manager::PasswordString(std::move(password));
  return form;
}

// Optional dependencies of the mediator's sharing controller. Unset ones are
// null, which makes the controller fail before querying any password store.
struct MediatorDependencies {
  std::string gaia_id = "gaia_id";
  raw_ptr<signin::IdentityManager> identity_manager = nullptr;
  raw_ptr<syncer::SyncService> sync_service = nullptr;
  raw_ptr<password_manager::PasswordStoreInterface> profile_store = nullptr;
  raw_ptr<password_manager::PasswordStoreInterface> account_store = nullptr;
  raw_ptr<PrefService> pref_service = nullptr;
  raw_ptr<password_manager::RemoteActorCredentialSharingService>
      sharing_service = nullptr;
  // Username and password to set in the request's `new_credential_options`.
  std::optional<std::pair<std::string, std::string>> new_credential =
      std::nullopt;
  bool user_has_already_consented = false;
};

}  // namespace

// Tests for `RemoteActorCredentialBottomSheetMediator`.
class RemoteActorCredentialBottomSheetMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    pref_service_.registry()->RegisterBooleanPref(
        password_manager::prefs::kCredentialsEnableService, true);
    consumer_ = OCMStrictProtocolMock(
        @protocol(RemoteActorCredentialBottomSheetConsumer));
    delegate_ = OCMStrictProtocolMock(
        @protocol(RemoteActorCredentialBottomSheetMediatorDelegate));
    fake_reauth_module_ = [[FakeReauthenticationModule alloc] init];
    mediator_ = CreateMediator(kTestDomain);
    profile_store_->Init();
    account_store_->Init();
  }

  void TearDown() override {
    EXPECT_OCMOCK_VERIFY(consumer_);
    EXPECT_OCMOCK_VERIFY(delegate_);
    [mediator_ disconnect];
    account_store_->ShutdownOnUIThread();
    profile_store_->ShutdownOnUIThread();
    account_store_ = nullptr;
    profile_store_ = nullptr;
    PlatformTest::TearDown();
  }

  // Returns a mediator for a request targeting `domain` built with
  // `dependencies`.
  RemoteActorCredentialBottomSheetMediator* CreateMediator(
      std::string_view domain,
      const MediatorDependencies& dependencies = {}) {
    constexpr char kTestTaskID[] = "task_id";
    remote_actor::proto::RemoteActorPasswordUploadRequest request;
    request.set_gaia_id(dependencies.gaia_id);
    request.set_domain(std::string(domain));
    request.set_task_id(kTestTaskID);
    if (dependencies.new_credential) {
      request.mutable_new_credential_options()->set_username(
          dependencies.new_credential->first);
      request.mutable_new_credential_options()->set_password(
          dependencies.new_credential->second);
    }
    if (dependencies.user_has_already_consented) {
      request.mutable_existing_credential_options()
          ->set_user_has_already_consented(true);
    }
    RemoteActorCredentialBottomSheetMediator* mediator =
        [[RemoteActorCredentialBottomSheetMediator alloc]
             initWithIdentityManager:dependencies.identity_manager
                         syncService:dependencies.sync_service
                profilePasswordStore:dependencies.profile_store
                accountPasswordStore:dependencies.account_store
                      sharingService:dependencies.sharing_service
                        reauthModule:fake_reauth_module_
            deviceAuthenticatorProxy:&device_authenticator_proxy_
                         prefService:dependencies.pref_service
                       faviconLoader:&favicon_loader_
                             request:request];
    mediator.delegate = delegate_;
    return mediator;
  }

  // Returns a mediator for a signed-in user with account storage active, whose
  // sharing controller queries the account store and shares the selected
  // credential through `sharing_service`, if any.
  RemoteActorCredentialBottomSheetMediator*
  CreateMediatorWithSignedInSyncingUser(
      password_manager::RemoteActorCredentialSharingService* sharing_service =
          nullptr,
      std::optional<std::pair<std::string, std::string>> new_credential =
          std::nullopt,
      bool user_has_already_consented = false) {
    AccountInfo account = identity_test_env_.MakePrimaryAccountAvailable(
        "user@gmail.com", signin::ConsentLevel::kSignin);
    return CreateMediator(
        kTestDomain,
        {.gaia_id = account.GetGaiaId().ToString(),
         .identity_manager = identity_test_env_.identity_manager(),
         .sync_service = &sync_service_,
         .profile_store = profile_store_.get(),
         .account_store = account_store_.get(),
         .pref_service = &pref_service_,
         .sharing_service = sharing_service,
         .new_credential = std::move(new_credential),
         .user_has_already_consented = user_has_already_consented});
  }

  // Adds a test credential for `username` and `password` to `account_store_`.
  void AddAccountCredential(std::u16string username, std::u16string password) {
    base::test::TestFuture<void> added_future;
    account_store_->AddLogin(password_manager::FromPasswordForm(*CreateTestForm(
                                 std::move(username), std::move(password))),
                             added_future.GetCallback());
    ASSERT_TRUE(added_future.Wait());
  }

  // Configures `fake_reauth_module_` to require manual reauthentication with
  // `expected_result`.
  void RequireManualReauth(ReauthenticationResult expected_result) {
    fake_reauth_module_.expectedResult = expected_result;
    fake_reauth_module_.shouldSkipReAuth = NO;
  }

  // Waits until device reauthentication is prompted (failing fast if a share
  // starts instead) and verifies that no share is pending yet.
  void WaitForPendingReauth() {
    ASSERT_TRUE(base::test::RunUntil([&] {
      return fake_reauth_module_.localizedReasonForAuthentication != nil ||
             sharing_service_.HasPendingShare();
    }));
    ASSERT_NE(fake_reauth_module_.localizedReasonForAuthentication, nil);
    EXPECT_FALSE(sharing_service_.HasPendingShare());
  }

  // Adds a saved credential, starts a signed-in mediator, waits for
  // suggestions, and selects the first credential.
  void StartAndSelectSavedCredential() {
    AddAccountCredential(kUsername1, kPassword1);
    [mediator_ disconnect];
    mediator_ = CreateMediatorWithSignedInSyncingUser(&sharing_service_);

    OCMExpect([consumer_ setDomain:[OCMArg any]]);
    mediator_.consumer = consumer_;

    base::test::TestFuture<void> suggestions_future;
    base::RepeatingClosure suggestions_callback =
        suggestions_future.GetRepeatingCallback();
    OCMExpect([consumer_ setSuggestions:[OCMArg any]]).andDo(^(NSInvocation*) {
      suggestions_callback.Run();
    });
    OCMExpect([consumer_ setFaviconAttributes:[OCMArg any]]);
    [mediator_ start];
    ASSERT_TRUE(suggestions_future.Wait());

    OCMExpect([consumer_ setLoading:YES]);
    [mediator_ didSelectCredentialAtIndex:0];
  }

  // Starts a mediator with a saved credential and selects it, leaving a pending
  // share in `sharing_service_`.
  void StartShareAndSelectCredential() {
    ASSERT_NO_FATAL_FAILURE(StartAndSelectSavedCredential());
    ASSERT_TRUE(sharing_service_.WaitForSharePassword());
    ASSERT_TRUE(sharing_service_.HasPendingShare());
    EXPECT_OCMOCK_VERIFY(consumer_);
  }

  // Starts a mediator with a saved credential, selects it and completes the
  // share successfully, expecting the loading state and then the checkmark.
  // `fallback_delay`, if set, overrides the confirmation fallback delay.
  void ShareCredentialAndWaitForConfirmation(
      std::optional<base::TimeDelta> fallback_delay = std::nullopt) {
    ASSERT_NO_FATAL_FAILURE(StartShareAndSelectCredential());
    if (fallback_delay) {
      [mediator_ setConfirmationFallbackDelayForTesting:*fallback_delay];
    }

    OCMExpect([consumer_ showConfirmationState]);
    sharing_service_.CompleteShare(/*success=*/true);
    EXPECT_OCMOCK_VERIFY(consumer_);
  }

  // Starts `mediator_` and waits until it shows the no saved passwords state.
  void StartAndWaitForNoSavedPasswords() {
    base::test::TestFuture<void> shown_future;
    base::RepeatingClosure shown_callback = shown_future.GetRepeatingCallback();
    OCMExpect([consumer_ showNoSavedPasswords]).andDo(^(NSInvocation*) {
      shown_callback.Run();
    });
    [mediator_ start];
    ASSERT_TRUE(shown_future.Wait());
  }

  // Starts `mediator_` and waits until it shares a credential.
  void StartAndWaitForShare() {
    [mediator_ start];
    ASSERT_TRUE(sharing_service_.WaitForSharePassword());
    ASSERT_TRUE(sharing_service_.HasPendingShare());
  }

  // Completes the pending share successfully, expecting the delegate to be
  // notified once saving finishes.
  void CompleteShareAndExpectSuccess() {
    base::test::TestFuture<void> finished_future;
    base::RepeatingClosure finished_callback =
        finished_future.GetRepeatingCallback();
    OCMExpect(
        [delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess])
        .andDo(^(NSInvocation*) {
          finished_callback.Run();
        });
    sharing_service_.CompleteShare(/*success=*/true);
    ASSERT_TRUE(finished_future.Wait());
    EXPECT_OCMOCK_VERIFY(delegate_);
  }

  // Expects `store` to only hold the provided credential, saved in
  // `expected_store`.
  void ExpectOnlyProvidedCredentialSaved(
      password_manager::PasswordStoreInterface* store,
      password_manager::PasswordForm::Store expected_store) {
    password_manager::TestPasswordStore::PasswordMap logins =
        password_manager::GetAllLoginsSync(store);
    ASSERT_EQ(logins.size(), 1u);
    ASSERT_TRUE(logins.contains(kTestSignonRealm));
    const std::vector<password_manager::PasswordForm>& forms =
        logins.at(kTestSignonRealm);
    ASSERT_EQ(forms.size(), 1u);
    EXPECT_EQ(base::UTF16ToUTF8(forms[0].username_value), kProvidedUsername);
    EXPECT_EQ(base::UTF16ToUTF8(forms[0].password_value.value()),
              kProvidedPassword);
    EXPECT_EQ(forms[0].in_store, expected_store);
  }

  // Returns `mediator_` as its privately adopted
  // `RemoteActorCredentialSharingDelegate`, to simulate controller callbacks.
  id<RemoteActorCredentialSharingDelegate> sharing_delegate() {
    CHECK([mediator_
        conformsToProtocol:@protocol(RemoteActorCredentialSharingDelegate)]);
    return static_cast<id<RemoteActorCredentialSharingDelegate>>(mediator_);
  }

  // Forwards `credentials` to the mediator as if retrieved by the controller
  // and records the selection result in `selection_future_`.
  void ShowCredentialSelection(
      std::vector<std::unique_ptr<password_manager::PasswordForm>>
          credentials) {
    [sharing_delegate()
        showCredentialSelectionWithCredentials:std::move(credentials)
                                        origin:url::Origin::Create(
                                                   GURL(kTestOrigin))
                                      callback:selection_future_.GetCallback()];
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  signin::IdentityTestEnvironment identity_test_env_;
  // Signed in with everything synced by default, so account storage is active.
  syncer::TestSyncService sync_service_;
  scoped_refptr<password_manager::TestPasswordStore> profile_store_ =
      base::MakeRefCounted<password_manager::TestPasswordStore>(
          password_manager::IsAccountStore(false));
  scoped_refptr<password_manager::TestPasswordStore> account_store_ =
      base::MakeRefCounted<password_manager::TestPasswordStore>(
          password_manager::IsAccountStore(true));
  TestingPrefServiceSimple pref_service_;
  DeviceAuthenticatorProxy device_authenticator_proxy_;
  FakeReauthenticationModule* fake_reauth_module_;
  FakeRemoteActorCredentialSharingService sharing_service_;
  TestFaviconLoader favicon_loader_;
  id<RemoteActorCredentialBottomSheetConsumer> consumer_;
  id<RemoteActorCredentialBottomSheetMediatorDelegate> delegate_;
  RemoteActorCredentialBottomSheetMediator* mediator_;
  base::test::TestFuture<CredentialOrError> selection_future_;
};

// Tests that starting the mediator without an `IdentityManager` notifies the
// delegate that the flow finished with `kUserIdentityOrSyncStateInvalid` and
// records both aggregate and Gemini per-actor controller histograms.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestStartWithoutIdentityManagerLogsHistograms) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect([delegate_ mediator:mediator_
                didFinishWithResult:RemoteActorCredentialSharingResult::
                                        kUserIdentityOrSyncStateInvalid])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });

  [mediator_ start];
  EXPECT_TRUE(finished_future.Wait());

  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
}

// Parameterized tests covering device reauthentication with
// `kDeviceReauthRefactor` both enabled and disabled.
class RemoteActorCredentialBottomSheetMediatorReauthTest
    : public base::test::WithFeatureOverride,
      public RemoteActorCredentialBottomSheetMediatorTest {
 protected:
  RemoteActorCredentialBottomSheetMediatorReauthTest()
      : base::test::WithFeatureOverride(
            password_manager::features::kDeviceReauthRefactor) {}

  // Configures `expected_result` on `fake_reauth_module_` without skipping
  // reauth, then starts the mediator and selects the first credential, leaving
  // reauthentication pending.
  void StartAndSelectCredentialWithPendingReauth(
      ReauthenticationResult expected_result) {
    RequireManualReauth(expected_result);
    ASSERT_NO_FATAL_FAILURE(StartAndSelectSavedCredential());
    ASSERT_NO_FATAL_FAILURE(WaitForPendingReauth());
  }
};

// Tests that selecting a credential reauthenticates through the profile's
// reauthentication module before sharing.
TEST_P(RemoteActorCredentialBottomSheetMediatorReauthTest,
       TestCompletesReauthThroughDelegate) {
  ASSERT_NO_FATAL_FAILURE(StartAndSelectCredentialWithPendingReauth(
      ReauthenticationResult::kSuccess));

  [fake_reauth_module_ returnMockedReauthenticationResult];
  ASSERT_TRUE(sharing_service_.HasPendingShare());

  OCMExpect([consumer_ showConfirmationState]);
  sharing_service_.CompleteShare(/*success=*/true);
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  task_environment_.FastForwardUntilNoTasksRemain();
}

// Tests that a failed device reauthentication stops loading, reports
// `kAuthenticatorFailed`, and does not share the credential.
TEST_P(RemoteActorCredentialBottomSheetMediatorReauthTest,
       TestFailedReauthThroughDelegateStopsLoadingAndFails) {
  ASSERT_NO_FATAL_FAILURE(StartAndSelectCredentialWithPendingReauth(
      ReauthenticationResult::kFailure));

  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect([consumer_ setLoading:NO]);
  OCMExpect([delegate_ mediator:mediator_
                didFinishWithResult:RemoteActorCredentialSharingResult::
                                        kAuthenticatorFailed])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });

  [fake_reauth_module_ returnMockedReauthenticationResult];
  EXPECT_TRUE(finished_future.Wait());
  EXPECT_FALSE(sharing_service_.HasPendingShare());
}

// Tests that selecting a credential shares directly without prompting when the
// async availability check reports that device reauthentication is unavailable.
TEST_P(RemoteActorCredentialBottomSheetMediatorReauthTest,
       TestReauthNotRequiredSharesDirectly) {
  fake_reauth_module_.canAttempt = NO;
  ASSERT_NO_FATAL_FAILURE(StartShareAndSelectCredential());
  EXPECT_EQ(fake_reauth_module_.localizedReasonForAuthentication, nil);

  OCMExpect([consumer_ showConfirmationState]);
  sharing_service_.CompleteShare(/*success=*/true);
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  task_environment_.FastForwardUntilNoTasksRemain();
}

// Tests that cancelling while the async reauthentication availability check is
// in flight cancels the flow without prompting or sharing and records
// `kUserCancelledDialog` once in the controller histograms.
TEST_P(RemoteActorCredentialBottomSheetMediatorReauthTest,
       TestCancelDuringReauthCheckCancelsFlow) {
  RequireManualReauth(ReauthenticationResult::kSuccess);
  ASSERT_NO_FATAL_FAILURE(StartAndSelectSavedCredential());

  base::HistogramTester histogram_tester;
  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::
                                    kUserCancelledDialog]);
  [mediator_ didCancel];
  EXPECT_OCMOCK_VERIFY(delegate_);

  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(fake_reauth_module_.localizedReasonForAuthentication, nil);
  EXPECT_FALSE(sharing_service_.HasPendingShare());
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
}

// Tests that disconnecting while the async reauthentication availability check
// is in flight records `kUserCancelledDialog` once and ignores the late result
// without prompting, sharing, or notifying the delegate.
TEST_P(RemoteActorCredentialBottomSheetMediatorReauthTest,
       TestDisconnectDuringReauthCheckDropsLateResult) {
  RequireManualReauth(ReauthenticationResult::kSuccess);
  ASSERT_NO_FATAL_FAILURE(StartAndSelectSavedCredential());

  base::HistogramTester histogram_tester;
  [mediator_ disconnect];
  task_environment_.FastForwardUntilNoTasksRemain();

  EXPECT_EQ(fake_reauth_module_.localizedReasonForAuthentication, nil);
  EXPECT_FALSE(sharing_service_.HasPendingShare());
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    RemoteActorCredentialBottomSheetMediatorReauthTest);

// Tests that a successful share shows the checkmark in place of the spinner and
// only notifies the delegate once the checkmark has been shown.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestSharingSuccessShowsConfirmationBeforeFinishing) {
  ASSERT_NO_FATAL_FAILURE(ShareCredentialAndWaitForConfirmation());
  password_manager::RemoteActorConfig expected_config =
      password_manager::GetRemoteActorConfig(
          password_manager::RemoteActorType::kGemini);
  ASSERT_TRUE(sharing_service_.last_params().has_value());
  EXPECT_EQ(sharing_service_.last_params()->actor_oauth_client_id,
            expected_config.oauth_client_id);
  EXPECT_EQ(sharing_service_.last_params()->task_namespace_id,
            expected_config.task_namespace_id);
  EXPECT_OCMOCK_VERIFY(delegate_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  task_environment_.FastForwardUntilNoTasksRemain();
}

// Tests that leaving the sheet while the checkmark is shown reports a
// cancellation, and that the pending success is not reported afterwards.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDidCancelDuringConfirmationReportsCancellation) {
  base::HistogramTester histogram_tester;
  ASSERT_NO_FATAL_FAILURE(ShareCredentialAndWaitForConfirmation());

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::
                                    kUserCancelledDialog]);
  [mediator_ didCancel];
  EXPECT_OCMOCK_VERIFY(delegate_);

  // The delegate is not notified a second time.
  task_environment_.FastForwardUntilNoTasksRemain();

  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingResultHistogram,
      RemoteActorCredentialSharingResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kSuccess, 1);
}

// Tests that cancelling while a share request is in flight records
// `kUserCancelledDialog` once in the controller histograms and ignores any late
// completion.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDidCancelDuringShareInFlightLogsCancelledOnce) {
  ASSERT_NO_FATAL_FAILURE(StartShareAndSelectCredential());

  base::HistogramTester histogram_tester;
  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::
                                    kUserCancelledDialog]);
  [mediator_ didCancel];
  [mediator_ disconnect];
  sharing_service_.CompleteShare(/*success=*/true);
  task_environment_.FastForwardUntilNoTasksRemain();

  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
}

// Tests that disconnecting while a share request is in flight records
// `kUserCancelledDialog` once in the controller histograms.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDisconnectDuringShareInFlightLogsCancelledOnce) {
  ASSERT_NO_FATAL_FAILURE(StartShareAndSelectCredential());

  base::HistogramTester histogram_tester;
  [mediator_ disconnect];

  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
}

// Tests that disconnecting while the checkmark is shown reports the success
// instead of a cancellation.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDisconnectDuringConfirmationReportsSuccess) {
  ASSERT_NO_FATAL_FAILURE(ShareCredentialAndWaitForConfirmation());

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  [mediator_ disconnect];
}

// Tests that finishing the confirmation announcement reports success
// immediately, without waiting for the fallback delay, and only once.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestConfirmationAnnouncementFinishedReportsSuccessImmediately) {
  ASSERT_NO_FATAL_FAILURE(
      ShareCredentialAndWaitForConfirmation(base::Seconds(5)));

  task_environment_.FastForwardBy(base::Milliseconds(500));
  EXPECT_OCMOCK_VERIFY(delegate_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  [mediator_ didFinishConfirmationAnnouncement];
  EXPECT_OCMOCK_VERIFY(delegate_);

  // The delegate is not notified a second time.
  task_environment_.FastForwardUntilNoTasksRemain();
}

// Tests that the confirmation is dismissed after the fallback delay if the
// announcement never finishes.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestConfirmationAnnouncementNeverFinishedReportsSuccessAfterFallback) {
  ASSERT_NO_FATAL_FAILURE(
      ShareCredentialAndWaitForConfirmation(base::Seconds(5)));

  task_environment_.FastForwardBy(base::Milliseconds(4999));
  EXPECT_OCMOCK_VERIFY(delegate_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  task_environment_.FastForwardBy(base::Milliseconds(1));
}

// Tests that `didFinishConfirmationAnnouncement` is a no-op when the mediator
// is not waiting in the confirmation state.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestConfirmationAnnouncementFinishedOutsideConfirmationIsNoOp) {
  [mediator_ didFinishConfirmationAnnouncement];
  EXPECT_OCMOCK_VERIFY(delegate_);
}

// Tests that receiving the final sharing result stops the loading state.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestSharingResultStopsLoading) {
  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  mediator_.consumer = consumer_;

  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect([consumer_ setLoading:NO]);
  OCMExpect([delegate_ mediator:mediator_
                didFinishWithResult:RemoteActorCredentialSharingResult::
                                        kUserIdentityOrSyncStateInvalid])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });

  [mediator_ start];
  EXPECT_TRUE(finished_future.Wait());
}

// Tests that the mediator sends the domain to the consumer as soon as it is
// set, before any credential is received.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestSetConsumerSendsDomain) {
  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);

  mediator_.consumer = consumer_;
}

// Tests that a request holding a full origin shows the host only, without a
// duplicated scheme.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestSetConsumerSendsHostForFullOrigin) {
  [mediator_ disconnect];
  mediator_ = CreateMediator(kTestOrigin);
  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);

  mediator_.consumer = consumer_;
}

// Tests that a request holding an HTTPS origin with a non-default port shows
// the port.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestSetConsumerSendsPortForHttpsOrigin) {
  [mediator_ disconnect];
  mediator_ = CreateMediator("https://instacart.com:8443");
  OCMExpect([consumer_ setDomain:@"instacart.com:8443"]);

  mediator_.consumer = consumer_;
}

// Tests that a request that does not hold a valid origin shows an empty domain.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestSetConsumerSendsEmptyDomainForInvalidOrigin) {
  [mediator_ disconnect];
  mediator_ = CreateMediator("http://instacart.com:8080");
  OCMExpect([consumer_ setDomain:@""]);

  mediator_.consumer = consumer_;
}

// Tests that the mediator exposes every provided credential as a suggestion,
// and notifies the consumer.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestParsesCredentialsAndNotifiesConsumer) {
  std::vector<std::unique_ptr<password_manager::PasswordForm>> credentials;
  credentials.push_back(CreateTestForm(kUsername1, kPassword1));
  credentials.push_back(CreateTestForm(kUsername2, kPassword2));

  ShowCredentialSelection(std::move(credentials));

  EXPECT_FALSE(selection_future_.IsReady());

  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  OCMExpect([consumer_
      setSuggestions:[OCMArg checkWithBlock:^BOOL(
                                 NSArray<FormSuggestion*>* suggestions) {
        return suggestions.count == 2 &&
               [suggestions[0].value
                   isEqualToString:base::SysUTF16ToNSString(kUsername1)] &&
               [suggestions[1].value
                   isEqualToString:base::SysUTF16ToNSString(kUsername2)];
      }]]);
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg isNotNil]]);

  mediator_.consumer = consumer_;
  EXPECT_NSEQ(consumer_, mediator_.consumer);
}

// Tests that a consumer set before credentials arrive is notified once the
// credentials are received.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestConsumerSetBeforeCredentialsIsNotifiedOnArrival) {
  OCMExpect([consumer_ setDomain:[OCMArg any]]);
  mediator_.consumer = consumer_;

  OCMExpect([consumer_ setSuggestions:[OCMArg any]]);
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg isNotNil]]);

  std::vector<std::unique_ptr<password_manager::PasswordForm>> credentials;
  credentials.push_back(CreateTestForm(kUsername1, kPassword1));
  [sharing_delegate()
      showCredentialSelectionWithCredentials:std::move(credentials)
                                      origin:url::Origin::Create(
                                                 GURL(kTestOrigin))
                                    callback:base::DoNothing()];
}

// Tests that an opaque origin falls back to the default globe favicon.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestOpaqueOriginUsesFallbackFavicon) {
  std::vector<std::unique_ptr<password_manager::PasswordForm>> credentials;
  credentials.push_back(CreateTestForm(kUsername1, kPassword1));

  [sharing_delegate()
      showCredentialSelectionWithCredentials:std::move(credentials)
                                      origin:url::Origin()
                                    callback:base::DoNothing()];

  OCMExpect([consumer_ setDomain:[OCMArg any]]);
  OCMExpect([consumer_ setSuggestions:[OCMArg any]]);
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg isNotNil]]);

  mediator_.consumer = consumer_;
}

// Tests that selecting a credential by index returns the matching form to the
// controller.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDidSelectCredentialAtIndexReturnsCredential) {
  std::vector<std::unique_ptr<password_manager::PasswordForm>> credentials;
  credentials.push_back(CreateTestForm(kUsername1, kPassword1));
  credentials.push_back(CreateTestForm(kUsername2, kPassword2));
  ShowCredentialSelection(std::move(credentials));

  [mediator_ didSelectCredentialAtIndex:1];

  const CredentialOrError& result = selection_future_.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(kUsername2, result->username_value);
  EXPECT_EQ(kPassword2, result->password_value);
}

// Tests that selecting a credential puts the consumer in the loading state.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDidSelectCredentialShowsLoading) {
  std::vector<std::unique_ptr<password_manager::PasswordForm>> credentials;
  credentials.push_back(CreateTestForm(kUsername1, kPassword1));
  ShowCredentialSelection(std::move(credentials));

  OCMExpect([consumer_ setDomain:[OCMArg any]]);
  OCMExpect([consumer_ setSuggestions:[OCMArg any]]);
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg isNotNil]]);
  mediator_.consumer = consumer_;

  OCMExpect([consumer_ setLoading:YES]);
  [mediator_ didSelectCredentialAtIndex:0];

  EXPECT_TRUE(selection_future_.Wait());
}

// Tests that canceling returns `kUserCancelledDialog` to the controller.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDidCancelReportsCancellation) {
  std::vector<std::unique_ptr<password_manager::PasswordForm>> credentials;
  credentials.push_back(CreateTestForm(kUsername1, kPassword1));
  ShowCredentialSelection(std::move(credentials));

  [mediator_ didCancel];

  const CredentialOrError& result = selection_future_.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(RemoteActorCredentialSharingResult::kUserCancelledDialog,
            result.error());
}

// Tests that canceling when no selection callback is pending notifies the
// delegate that the flow finished with `kUserCancelledDialog`.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDidCancelWithoutPendingCallbackNotifiesDelegate) {
  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::
                                    kUserCancelledDialog]);

  [mediator_ didCancel];
}

// Tests that disconnecting while a selection is pending resolves the callback
// with `kUserCancelledDialog`.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDisconnectReportsCancellation) {
  std::vector<std::unique_ptr<password_manager::PasswordForm>> credentials;
  credentials.push_back(CreateTestForm(kUsername1, kPassword1));
  ShowCredentialSelection(std::move(credentials));

  [mediator_ disconnect];

  const CredentialOrError& result = selection_future_.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(RemoteActorCredentialSharingResult::kUserCancelledDialog,
            result.error());
}

// Tests that finding no saved passwords shows the no saved passwords state
// instead of finishing when `kRemoteActorCredentialSharingNoPasswordsUI` is
// enabled, and that leaving the sheet then reports `kNoPasswordsFound`.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestNoPasswordsFoundShowsNoSavedPasswords) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kRemoteActorCredentialSharingNoPasswordsUI);
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser();
  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  mediator_.consumer = consumer_;

  ASSERT_NO_FATAL_FAILURE(StartAndWaitForNoSavedPasswords());
  EXPECT_OCMOCK_VERIFY(delegate_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::
                                    kNoPasswordsFound]);
  [mediator_ didCancel];
}

// Tests that finding no saved passwords finishes immediately with
// `kNoPasswordsFound` without showing the no saved passwords UI when
// `kRemoteActorCredentialSharingNoPasswordsUI` is disabled.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestNoPasswordsFoundFinishesImmediatelyWhenFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::kRemoteActorCredentialSharingNoPasswordsUI);
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser();
  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  mediator_.consumer = consumer_;

  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect([consumer_ setLoading:NO]);
  OCMExpect([delegate_ mediator:mediator_
                didFinishWithResult:RemoteActorCredentialSharingResult::
                                        kNoPasswordsFound])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });

  [mediator_ start];
  EXPECT_TRUE(finished_future.Wait());
}

// Tests that starting the mediator with `new_credential_options` saves the
// password to the account store and finishes immediately on success without
// waiting for a confirmation checkmark delay.
TEST_F(
    RemoteActorCredentialBottomSheetMediatorTest,
    TestStartWithNewCredentialSavesToAccountStoreAndSharesWithoutConfirmationDelay) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, std::make_pair(kProvidedUsername, kProvidedPassword));

  ASSERT_NO_FATAL_FAILURE(StartAndWaitForShare());
  password_manager::RemoteActorConfig expected_config =
      password_manager::GetRemoteActorConfig(
          password_manager::RemoteActorType::kGemini);
  ASSERT_TRUE(sharing_service_.last_params().has_value());
  EXPECT_EQ(sharing_service_.last_params()->password_data.username_value(),
            kProvidedUsername);
  EXPECT_EQ(sharing_service_.last_params()->password_data.password_value(),
            kProvidedPassword);
  EXPECT_EQ(sharing_service_.last_params()->actor_oauth_client_id,
            expected_config.oauth_client_id);
  EXPECT_EQ(sharing_service_.last_params()->task_namespace_id,
            expected_config.task_namespace_id);

  ASSERT_NO_FATAL_FAILURE(CompleteShareAndExpectSuccess());
  ASSERT_NO_FATAL_FAILURE(ExpectOnlyProvidedCredentialSaved(
      account_store_.get(),
      password_manager::PasswordForm::Store::kAccountStore));
  EXPECT_TRUE(password_manager::GetAllLoginsSync(profile_store_.get()).empty());
}

// Tests that starting the mediator with `new_credential_options` fails with
// `kNoSyncOrAccountStorage` when account storage is inactive.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestStartWithNewCredentialNoSyncOrAccountStorageFails) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  sync_service_.GetUserSettings()->SetSelectedTypes(/*sync_everything=*/false,
                                                    {});
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, std::make_pair(kProvidedUsername, kProvidedPassword));

  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect([delegate_ mediator:mediator_
                didFinishWithResult:RemoteActorCredentialSharingResult::
                                        kNoSyncOrAccountStorage])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });

  [mediator_ start];
  ASSERT_TRUE(finished_future.Wait());
  EXPECT_FALSE(sharing_service_.HasPendingShare());
  EXPECT_TRUE(password_manager::GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(password_manager::GetAllLoginsSync(profile_store_.get()).empty());
}

// Tests that starting the mediator with `new_credential_options` having an
// empty password fails with `kOtherError` without saving or sharing.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestStartWithNewCredentialEmptyPasswordFails) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, std::make_pair(kProvidedUsername, ""));

  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect(
      [delegate_ mediator:mediator_
          didFinishWithResult:RemoteActorCredentialSharingResult::kOtherError])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });

  [mediator_ start];
  ASSERT_TRUE(finished_future.Wait());
  EXPECT_FALSE(sharing_service_.HasPendingShare());
  EXPECT_TRUE(password_manager::GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(password_manager::GetAllLoginsSync(profile_store_.get()).empty());
}

// Tests that starting the mediator with `new_credential_options` fails with
// `kBlockedByPolicy` without saving or sharing when password saving is disabled
// by enterprise policy.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestStartWithNewCredentialBlockedByEnterprisePolicyFails) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  pref_service_.SetManagedPref(
      password_manager::prefs::kCredentialsEnableService, base::Value(false));
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, std::make_pair(kProvidedUsername, kProvidedPassword));

  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect([delegate_ mediator:mediator_
                didFinishWithResult:RemoteActorCredentialSharingResult::
                                        kBlockedByPolicy])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });

  [mediator_ start];
  ASSERT_TRUE(finished_future.Wait());
  EXPECT_FALSE(sharing_service_.HasPendingShare());
  EXPECT_TRUE(password_manager::GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(password_manager::GetAllLoginsSync(profile_store_.get()).empty());
}

// Tests that starting the mediator with `new_credential_options` fails with
// `kOtherError` without uploading to Passbox when an entry for the same signon
// realm and username already exists.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestStartWithNewCredentialExistingCredentialFailsWithOtherError) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  base::test::TestFuture<void> added_future;
  account_store_->AddLogin(password_manager::FromPasswordForm(*CreateTestForm(
                               kProvidedUsername16, u"existing_pass")),
                           added_future.GetCallback());
  ASSERT_TRUE(added_future.Wait());

  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, std::make_pair(kProvidedUsername, kProvidedPassword));

  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect(
      [delegate_ mediator:mediator_
          didFinishWithResult:RemoteActorCredentialSharingResult::kOtherError])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });

  [mediator_ start];
  ASSERT_TRUE(finished_future.Wait());
  EXPECT_FALSE(sharing_service_.HasPendingShare());
  password_manager::TestPasswordStore::PasswordMap account_logins =
      password_manager::GetAllLoginsSync(account_store_.get());
  ASSERT_EQ(account_logins.size(), 1u);
  ASSERT_TRUE(account_logins.contains(kTestSignonRealm));
  const std::vector<password_manager::PasswordForm>& forms =
      account_logins.at(kTestSignonRealm);
  ASSERT_EQ(forms.size(), 1u);
  EXPECT_EQ(base::UTF16ToUTF8(forms[0].username_value), kProvidedUsername);
  EXPECT_EQ(forms[0].password_value,
            password_manager::PasswordString(u"existing_pass"));
}

// Tests that a Passbox upload failure reports `kSharingFailed` without saving
// the provided credential to GPM.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestStartWithNewCredentialSharingFailedDoesNotSaveToStore) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, std::make_pair(kProvidedUsername, kProvidedPassword));

  ASSERT_NO_FATAL_FAILURE(StartAndWaitForShare());

  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect([delegate_ mediator:mediator_
                didFinishWithResult:RemoteActorCredentialSharingResult::
                                        kSharingFailed])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });
  sharing_service_.CompleteShare(/*success=*/false);
  ASSERT_TRUE(finished_future.Wait());
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_TRUE(password_manager::GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(password_manager::GetAllLoginsSync(profile_store_.get()).empty());
}

// Tests that cancelling while a new-credential share is in flight cancels the
// saving controller so late share completion does not save to GPM or notify the
// delegate again.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDidCancelDuringNewCredentialShareInFlightReportsCancellation) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, std::make_pair(kProvidedUsername, kProvidedPassword));

  ASSERT_NO_FATAL_FAILURE(StartAndWaitForShare());

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::
                                    kUserCancelledDialog]);
  [mediator_ didCancel];
  [mediator_ disconnect];
  sharing_service_.CompleteShare(/*success=*/true);
  task_environment_.FastForwardUntilNoTasksRemain();

  EXPECT_TRUE(password_manager::GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(password_manager::GetAllLoginsSync(profile_store_.get()).empty());
}

// Tests that calling `-disconnect` while a new-credential share is in flight
// cancels the saving controller so late share completion neither writes to GPM
// nor notifies the delegate.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestDisconnectDuringNewCredentialShareInFlightCancelsSave) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, std::make_pair(kProvidedUsername, kProvidedPassword));

  ASSERT_NO_FATAL_FAILURE(StartAndWaitForShare());

  [mediator_ disconnect];
  sharing_service_.CompleteShare(/*success=*/true);
  task_environment_.FastForwardUntilNoTasksRemain();

  EXPECT_TRUE(password_manager::GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(password_manager::GetAllLoginsSync(profile_store_.get()).empty());
}

// Tests that when `kRemoteActorCredentialSharingUploadNewCredential` is
// disabled, starting the mediator with `new_credential_options` saves the
// password to the account store and completes with `kSuccess` without calling
// `SharePassword()`.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestStartWithNewCredentialUploadFlagDisabledSavesWithoutSharing) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential},
      {password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, std::make_pair(kProvidedUsername, kProvidedPassword));

  base::test::TestFuture<void> finished_future;
  base::RepeatingClosure finished_callback =
      finished_future.GetRepeatingCallback();
  OCMExpect(
      [delegate_ mediator:mediator_
          didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess])
      .andDo(^(NSInvocation*) {
        finished_callback.Run();
      });

  [mediator_ start];
  ASSERT_TRUE(finished_future.Wait());
  EXPECT_OCMOCK_VERIFY(delegate_);
  EXPECT_FALSE(sharing_service_.HasPendingShare());
  EXPECT_FALSE(sharing_service_.last_params().has_value());
  ASSERT_NO_FATAL_FAILURE(ExpectOnlyProvidedCredentialSaved(
      account_store_.get(),
      password_manager::PasswordForm::Store::kAccountStore));
  EXPECT_TRUE(password_manager::GetAllLoginsSync(profile_store_.get()).empty());
}

// Tests that when `user_has_already_consented` is true,
// `kRemoteActorCredentialSharingAlreadyConsented` is enabled, and only one
// credential matches, the mediator pushes the suggestion and loading state
// immediately, skips device reauthentication, and finishes with confirmation on
// success.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestAutoShareWithConsentSingleCredentialSucceedsWithoutReauth) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::
          kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountCredential(kUsername1, kPassword1);
  RequireManualReauth(ReauthenticationResult::kSuccess);
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, /*new_credential=*/std::nullopt,
      /*user_has_already_consented=*/true);
  [mediator_ setConfirmationFallbackDelayForTesting:base::Seconds(1)];

  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  mediator_.consumer = consumer_;

  OCMExpect([consumer_
      setSuggestions:[OCMArg checkWithBlock:^BOOL(
                                 NSArray<FormSuggestion*>* suggestions) {
        return suggestions.count == 1 &&
               [suggestions[0].value
                   isEqualToString:base::SysUTF16ToNSString(kUsername1)];
      }]]);
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg any]]);
  OCMExpect([consumer_ showAutoSharingState]);
  OCMExpect([consumer_ setLoading:YES]);

  [mediator_ start];
  ASSERT_TRUE(base::test::RunUntil([&] {
    return sharing_service_.HasPendingShare() ||
           fake_reauth_module_.localizedReasonForAuthentication != nil;
  }));
  EXPECT_EQ(fake_reauth_module_.localizedReasonForAuthentication, nil);
  ASSERT_TRUE(sharing_service_.HasPendingShare());
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([consumer_ showConfirmationState]);
  sharing_service_.CompleteShare(/*success=*/true);
  EXPECT_OCMOCK_VERIFY(consumer_);
  EXPECT_OCMOCK_VERIFY(delegate_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  task_environment_.FastForwardUntilNoTasksRemain();
}

// Tests that attaching the consumer after auto-sharing starts still pushes the
// loading state along with the domain, suggestion, and favicon.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestAutoShareConsumerAttachedAfterStartPushesLoadingState) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::
          kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountCredential(kUsername1, kPassword1);
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, /*new_credential=*/std::nullopt,
      /*user_has_already_consented=*/true);
  [mediator_ setConfirmationFallbackDelayForTesting:base::Seconds(1)];

  [mediator_ start];
  ASSERT_TRUE(sharing_service_.WaitForSharePassword());
  ASSERT_TRUE(sharing_service_.HasPendingShare());

  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  OCMExpect([consumer_ setSuggestions:[OCMArg any]]);
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg isNotNil]]);
  OCMExpect([consumer_ showAutoSharingState]);
  OCMExpect([consumer_ setLoading:YES]);
  mediator_.consumer = consumer_;
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([consumer_ showConfirmationState]);
  sharing_service_.CompleteShare(/*success=*/true);
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  task_environment_.FastForwardUntilNoTasksRemain();
}

// Tests that cancelling while an auto-shared upload is in flight reports
// `kUserCancelledDialog`.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestAutoShareWithConsentCancelWhileUploadingReportsCancelled) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::
          kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountCredential(kUsername1, kPassword1);
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, /*new_credential=*/std::nullopt,
      /*user_has_already_consented=*/true);

  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  mediator_.consumer = consumer_;

  OCMExpect([consumer_ setSuggestions:[OCMArg any]]);
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg any]]);
  OCMExpect([consumer_ showAutoSharingState]);
  OCMExpect([consumer_ setLoading:YES]);

  [mediator_ start];
  ASSERT_TRUE(sharing_service_.WaitForSharePassword());
  ASSERT_TRUE(sharing_service_.HasPendingShare());
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::
                                    kUserCancelledDialog]);
  [mediator_ didCancel];
  EXPECT_OCMOCK_VERIFY(delegate_);

  [mediator_ disconnect];
  if (sharing_service_.HasPendingShare()) {
    sharing_service_.CompleteShare(/*success=*/true);
  }
}

// Tests that upload failure during auto-sharing ends the loading state and
// notifies the delegate with `kSharingFailed`.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestAutoShareWithConsentSharingFailedStopsLoadingAndFinishes) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::
          kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountCredential(kUsername1, kPassword1);
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, /*new_credential=*/std::nullopt,
      /*user_has_already_consented=*/true);

  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  mediator_.consumer = consumer_;

  OCMExpect([consumer_ setSuggestions:[OCMArg any]]);
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg any]]);
  OCMExpect([consumer_ showAutoSharingState]);
  OCMExpect([consumer_ setLoading:YES]);

  [mediator_ start];
  ASSERT_TRUE(sharing_service_.WaitForSharePassword());
  ASSERT_TRUE(sharing_service_.HasPendingShare());
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([consumer_ setLoading:NO]);
  OCMExpect([delegate_
                 mediator:mediator_
      didFinishWithResult:RemoteActorCredentialSharingResult::kSharingFailed]);
  sharing_service_.CompleteShare(/*success=*/false);
}

// Tests that when `user_has_already_consented` is true and no passwords match,
// the mediator still shows the no saved passwords UI.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestAutoShareWithConsentNoPasswordsShowsNoSavedPasswords) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {password_manager::features::
           kRemoteActorCredentialSharingAlreadyConsented,
       password_manager::features::kRemoteActorCredentialSharingNoPasswordsUI},
      {});
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, /*new_credential=*/std::nullopt,
      /*user_has_already_consented=*/true);
  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  mediator_.consumer = consumer_;

  ASSERT_NO_FATAL_FAILURE(StartAndWaitForNoSavedPasswords());
  EXPECT_OCMOCK_VERIFY(delegate_);

  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::
                                    kNoPasswordsFound]);
  [mediator_ didCancel];
}

// Tests that when `user_has_already_consented` is true and multiple credentials
// match, the mediator falls back to interactive selection and device reauth.
TEST_F(
    RemoteActorCredentialBottomSheetMediatorTest,
    TestAutoShareWithConsentMultipleCredentialsUsesNormalSelectionAndReauth) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::
          kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountCredential(kUsername1, kPassword1);
  AddAccountCredential(kUsername2, kPassword2);
  RequireManualReauth(ReauthenticationResult::kSuccess);
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, /*new_credential=*/std::nullopt,
      /*user_has_already_consented=*/true);

  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  mediator_.consumer = consumer_;

  base::test::TestFuture<void> suggestions_future;
  base::RepeatingClosure suggestions_callback =
      suggestions_future.GetRepeatingCallback();
  OCMExpect(
      [consumer_
          setSuggestions:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<FormSuggestion*>* suggestions) {
            return suggestions.count == 2;
          }]])
      .andDo(^(NSInvocation*) {
        suggestions_callback.Run();
      });
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg any]]);

  [mediator_ start];
  ASSERT_TRUE(suggestions_future.Wait());
  EXPECT_OCMOCK_VERIFY(consumer_);
  EXPECT_FALSE(sharing_service_.HasPendingShare());
  EXPECT_EQ(fake_reauth_module_.localizedReasonForAuthentication, nil);

  OCMExpect([consumer_ setLoading:YES]);
  [mediator_ didSelectCredentialAtIndex:1];
  ASSERT_NO_FATAL_FAILURE(WaitForPendingReauth());

  [fake_reauth_module_ returnMockedReauthenticationResult];
  ASSERT_TRUE(sharing_service_.HasPendingShare());

  OCMExpect([consumer_ showConfirmationState]);
  sharing_service_.CompleteShare(/*success=*/true);
  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  task_environment_.FastForwardUntilNoTasksRemain();
}

// Tests that when the `kRemoteActorCredentialSharingAlreadyConsented` kill
// switch is disabled, `user_has_already_consented` is ignored even when only
// one credential matches, falling back to interactive selection and device
// reauth.
TEST_F(RemoteActorCredentialBottomSheetMediatorTest,
       TestAutoShareWithConsentIgnoredWhenFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::
          kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountCredential(kUsername1, kPassword1);
  RequireManualReauth(ReauthenticationResult::kSuccess);
  [mediator_ disconnect];
  mediator_ = CreateMediatorWithSignedInSyncingUser(
      &sharing_service_, /*new_credential=*/std::nullopt,
      /*user_has_already_consented=*/true);

  OCMExpect([consumer_ setDomain:base::SysUTF8ToNSString(kTestDomain)]);
  mediator_.consumer = consumer_;

  base::test::TestFuture<void> suggestions_future;
  base::RepeatingClosure suggestions_callback =
      suggestions_future.GetRepeatingCallback();
  OCMExpect(
      [consumer_
          setSuggestions:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<FormSuggestion*>* suggestions) {
            return suggestions.count == 1;
          }]])
      .andDo(^(NSInvocation*) {
        suggestions_callback.Run();
      });
  OCMExpect([consumer_ setFaviconAttributes:[OCMArg any]]);

  [mediator_ start];
  ASSERT_TRUE(suggestions_future.Wait());
  EXPECT_OCMOCK_VERIFY(consumer_);
  EXPECT_FALSE(sharing_service_.HasPendingShare());
  EXPECT_EQ(fake_reauth_module_.localizedReasonForAuthentication, nil);

  OCMExpect([consumer_ setLoading:YES]);
  [mediator_ didSelectCredentialAtIndex:0];
  ASSERT_NO_FATAL_FAILURE(WaitForPendingReauth());

  [fake_reauth_module_ returnMockedReauthenticationResult];
  ASSERT_TRUE(sharing_service_.HasPendingShare());

  OCMExpect([consumer_ showConfirmationState]);
  sharing_service_.CompleteShare(/*success=*/true);
  OCMExpect([delegate_ mediator:mediator_
            didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess]);
  task_environment_.FastForwardUntilNoTasksRemain();
}
