// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/internal/actor_login_delegate_impl.h"

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/actor_login/internal/actor_login_permission_cleaning_service.h"
#include "components/password_manager/core/browser/actor_login/test/actor_login_test_util.h"
#include "components/password_manager/core/browser/actor_login/test/fake_actor_login_delegate_client.h"
#include "components/password_manager/core/browser/actor_login/test/mock_actor_login_permission_service.h"
#include "components/password_manager/core/browser/actor_login/test/mock_actor_login_quality_logger.h"
#include "components/password_manager/core/browser/fake_form_fetcher.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/form_fetcher.h"
#include "components/password_manager/core/browser/mock_password_form_cache.h"
#include "components/password_manager/core/browser/mock_password_manager.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_save_manager_impl.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/ukm/test_ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/webauthn/android/cred_man_support.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#endif

// TODO(crbug.com/519172533): Write integration tests to check the interaction
// between the delegate, the `ActorLoginSiwgController`, the
// `ActorLoginFederatedCredentialsFetcher`, and the
// `ActorLoginCredentialFiller`.
namespace actor_login {

using autofill::FormData;
using device_reauth::DeviceAuthenticator;
using password_manager::FakeFormFetcher;
using password_manager::MockPasswordFormCache;
using password_manager::MockPasswordManager;
using password_manager::PasswordFormManager;
using password_manager::PasswordManagerDriver;
using password_manager::PasswordManagerInterface;
using password_manager::PasswordSaveManagerImpl;
using testing::_;
using testing::An;
using testing::Eq;
using testing::NiceMock;
using testing::Optional;
using testing::Return;
using testing::ReturnRef;
using testing::WithArg;

namespace {

constexpr char kTestUrl[] = "https://example.com/login";
constexpr char16_t kTestUsername[] = u"username";

template <bool success>
void PostResponse(base::OnceCallback<void(bool)> callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), success));
}

class FakePasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  MOCK_METHOD(password_manager::PasswordManagerInterface*,
              GetPasswordManager,
              (),
              (override, const));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequired,
              (device_reauth::DeviceAuthAvailabilityChecker*),
              (override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequiredLegacy,
              (device_reauth::DeviceAuthenticator*),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>,
              GetDeviceAuthAvailabilityChecker,
              (),
              (override));

  FakePasswordManagerClient() {
    profile_store_ = base::MakeRefCounted<password_manager::TestPasswordStore>(
        password_manager::IsAccountStore(false));
    account_store_ = base::MakeRefCounted<password_manager::TestPasswordStore>(
        password_manager::IsAccountStore(true));
  }
  ~FakePasswordManagerClient() override = default;

  scoped_refptr<password_manager::TestPasswordStore> profile_store() {
    return profile_store_;
  }
  scoped_refptr<password_manager::TestPasswordStore> account_store() {
    return account_store_;
  }

 private:
  // PasswordManagerClient:
  password_manager::PasswordStoreInterface* GetProfilePasswordStore()
      const override {
    return profile_store_.get();
  }
  password_manager::PasswordStoreInterface* GetAccountPasswordStore()
      const override {
    return account_store_.get();
  }
  scoped_refptr<password_manager::TestPasswordStore> profile_store_;
  scoped_refptr<password_manager::TestPasswordStore> account_store_;
};

class MockActorLoginPermissionCleaningService
    : public ActorLoginPermissionCleaningService {
 public:
  MockActorLoginPermissionCleaningService() = default;
  ~MockActorLoginPermissionCleaningService() override = default;
  MOCK_METHOD(void,
              ClearConflictingPermissions,
              (const Credential& credential,
               bool check_federated_credentials,
               base::OnceClosure done_callback),
              (override));
};

class MockPasswordManagerDriver
    : public password_manager::StubPasswordManagerDriver {
 public:
  MockPasswordManagerDriver() = default;
  ~MockPasswordManagerDriver() override = default;
  MOCK_METHOD(const url::Origin&,
              GetLastCommittedOrigin,
              (),
              (const, override));

  MOCK_METHOD(bool, IsInPrimaryMainFrame, (), (const, override));
  MOCK_METHOD(bool, IsNestedWithinFencedFrame, (), (const, override));
  MOCK_METHOD(void,
              CheckViewAreaVisible,
              (autofill::FieldRendererId, base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              FillField,
              (autofill::FieldRendererId,
               const std::u16string&,
               autofill::FieldPropertiesFlags,
               autofill::IsSensitiveValue,
               base::OnceCallback<void(bool)>),
              (override));
};

}  // namespace

class ActorLoginDelegateImplTest : public testing::Test {
 public:
  ActorLoginDelegateImplTest() = default;

  void SetUp() override {
    testing::Test::SetUp();

    ON_CALL(mock_driver_, GetLastCommittedOrigin())
        .WillByDefault(ReturnRef(test_origin_));

#if BUILDFLAG(IS_ANDROID)
    prefs_.registry()->RegisterBooleanPref(
        autofill::prefs::kAutofillUsingPlatformAutofill, false);
    webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
        webauthn::CredManSupport::DISABLED);
#endif

    mock_cleaning_service_ =
        std::make_unique<NiceMock<MockActorLoginPermissionCleaningService>>();
    delegate_client_ = std::make_unique<FakeActorLoginDelegateClient>(
        &prefs_, test_origin_, &client_, mock_cleaning_service_.get());

    delegate_ =
        ActorLoginDelegateImpl::CreateForUserData(delegate_client_.get());

    client_.profile_store()->Init();
    client_.account_store()->Init();
  }

  void TearDown() override {
    client_.profile_store()->ShutdownOnUIThread();
    client_.account_store()->ShutdownOnUIThread();
    base::RunLoop().RunUntilIdle();

    delegate_client_->WebContentsDestroyed();
    delegate_ = nullptr;
    delegate_client_.reset();
    mock_cleaning_service_.reset();
  }

  scoped_refptr<MockActorLoginQualityLogger> mqls_logger() {
    return mock_mqls_logger;
  }

  void SetUpActorCredentialFillerDeps() {
    SetUpGetCredentialsDeps();
    ON_CALL(mock_password_manager_, GetClient())
        .WillByDefault(Return(&client_));
    ON_CALL(client_, GetPasswordManager)
        .WillByDefault(Return(&mock_password_manager_));
  }

  void SetUpGetCredentialsDeps() {
    ON_CALL(mock_password_manager_, GetPasswordFormCache())
        .WillByDefault(Return(&mock_form_cache_));
    ON_CALL(mock_form_cache_, GetFormManagers())
        .WillByDefault(Return(base::span(form_managers_)));
    ON_CALL(client_, GetPasswordManager)
        .WillByDefault(Return(&mock_password_manager_));
  }

  void SetUpConflictingPermissions(
      const GURL& url,
      const std::u16string& picked_credential_username) {
    // Set up two credentials with permission to trigger conflicting permissions
    // in `GetCredentials`.
    std::vector<password_manager::PasswordForm> saved_forms;
    password_manager::PasswordForm form1 =
        CreateSavedPasswordForm(url, picked_credential_username);
    form1.actor_login_approved = true;
    saved_forms.push_back(form1);

    password_manager::PasswordForm form2 =
        CreateSavedPasswordForm(url, u"user2");
    form2.actor_login_approved = true;
    saved_forms.push_back(form2);

    form_fetcher_.SetBestMatches(saved_forms);
  }

  std::unique_ptr<PasswordFormManager> CreateFormManagerWithParsedForm(
      const url::Origin& origin,
      const autofill::FormData& form_data,
      MockPasswordManagerDriver& mock_driver) {
    return CreateFormManagerWithParsedForm(origin, form_data, mock_driver,
                                           form_fetcher_);
  }

  std::unique_ptr<PasswordFormManager> CreateFormManagerWithParsedForm(
      const url::Origin& origin,
      const autofill::FormData& form_data,
      MockPasswordManagerDriver& mock_driver,
      FakeFormFetcher& form_fetcher) {
    auto form_manager = std::make_unique<PasswordFormManager>(
        &client_, mock_driver.AsWeakPtr(), form_data, &form_fetcher,
        std::make_unique<PasswordSaveManagerImpl>(&client_),
        /*metrics_recorder=*/nullptr);
    // Force form parsing, otherwise there will be no parsed observed form.
    form_manager->DisableFillingServerPredictionsForTesting();
    form_fetcher.NotifyFetchCompleted();
    return form_manager;
  }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
  FakePasswordManagerClient client_;
  std::unique_ptr<FakeActorLoginDelegateClient> delegate_client_;
  // `raw_ptr` because the delegate client owns it.
  raw_ptr<ActorLoginDelegateImpl> delegate_ = nullptr;
  NiceMock<MockPasswordManager> mock_password_manager_;
  NiceMock<MockPasswordFormCache> mock_form_cache_;
  // Needs to be declared before `form_managers_` to avoid use-after-free.
  // `form_managers_` holds a vector of `PasswordFormManager` instances, which
  // hold a pointer to `form_fetcher_`.
  FakeFormFetcher form_fetcher_;
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers_;
  NiceMock<MockPasswordManagerDriver> mock_driver_;
  url::Origin test_origin_ = url::Origin::Create(GURL(kTestUrl));
  autofill::test::AutofillUnitTestEnvironment autofill_test_environment_{
      {.disable_server_communication = true}};
  scoped_refptr<NiceMock<MockActorLoginQualityLogger>> mock_mqls_logger =
      base::MakeRefCounted<NiceMock<MockActorLoginQualityLogger>>();
  std::unique_ptr<NiceMock<MockActorLoginPermissionCleaningService>>
      mock_cleaning_service_;
};

TEST_F(ActorLoginDelegateImplTest, GetCredentialsSuccess_FeatureOn) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kActorLogin);
  SetUpGetCredentialsDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());

  base::test::TestFuture<CredentialsOrError> future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(future.Get().value().empty());
}

TEST_F(ActorLoginDelegateImplTest, GetCredentials_NullClient) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kActorLogin);
  SetUpGetCredentialsDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers()).Times(0);

  // Create a delegate with nullptr client.
  delegate_client_->WebContentsDestroyed();
  delegate_ = nullptr;
  delegate_client_ = std::make_unique<FakeActorLoginDelegateClient>(
      &prefs_, test_origin_, nullptr, mock_cleaning_service_.get());
  delegate_ = ActorLoginDelegateImpl::CreateForUserData(delegate_client_.get());

  base::test::TestFuture<CredentialsOrError> future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(future.Get().value().empty());
}

TEST_F(ActorLoginDelegateImplTest, GetCredentials_NullClient_HasPasswords) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  std::vector<password_manager::PasswordForm> saved_forms;
  saved_forms.push_back(CreateSavedPasswordForm(url, kTestUsername));
  form_fetcher_.SetBestMatches(saved_forms);
  SetUpGetCredentialsDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers()).Times(0);

  // Create a delegate with nullptr client.
  delegate_client_->WebContentsDestroyed();
  delegate_ = nullptr;
  delegate_client_ = std::make_unique<FakeActorLoginDelegateClient>(
      &prefs_, test_origin_, nullptr, mock_cleaning_service_.get());
  delegate_ = ActorLoginDelegateImpl::CreateForUserData(delegate_client_.get());

  base::test::TestFuture<CredentialsOrError> future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(future.Get().value().empty());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ActorLoginDelegateImplTest,
       GetCredentials_UsingThirdPartyPasswordManager) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kActorLogin);

  prefs_.SetBoolean(autofill::prefs::kAutofillUsingPlatformAutofill, true);

  GURL url = GURL(kTestUrl);
  std::vector<password_manager::PasswordForm> saved_forms;
  saved_forms.push_back(CreateSavedPasswordForm(url, kTestUsername));
  form_fetcher_.SetBestMatches(saved_forms);

  SetUpGetCredentialsDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers()).Times(0);

  base::test::TestFuture<CredentialsOrError> future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(future.Get().value().empty());
}
#endif

TEST_F(ActorLoginDelegateImplTest, GetCredentialsLogsDomainAndLanguage) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kActorLogin);
  SetUpGetCredentialsDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());
  EXPECT_CALL(*mqls_logger(),
              SetDomainAndLanguage(_, Eq(GURL("https://example.com/"))));
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), base::DoNothing());
}

TEST_F(ActorLoginDelegateImplTest, GetCredentials_FeatureOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::kActorLogin);
  base::test::TestFuture<CredentialsOrError> future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(future.Get().value().empty());
}

TEST_F(ActorLoginDelegateImplTest, GetCredentialsServiceBusy) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kActorLogin);
  SetUpActorCredentialFillerDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());

  // Start the first request.
  base::test::TestFuture<CredentialsOrError> first_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), first_future.GetCallback());
  // Immediately try to start a second request, which should fail.
  base::test::TestFuture<CredentialsOrError> second_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), second_future.GetCallback());

  ASSERT_FALSE(second_future.Get().has_value());
  EXPECT_EQ(second_future.Get().error(), ActorLoginError::kServiceBusy);

  ASSERT_TRUE(first_future.Get().has_value());
}

TEST_F(ActorLoginDelegateImplTest, AttemptLogin_FeatureOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);

  base::test::TestFuture<LoginStatusResultOrError> future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), ActorLoginError::kFeatureDisabled);
}

TEST_F(ActorLoginDelegateImplTest, AttemptLogin_FeatureOn) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);

  SetUpActorCredentialFillerDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());

  base::test::TestFuture<LoginStatusResultOrError> future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorNoSigninForm);
}

TEST_F(ActorLoginDelegateImplTest, AttemptLoginLogsDomainAndLanguage) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL("https://example.com");
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);

  SetUpActorCredentialFillerDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());

  EXPECT_CALL(*mqls_logger(),
              SetDomainAndLanguage(_, Eq(GURL("https://example.com/"))));
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), base::DoNothing(),
      /*action_sequence_delegate=*/nullptr);
}

TEST_F(ActorLoginDelegateImplTest, AttemptLoginServiceBusy_FeatureOn) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);

  SetUpActorCredentialFillerDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());

  // Start the first request (`AttemptLogin`).
  base::test::TestFuture<LoginStatusResultOrError> first_future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(),
      first_future.GetCallback(), /*action_sequence_delegate=*/nullptr);
  // Immediately try to start a second request of the same type.
  base::test::TestFuture<LoginStatusResultOrError> second_future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(),
      second_future.GetCallback(), /*action_sequence_delegate=*/nullptr);

  // Immediately try to start a `GetCredentials` request (different type).
  base::test::TestFuture<CredentialsOrError> third_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), third_future.GetCallback());

  // Both second and third request should be rejected as any request makes the
  // service busy.
  ASSERT_FALSE(second_future.Get().has_value());
  EXPECT_EQ(second_future.Get().error(), ActorLoginError::kServiceBusy);
  ASSERT_FALSE(third_future.Get().has_value());
  EXPECT_EQ(third_future.Get().error(), ActorLoginError::kServiceBusy);

  // Expect the first request to be answered.
  ASSERT_TRUE(first_future.Get().has_value());
}

TEST_F(ActorLoginDelegateImplTest, CallbacksAreResetAfterCompletion_FeatureOn) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  SetUpActorCredentialFillerDeps();
  // Two calls to GetCredentials and two to AttemptLogin result
  // in four calls to GetFormManagers.
  EXPECT_CALL(mock_form_cache_, GetFormManagers()).Times(4);

  // First `GetCredentials` call.
  base::test::TestFuture<CredentialsOrError> future1;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), future1.GetCallback());
  ASSERT_TRUE(future1.Get().has_value());

  // Second `GetCredentials` call should now be possible.
  base::test::TestFuture<CredentialsOrError> future2;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), future2.GetCallback());
  ASSERT_TRUE(future2.Get().has_value());

  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);

  // First `AttemptLogin` call.
  base::test::TestFuture<LoginStatusResultOrError> future3;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future3.GetCallback(),
      /*action_sequence_delegate=*/nullptr);
  ASSERT_TRUE(future3.Get().has_value());

  // Second `AttemptLogin` call should now be possible.
  base::test::TestFuture<LoginStatusResultOrError> future4;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future4.GetCallback(),
      /*action_sequence_delegate=*/nullptr);
  ASSERT_TRUE(future4.Get().has_value());
}

TEST_F(ActorLoginDelegateImplTest, GetCredentialsAndAttemptLogin) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);

  SetUpActorCredentialFillerDeps();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto get_credentials_callback =
      base::BindLambdaForTesting([&](CredentialsOrError result) {
        ASSERT_TRUE(result.has_value());
        delegate_->AttemptLogin(
            credential, false, mqls_logger(), base::TimeTicks::Now(),
            /*frame_filling_started_cb=*/base::DoNothing(),
            future.GetCallback(), /*action_sequence_delegate=*/nullptr);
      });

  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_credentials_callback);

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorNoSigninForm);
}

TEST_F(ActorLoginDelegateImplTest,
       AttemptLoginLeavesServiceAvailableForSynchronousUse) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);

  SetUpActorCredentialFillerDeps();

  base::test::TestFuture<CredentialsOrError> future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(),
      base::BindLambdaForTesting([&](LoginStatusResultOrError result) {
        ASSERT_TRUE(result.has_value());
        delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                                  mqls_logger(), future.GetCallback());
      }),
      /*action_sequence_delegate=*/nullptr);
  ASSERT_TRUE(future.Get().has_value());
}

TEST_F(ActorLoginDelegateImplTest, ContextDestroyedDuringAttemptLogin) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);

  SetUpActorCredentialFillerDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());

  base::test::TestFuture<LoginStatusResultOrError> future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);

  delegate_client_->WebContentsDestroyed();
  delegate_ = nullptr;
  task_environment_.RunUntilIdle();
  // The callback should never be invoked because the
  // delegate was destroyed.
  EXPECT_FALSE(future.IsReady());
}

#if !BUILDFLAG(IS_ANDROID)
class ActorLoginDelegateImplReauthTest : public base::test::WithFeatureOverride,
                                         public ActorLoginDelegateImplTest {
 public:
  ActorLoginDelegateImplReauthTest()
      : base::test::WithFeatureOverride(
            password_manager::features::kDeviceReauthRefactor) {}

  bool IsRefactorEnabled() const { return IsParamFeatureEnabled(); }

  void SetUp() override {
    ActorLoginDelegateImplTest::SetUp();
    actor_login_feature_list_.InitAndEnableFeature(
        password_manager::features::kActorLogin);
  }

 private:
  base::test::ScopedFeatureList actor_login_feature_list_;
};

// If the window is not active and reauth before filling is required,
// `AttemptLogin` should return LoginStatusResult::kErrorDeviceReauthRequired.
TEST_P(ActorLoginDelegateImplReauthTest, FillingReauthRequiredWindowNotActive) {
  const url::Origin origin = url::Origin::Create(GURL(kTestUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  std::vector<password_manager::PasswordForm> saved_forms;
  saved_forms.push_back(
      CreateSavedPasswordForm(origin.GetURL(), kTestUsername));
  form_fetcher_.SetBestMatches(saved_forms);

  // Make sure that all the conditions for filling are fulfilled.
  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_));

  SetUpActorCredentialFillerDeps();

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));
  ON_CALL(client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client_, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client_, IsReauthBeforeFillingRequired)
      .Times(IsRefactorEnabled() ? 1 : 0);
  EXPECT_CALL(client_, IsReauthBeforeFillingRequiredLegacy)
      .Times(IsRefactorEnabled() ? 0 : 1);

  base::test::TestFuture<LoginStatusResultOrError> future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(),
            LoginStatusResult::kErrorDeviceReauthRequired);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(ActorLoginDelegateImplReauthTest);
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ActorLoginDelegateImplTest, RecordActorLoginMetricsNoCredentials) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  SetUpActorCredentialFillerDeps();

  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());
  ASSERT_TRUE(get_creds_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      "Actor.Login.AccountTypesShown",
      static_cast<int>(ActorLoginAccountTypes::kNone), 1);
  histogram_tester.ExpectUniqueSample("Actor.Login.NumAccountsShown", 0, 1);
  histogram_tester.ExpectTotalCount("Actor.Login.GetCredentialsLatency", 1);

  // UKM should be recorded because no credentials were returned and the
  // delegate resets metrics_helper_ in that case.
  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::Actor_Login::kEntryName);
  ASSERT_EQ(1u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_Login::kAccountTypesShownName,
      static_cast<int>(ActorLoginAccountTypes::kNone));
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_Login::kNumAccountsShownName, 0);
}

TEST_F(ActorLoginDelegateImplTest,
       RecordActorLoginMetricsWithCredentialsNotShown) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);

  SetUpActorCredentialFillerDeps();

  base::test::TestFuture<CredentialsOrError> future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());

  // Currently no sign in form means the account is not displayed.
  histogram_tester.ExpectBucketCount(
      "Actor.Login.AccountTypesShown",
      static_cast<int>(ActorLoginAccountTypes::kNone), 1);
  histogram_tester.ExpectBucketCount("Actor.Login.NumAccountsShown", 0, 1);

  // UKM should be recorded because no credentials were could be displayed.
  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::Actor_Login::kEntryName);
  ASSERT_EQ(1u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_Login::kAccountTypesShownName,
      static_cast<int>(ActorLoginAccountTypes::kNone));
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_Login::kNumAccountsShownName, 0);
}

TEST_F(ActorLoginDelegateImplTest, RecordActorLoginMetricsOnAttemptLogin) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);
  credential.type = CredentialType::kPassword;
  credential.has_persistent_permission = true;

  SetUpActorCredentialFillerDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());

  base::test::TestFuture<LoginStatusResultOrError> future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);

  ASSERT_TRUE(future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      "Actor.Login.SelectedAccountType",
      static_cast<int>(ActorLoginSelectedAccountType::kPassword), 1);
  histogram_tester.ExpectUniqueSample("Actor.Login.AccountAutoSelected", true,
                                      1);

  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::Actor_Login::kEntryName);
  ASSERT_EQ(1u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_Login::kSelectedAccountTypeName,
      static_cast<int>(ActorLoginSelectedAccountType::kPassword));
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_Login::kAccountAutoSelectedName, true);
}

TEST_F(ActorLoginDelegateImplTest,
       RecordActorLoginMetricsOnFederatedAttemptLogin) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);
  credential.type = CredentialType::kFederated;
  FederationDetail& federation_detail = credential.federation_detail.emplace();
  federation_detail.idp_origin =
      url::Origin::Create(GURL("https://accounts.google.com"));
  federation_detail.account_id = "12345";

  SetUpActorCredentialFillerDeps();

  base::test::TestFuture<LoginStatusResultOrError> future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);
  ASSERT_TRUE(future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      "Actor.Login.SelectedAccountType",
      static_cast<int>(ActorLoginSelectedAccountType::kFederated), 1);

  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::Actor_Login::kEntryName);
  ASSERT_EQ(1u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_Login::kSelectedAccountTypeName,
      static_cast<int>(ActorLoginSelectedAccountType::kFederated));
}

TEST_F(ActorLoginDelegateImplTest,
       RecordActorLoginMetricsGetCredentialsAndAttemptLogin) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  SetUpActorCredentialFillerDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());
  ASSERT_TRUE(get_creds_future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      "Actor.Login.AccountTypesShown",
      static_cast<int>(ActorLoginAccountTypes::kNone), 1);
  histogram_tester.ExpectUniqueSample("Actor.Login.NumAccountsShown", 0, 1);
  histogram_tester.ExpectTotalCount("Actor.Login.GetCredentialsLatency", 1);

  // UKM should be recorded because no credentials were returned.
  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::Actor_Login::kEntryName);
  ASSERT_EQ(1u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_Login::kAccountTypesShownName,
      static_cast<int>(ActorLoginAccountTypes::kNone));
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Actor_Login::kNumAccountsShownName, 0);

  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);
  credential.has_persistent_permission = true;

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);
  ASSERT_TRUE(attempt_login_future.Wait());

  histogram_tester.ExpectUniqueSample(
      "Actor.Login.SelectedAccountType",
      static_cast<int>(ActorLoginSelectedAccountType::kPassword), 1);
  histogram_tester.ExpectUniqueSample("Actor.Login.AccountAutoSelected", 1, 1);

  entries =
      ukm_recorder.GetEntriesByName(ukm::builders::Actor_Login::kEntryName);
  ASSERT_EQ(2u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[1], ukm::builders::Actor_Login::kSelectedAccountTypeName,
      static_cast<int>(ActorLoginSelectedAccountType::kPassword));
  ukm_recorder.ExpectEntryMetric(
      entries[1], ukm::builders::Actor_Login::kAccountAutoSelectedName, true);
}

TEST_F(ActorLoginDelegateImplTest,
       AttemptLoginRegistersObserverAndTriggersCleanup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{password_manager::features::kActorLogin,
                            password_manager::features::
                                kActorLoginConflictingPermissionCleanup},
      /*disabled_features=*/{});
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  SetUpConflictingPermissions(url, kTestUsername);

  // Set up a signin form on the page to force the getter into calling
  // the hooked fake fetcher.
  const autofill::FormData form_data = CreateSigninFormData(url);
  form_managers_.push_back(
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_));

  SetUpActorCredentialFillerDeps();
  // Mock driver methods that are called by `GetCredentials` to check
  // whether there is a signin form on the page.
  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  SetUpActorCredentialFillerDeps();

  SetUpConflictingPermissions(url, kTestUsername);

  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  // Call `GetCredentials` first to find conflicting permissions.
  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());

  // Wait until the async visibility checks complete and the fetcher registers
  // as a consumer.
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return form_fetcher_.HasConsumers(); }));

  form_fetcher_.NotifyFetchCompleted();
  ASSERT_TRUE(get_creds_future.Get().has_value());

  EXPECT_CALL(mock_driver_, FillField)
      .WillRepeatedly(WithArg<4>(&PostResponse<true>));

  Credential credential = CreateTestCredential(kTestUsername, url, origin);
  credential.type = CredentialType::kPassword;
  credential.source_site_or_app =
      base::UTF8ToUTF16(url.GetWithEmptyPath().spec());

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/true, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);
  EXPECT_CALL(mock_password_manager_, AddObserver(delegate_.get()));
  ASSERT_TRUE(attempt_login_future.Wait());

  // Now simulate a successful login notification.
  password_manager::PasswordForm form;
  form.url = url;
  form.signon_realm = base::UTF16ToUTF8(credential.source_site_or_app);
  form.username_value = kTestUsername;
  form.actor_login_approved = true;

  EXPECT_CALL(mock_password_manager_, RemoveObserver(delegate_.get()));

  auto* cleaning_service = mock_cleaning_service_.get();
  EXPECT_CALL(*cleaning_service,
              ClearConflictingPermissions(Eq(credential), _, _));
  delegate_->OnLoginSuccessful(form);
}

TEST_F(ActorLoginDelegateImplTest,
       OnLoginSuccessful_MismatchedUsername_NoCleanup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{password_manager::features::kActorLogin,
                            password_manager::features::
                                kActorLoginConflictingPermissionCleanup},
      /*disabled_features=*/{});
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(kTestUsername, url, origin);
  credential.type = CredentialType::kPassword;
  credential.source_site_or_app =
      base::UTF8ToUTF16(url.GetWithEmptyPath().spec());

  SetUpConflictingPermissions(url, kTestUsername);

  // Set up a signin form on the page to force the getter into calling
  // the hooked fake fetcher.
  const autofill::FormData form_data = CreateSigninFormData(url);
  form_managers_.push_back(
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_));

  SetUpActorCredentialFillerDeps();

  // Mock driver methods that are called by `GetCredentials` to check
  // whether there is a signin form on the page.
  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  // Call `GetCredentials` first to find conflicting permissions.
  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());

  // Wait until the async visibility checks complete and the fetcher registers
  // as a consumer.
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return form_fetcher_.HasConsumers(); }));

  form_fetcher_.NotifyFetchCompleted();
  ASSERT_TRUE(get_creds_future.Get().has_value());

  EXPECT_CALL(mock_driver_, FillField)
      .WillRepeatedly(WithArg<4>(&PostResponse<true>));
  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/true, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);

  EXPECT_CALL(mock_password_manager_, AddObserver(delegate_.get()));
  ASSERT_TRUE(attempt_login_future.Wait());

  // Simulate a successful login notification with a DIFFERENT username.
  password_manager::PasswordForm form;
  form.url = url;
  form.username_value = u"wrong_username";
  form.actor_login_approved = true;

  auto* cleaning_service = mock_cleaning_service_.get();
  EXPECT_CALL(*cleaning_service, ClearConflictingPermissions).Times(0);

  delegate_->OnLoginSuccessful(form);
}

TEST_F(ActorLoginDelegateImplTest,
       OnLoginSuccessful_MismatchedRealm_NoCleanup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{password_manager::features::kActorLogin,
                            password_manager::features::
                                kActorLoginConflictingPermissionCleanup},
      /*disabled_features=*/{});

  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  SetUpConflictingPermissions(url, kTestUsername);
  // Set up a signin form on the page to force the getter into calling
  // the hooked fake fetcher.
  const autofill::FormData form_data = CreateSigninFormData(url);
  form_managers_.push_back(
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_));

  // Mock driver methods that are called by `GetCredentials` to check
  // whether there is a signin form on the page.
  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  SetUpActorCredentialFillerDeps();

  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  // Call `GetCredentials` first to find conflicting permissions.
  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());

  // Wait until the async visibility checks complete and the fetcher registers
  // as a consumer.
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return form_fetcher_.HasConsumers(); }));

  form_fetcher_.NotifyFetchCompleted();
  ASSERT_TRUE(get_creds_future.Get().has_value());

  EXPECT_CALL(mock_driver_, FillField)
      .WillRepeatedly(WithArg<4>(&PostResponse<true>));

  Credential credential = CreateTestCredential(u"username", url, origin);
  credential.type = CredentialType::kPassword;
  credential.source_site_or_app =
      base::UTF8ToUTF16(url.GetWithEmptyPath().spec());

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/true, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);
  EXPECT_CALL(mock_password_manager_, AddObserver(delegate_.get()));
  ASSERT_TRUE(attempt_login_future.Wait());

  auto* cleaning_service = mock_cleaning_service_.get();
  EXPECT_CALL(*cleaning_service, ClearConflictingPermissions).Times(0);

  password_manager::PasswordForm form;
  form.url = GURL("https://some-other-site.com/");
  form.username_value = kTestUsername;
  form.actor_login_approved = true;
  delegate_->OnLoginSuccessful(form);
}

TEST_F(ActorLoginDelegateImplTest,
       AttemptLoginWithNoConflictingPermissionsDoesNotRegisterObserver) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);

  // Set up a signin form on the page.
  const autofill::FormData form_data = CreateSigninFormData(url);
  auto form_manager =
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_);
  form_managers_.push_back(std::move(form_manager));

  SetUpActorCredentialFillerDeps();

  // Make sure that all conditions for the form to fill are fulfilled.
  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  EXPECT_CALL(mock_driver_, FillField)
      .WillRepeatedly(WithArg<4>(&PostResponse<true>));

  Credential credential = CreateTestCredential(u"username", url, origin);
  credential.type = CredentialType::kPassword;
  credential.source_site_or_app =
      base::UTF8ToUTF16(url.GetWithEmptyPath().spec());

  // Expect that AddObserver is NOT called.
  EXPECT_CALL(mock_password_manager_, AddObserver).Times(0);

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/true, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);

  ASSERT_TRUE(attempt_login_future.Wait());
}

TEST_F(
    ActorLoginDelegateImplTest,
    AttemptLoginWithConflictingPermissionsAndNoStorePermissionDoesNotRegisterObserver) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{password_manager::features::kActorLogin,
                            password_manager::features::
                                kActorLoginConflictingPermissionCleanup},
      /*disabled_features=*/{});
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  SetUpConflictingPermissions(url, kTestUsername);

  // Set up a signin form on the page.
  const autofill::FormData form_data = CreateSigninFormData(url);
  auto form_manager =
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_);
  form_managers_.push_back(std::move(form_manager));

  SetUpActorCredentialFillerDeps();

  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());

  ASSERT_TRUE(
      base::test::RunUntil([this]() { return form_fetcher_.HasConsumers(); }));

  form_fetcher_.NotifyFetchCompleted();
  ASSERT_TRUE(get_creds_future.Get().has_value());

  EXPECT_CALL(mock_driver_, FillField)
      .WillRepeatedly(WithArg<4>(&PostResponse<true>));

  Credential credential = CreateTestCredential(kTestUsername, url, origin);
  credential.type = CredentialType::kPassword;
  credential.source_site_or_app =
      base::UTF8ToUTF16(url.GetWithEmptyPath().spec());

  EXPECT_CALL(mock_password_manager_, AddObserver).Times(0);

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/false, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);

  ASSERT_TRUE(attempt_login_future.Wait());
}

TEST_F(
    ActorLoginDelegateImplTest,
    AttemptLoginWithConflictingPermissionsAndFillingFailureDoesNotRegisterObserver) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{password_manager::features::kActorLogin,
                            password_manager::features::
                                kActorLoginConflictingPermissionCleanup},
      /*disabled_features=*/{});
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  SetUpConflictingPermissions(url, kTestUsername);

  // Set up a signin form on the page.
  const autofill::FormData form_data = CreateSigninFormData(url);
  auto form_manager =
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_);
  form_managers_.push_back(std::move(form_manager));

  SetUpActorCredentialFillerDeps();

  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());

  ASSERT_TRUE(
      base::test::RunUntil([this]() { return form_fetcher_.HasConsumers(); }));

  form_fetcher_.NotifyFetchCompleted();
  ASSERT_TRUE(get_creds_future.Get().has_value());

  // Make FillField return false (failure).
  EXPECT_CALL(mock_driver_, FillField)
      .WillRepeatedly(WithArg<4>(&PostResponse<false>));

  Credential credential = CreateTestCredential(kTestUsername, url, origin);
  credential.type = CredentialType::kPassword;
  credential.source_site_or_app =
      base::UTF8ToUTF16(url.GetWithEmptyPath().spec());

  // Expect that AddObserver is NOT called.
  EXPECT_CALL(mock_password_manager_, AddObserver).Times(0);

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/true, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);

  ASSERT_TRUE(attempt_login_future.Wait());
}

TEST_F(ActorLoginDelegateImplTest,
       GetCredentialsWithSiwgButtonFetchesFederated) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kActorLogin);
  SetUpGetCredentialsDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());

  base::test::TestFuture<CredentialsOrError> future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/true,
                            mqls_logger(), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  ASSERT_EQ(future.Get().value().size(), 1u);

  const Credential expected =
      delegate_client_->GetExpectedFederatedCredentials()[0];
  const Credential actual = future.Get().value()[0];
  EXPECT_EQ(actual.username, expected.username);
  EXPECT_EQ(actual.type, expected.type);
  EXPECT_EQ(actual.source_site_or_app, expected.source_site_or_app);
  EXPECT_EQ(actual.federation_detail, expected.federation_detail);
}

TEST_F(ActorLoginDelegateImplTest,
       GetCredentialsWithoutSiwgButtonSkipsFederated) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::kActorLogin);
  SetUpGetCredentialsDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers());

  base::test::TestFuture<CredentialsOrError> future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(future.Get().value().empty());
}

TEST_F(ActorLoginDelegateImplTest, RemovedOnUserTakeover) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);

  SetUpGetCredentialsDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  SetUpActorCredentialFillerDeps();

  // Invoke AttemptLogin with a federated credential
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  Credential credential = CreateTestCredential(u"username", url, origin);
  credential.type = CredentialType::kFederated;
  FederationDetail& federation_detail = credential.federation_detail.emplace();
  federation_detail.idp_origin =
      url::Origin::Create(GURL("https://accounts.google.com"));
  federation_detail.account_id = "12345";

  EXPECT_FALSE(delegate_client_->has_on_released_callback());
  EXPECT_FALSE(
      delegate_client_->is_remove_federated_embedder_login_request_called());

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/false, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);

  // Verify that the delegate client's `RemoveFederatedEmbedderLoginRequest` has
  // not been called yet.
  ASSERT_TRUE(delegate_client_->has_on_released_callback());
  EXPECT_FALSE(
      delegate_client_->is_remove_federated_embedder_login_request_called());

  // Simulate control state change to trigger the callback.
  delegate_client_->TriggerControlStateReleasedCallback();

  ASSERT_TRUE(attempt_login_future.Wait());

  // Verify that the delegate client's `RemoveFederatedEmbedderLoginRequest` has
  // been called.
  EXPECT_TRUE(
      delegate_client_->is_remove_federated_embedder_login_request_called());
}

TEST_F(ActorLoginDelegateImplTest,
       SuccessfulContinuationClearsConflictingPermissions) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {password_manager::features::kActorLogin,
       password_manager::features::kActorLoginConflictingPermissionCleanup},
      /*disabled_features=*/{});

  auto* mock_cleaning_service = mock_cleaning_service_.get();
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  SetUpConflictingPermissions(url, kTestUsername);

  // Set up a signin form on the page to force the getter into calling
  // the hooked fake fetcher.
  const autofill::FormData form_data = CreateSigninFormData(url);
  form_managers_.push_back(
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_));

  // Mock driver methods that are called by `GetCredentials` to check
  // whether there is a signin form on the page.
  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  SetUpActorCredentialFillerDeps();

  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  // Call `GetCredentials` first to find conflicting permissions.
  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());

  // Wait until the async visibility checks complete and the fetcher registers
  // as a consumer.
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return form_fetcher_.HasConsumers(); }));

  form_fetcher_.NotifyFetchCompleted();
  ASSERT_TRUE(get_creds_future.Get().has_value());

  Credential credential = CreateTestCredential(kTestUsername, url, origin);
  credential.type = CredentialType::kFederated;
  FederationDetail federation_detail;
  federation_detail.idp_origin =
      url::Origin::Create(GURL("https://accounts.google.com"));
  federation_detail.account_id = "12345";
  credential.federation_detail = federation_detail;

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_client_->set_test_requires_federated_button_click(true);
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/true, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);

  ASSERT_TRUE(attempt_login_future.Wait());
  ASSERT_TRUE(attempt_login_future.Get().has_value());
  EXPECT_EQ(attempt_login_future.Get().value(),
            LoginStatusResult::kRequiresButtonClick);

  EXPECT_CALL(*mock_cleaning_service,
              ClearConflictingPermissions(Eq(credential), _, _));
  delegate_client_->ClickSiwgButton(true);
}

TEST_F(ActorLoginDelegateImplTest, FailedFederatedLoginDoesntClearPermissions) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {password_manager::features::kActorLogin,
       password_manager::features::kActorLoginConflictingPermissionCleanup},
      /*disabled_features=*/{});

  auto* mock_cleaning_service = mock_cleaning_service_.get();
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  SetUpConflictingPermissions(url, kTestUsername);

  // Set up a signin form on the page to force the getter into calling
  // the hooked fake fetcher.
  const autofill::FormData form_data = CreateSigninFormData(url);
  form_managers_.push_back(
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_));

  // Mock driver methods that are called by `GetCredentials` to check
  // whether there is a signin form on the page.
  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  SetUpActorCredentialFillerDeps();

  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  // Call `GetCredentials` first to find conflicting permissions.
  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());

  // Wait until the async visibility checks complete and the fetcher registers
  // as a consumer.
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return form_fetcher_.HasConsumers(); }));

  form_fetcher_.NotifyFetchCompleted();
  ASSERT_TRUE(get_creds_future.Get().has_value());

  Credential credential = CreateTestCredential(u"username", url, origin);
  credential.type = CredentialType::kFederated;
  FederationDetail federation_detail;
  federation_detail.idp_origin =
      url::Origin::Create(GURL("https://accounts.google.com"));
  federation_detail.account_id = "12345";
  credential.federation_detail = federation_detail;

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_client_->set_test_requires_federated_button_click(true);
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/true, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);

  ASSERT_TRUE(attempt_login_future.Wait());
  ASSERT_TRUE(attempt_login_future.Get().has_value());
  EXPECT_EQ(attempt_login_future.Get().value(),
            LoginStatusResult::kRequiresButtonClick);

  EXPECT_CALL(*mock_cleaning_service, ClearConflictingPermissions).Times(0);
  delegate_client_->ClickSiwgButton(false);
}

TEST_F(ActorLoginDelegateImplTest,
       PrimaryPageChangedDuringPasswordAttemptLogin) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  const Credential credential =
      CreateTestCredential(kTestUsername, url, origin);
  const autofill::FormData form_data = CreateSigninFormData(url);

  std::vector<password_manager::PasswordForm> saved_forms;
  saved_forms.push_back(CreateSavedPasswordForm(url, kTestUsername));
  form_fetcher_.SetBestMatches(saved_forms);

  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));

  form_managers_.clear();
  form_managers_.push_back(
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_));

  SetUpActorCredentialFillerDeps();
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers_)));

  base::test::TestFuture<LoginStatusResultOrError> future;
  delegate_->AttemptLogin(
      credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);

  // Trigger page navigation event.
  delegate_client_->PrimaryPageChanged();

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(),
            LoginStatusResult::kErrorPageChangedDuringFilling);
}

TEST_F(ActorLoginDelegateImplTest,
       GetCredentialsRecoversWhenNonOwnedFormFetcherDestroyedMidFetch) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  const GURL url(kTestUrl);

  client_.profile_store()->AddLogin(password_manager::FromPasswordForm(
      CreateSavedPasswordForm(url, kTestUsername)));

  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  SetUpGetCredentialsDeps();
  ON_CALL(mock_form_cache_, GetFormManagers())
      .WillByDefault(
          [this]() -> base::span<const std::unique_ptr<PasswordFormManager>> {
            return form_managers_;
          });

  class TrackingFakeFormFetcher : public FakeFormFetcher {
   public:
    // FormFetcher:
    base::CallbackListSubscription RegisterDestructionCallback(
        base::OnceClosure callback) override {
      destruction_callback_registered_ = true;
      return FakeFormFetcher::RegisterDestructionCallback(std::move(callback));
    }

    bool destruction_callback_registered() const {
      return destruction_callback_registered_;
    }

   private:
    bool destruction_callback_registered_ = false;
  };

  auto local_form_fetcher = std::make_unique<TrackingFakeFormFetcher>();
  base::ScopedClosureRunner clear_form_managers(
      base::BindLambdaForTesting([&] { form_managers_.clear(); }));
  form_managers_.push_back(
      CreateFormManagerWithParsedForm(test_origin_, CreateSigninFormData(url),
                                      mock_driver_, *local_form_fetcher));

  local_form_fetcher->Fetch();
  ASSERT_EQ(local_form_fetcher->GetState(),
            password_manager::FormFetcher::State::WAITING);

  base::test::TestFuture<CredentialsOrError> first_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), first_future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return local_form_fetcher->destruction_callback_registered(); }));

  // Destroy the `PasswordFormManager` and its `FormFetcher` while the tab stays
  // open.
  clear_form_managers.RunAndReset();
  ASSERT_TRUE(local_form_fetcher->HasConsumers());
  local_form_fetcher.reset();

  ASSERT_TRUE(first_future.Wait());
  ASSERT_TRUE(first_future.Get().has_value());
  ASSERT_EQ(first_future.Get().value().size(), 1u);
  EXPECT_EQ(first_future.Get().value()[0].username, kTestUsername);
  EXPECT_FALSE(first_future.Get().value()[0].immediatelyAvailableToLogin);

  // Subsequent requests must succeed instead of getting stuck in
  // `kServiceBusy`.
  base::test::TestFuture<CredentialsOrError> second_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), second_future.GetCallback());
  ASSERT_TRUE(second_future.Wait());
  EXPECT_TRUE(second_future.Get().has_value());
}

TEST_F(ActorLoginDelegateImplTest, AuthorizeFilling_FeatureOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::kActorLogin);
  const GURL url(kTestUrl);
  const url::Origin origin = url::Origin::Create(url);
  const Credential credential =
      CreateTestCredential(kTestUsername, url, origin);
  base::test::TestFuture<PasswordOrError> future;
  delegate_->AuthorizeFilling(credential, mock_driver_.AsWeakPtr(),
                              future.GetCallback());

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), AuthorizeFillingError::kFeatureDisabled);
}

TEST_F(ActorLoginDelegateImplTest,
       AuthorizeFilling_InvalidTabInterfaceAfterContextDestroyed) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  delegate_->OnContextDestroyed();
  const GURL url(kTestUrl);
  const url::Origin origin = url::Origin::Create(url);
  const Credential credential =
      CreateTestCredential(kTestUsername, url, origin);
  base::test::TestFuture<PasswordOrError> future;
  delegate_->AuthorizeFilling(credential, mock_driver_.AsWeakPtr(),
                              future.GetCallback());

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), AuthorizeFillingError::kInvalidTabInterface);
}

TEST_F(ActorLoginDelegateImplTest,
       AuthorizeFilling_ServiceBusyWhileGetCredentialsActive) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  SetUpGetCredentialsDeps();
  base::test::TestFuture<CredentialsOrError> get_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_future.GetCallback());

  const GURL url(kTestUrl);
  const url::Origin origin = url::Origin::Create(url);
  const Credential credential =
      CreateTestCredential(kTestUsername, url, origin);
  base::test::TestFuture<PasswordOrError> authorize_future;
  delegate_->AuthorizeFilling(credential, mock_driver_.AsWeakPtr(),
                              authorize_future.GetCallback());

  ASSERT_FALSE(authorize_future.Get().has_value());
  EXPECT_EQ(authorize_future.Get().error(),
            AuthorizeFillingError::kServiceBusy);
  ASSERT_TRUE(get_future.Wait());
}

TEST_F(ActorLoginDelegateImplTest, AuthorizeFillingReturnsServiceBusy) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  const Credential credential =
      CreateTestCredential(kTestUsername, url, origin);

  base::test::TestFuture<PasswordOrError> first_future;
  delegate_->AuthorizeFilling(credential, mock_driver_.AsWeakPtr(),
                              first_future.GetCallback());

  base::test::TestFuture<PasswordOrError> second_future;
  delegate_->AuthorizeFilling(credential, mock_driver_.AsWeakPtr(),
                              second_future.GetCallback());

  ASSERT_FALSE(second_future.Get().has_value());
  EXPECT_EQ(second_future.Get().error(), AuthorizeFillingError::kServiceBusy);
}

TEST_F(ActorLoginDelegateImplTest,
       GetCredentials_ServiceBusyWhileAuthorizeFillingActive) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  const GURL url(kTestUrl);
  const url::Origin origin = url::Origin::Create(url);
  const Credential credential =
      CreateTestCredential(kTestUsername, url, origin);

  base::test::TestFuture<PasswordOrError> authorize_future;
  delegate_->AuthorizeFilling(credential, mock_driver_.AsWeakPtr(),
                              authorize_future.GetCallback());

  base::test::TestFuture<CredentialsOrError> get_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_future.GetCallback());

  ASSERT_FALSE(get_future.Get().has_value());
  EXPECT_EQ(get_future.Get().error(), ActorLoginError::kServiceBusy);
}

TEST_F(ActorLoginDelegateImplTest,
       AttemptLogin_ServiceBusyWhileAuthorizeFillingActive) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  const GURL url(kTestUrl);
  const url::Origin origin = url::Origin::Create(url);
  const Credential credential =
      CreateTestCredential(kTestUsername, url, origin);

  base::test::TestFuture<PasswordOrError> authorize_future;
  delegate_->AuthorizeFilling(credential, mock_driver_.AsWeakPtr(),
                              authorize_future.GetCallback());

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/false, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);

  ASSERT_FALSE(attempt_login_future.Get().has_value());
  EXPECT_EQ(attempt_login_future.Get().error(), ActorLoginError::kServiceBusy);
}

TEST_F(ActorLoginDelegateImplTest, AuthorizeFillingAbortsOnContextDestroyed) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  const Credential credential =
      CreateTestCredential(kTestUsername, url, origin);

  base::test::TestFuture<PasswordOrError> future;
  delegate_->AuthorizeFilling(credential, mock_driver_.AsWeakPtr(),
                              future.GetCallback());

  delegate_->OnContextDestroyed();

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), AuthorizeFillingError::kInvalidTabInterface);
}

TEST_F(ActorLoginDelegateImplTest, AuthorizeFillingAbortsOnPrimaryPageChanged) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  const Credential credential =
      CreateTestCredential(kTestUsername, url, origin);

  base::test::TestFuture<PasswordOrError> future;
  delegate_->AuthorizeFilling(credential, mock_driver_.AsWeakPtr(),
                              future.GetCallback());

  delegate_client_->PrimaryPageChanged();

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), AuthorizeFillingError::kPageChanged);
}

// The page changes when the password is already on its way to the caller.
TEST_F(ActorLoginDelegateImplTest,
       AuthorizeFillingDropsPasswordOnPrimaryPageChanged) {
  base::test::ScopedFeatureList feature_list(
      password_manager::features::kActorLogin);
  const GURL url(kTestUrl);
  const url::Origin origin = url::Origin::Create(url);
  client_.profile_store()->AddLogin(password_manager::FromPasswordForm(
      CreateSavedPasswordForm(url, kTestUsername, u"password")));

  // This is the last check before the password is returned. The task posted
  // here runs before the one that delivers the password.
  base::test::TestFuture<PasswordOrError> next_future;
  const auto change_page = [&]() {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          delegate_->OnPrimaryPageChanged();
          delegate_->AuthorizeFilling(
              CreateTestCredential(u"unsaved_user", url, origin),
              mock_driver_.AsWeakPtr(), next_future.GetCallback());
        }));
    return false;
  };
  ON_CALL(client_, IsReauthBeforeFillingRequired).WillByDefault(change_page);

  base::test::TestFuture<PasswordOrError> future;
  delegate_->AuthorizeFilling(CreateTestCredential(kTestUsername, url, origin),
                              mock_driver_.AsWeakPtr(), future.GetCallback());

  EXPECT_EQ(future.Get(),
            base::unexpected(AuthorizeFillingError::kPageChanged));
  // The password isn't delivered to the next request either.
  EXPECT_EQ(next_future.Get(),
            base::unexpected(AuthorizeFillingError::kInvalidCredential));
}

TEST_F(ActorLoginDelegateImplTest,
       AuthorizeFillingDoesNotAffectAttemptedLogin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{password_manager::features::kActorLogin,
                            password_manager::features::
                                kActorLoginConflictingPermissionCleanup},
      /*disabled_features=*/{});
  GURL url = GURL(kTestUrl);
  url::Origin origin = url::Origin::Create(url);
  SetUpConflictingPermissions(url, kTestUsername);

  // Set up a signin form on the page to force the getter into calling
  // the hooked fake fetcher.
  const autofill::FormData form_data = CreateSigninFormData(url);
  form_managers_.push_back(
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_));

  // Mock driver methods that are called by `GetCredentials` to check
  // whether there is a signin form on the page.
  ON_CALL(mock_driver_, GetLastCommittedOrigin())
      .WillByDefault(ReturnRef(origin));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(mock_driver_, IsNestedWithinFencedFrame).WillByDefault(Return(false));
  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  SetUpActorCredentialFillerDeps();

  EXPECT_CALL(mock_form_cache_, GetFormManagers())
      .WillRepeatedly(Return(base::span(form_managers_)));

  // Call `GetCredentials` first to find conflicting permissions.
  base::test::TestFuture<CredentialsOrError> get_creds_future;
  delegate_->GetCredentials(/*has_sign_in_with_google_button=*/false,
                            mqls_logger(), get_creds_future.GetCallback());

  // Wait until the async visibility checks complete and the fetcher registers
  // as a consumer.
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return form_fetcher_.HasConsumers(); }));

  form_fetcher_.NotifyFetchCompleted();
  ASSERT_TRUE(get_creds_future.Get().has_value());

  EXPECT_CALL(mock_driver_, FillField)
      .WillRepeatedly(WithArg<4>(&PostResponse<true>));

  Credential credential = CreateTestCredential(kTestUsername, url, origin);
  credential.type = CredentialType::kPassword;
  credential.source_site_or_app =
      base::UTF8ToUTF16(url.GetWithEmptyPath().spec());

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  delegate_->AttemptLogin(
      credential, /*should_store_permission=*/true, mqls_logger(),
      base::TimeTicks::Now(), /*frame_filling_started_cb=*/base::DoNothing(),
      attempt_login_future.GetCallback(), /*action_sequence_delegate=*/nullptr);
  EXPECT_CALL(mock_password_manager_, AddObserver(delegate_.get()));
  ASSERT_TRUE(attempt_login_future.Wait());

  // Request the password of another credential while waiting for the result of
  // the login, and let the request fail.
  base::test::TestFuture<PasswordOrError> authorize_future;
  delegate_->AuthorizeFilling(CreateTestCredential(u"user2", url, origin),
                              mock_driver_.AsWeakPtr(),
                              authorize_future.GetCallback());
  delegate_->OnPrimaryPageChanged();
  ASSERT_FALSE(authorize_future.Get().has_value());

  // The login result is still handled for the attempted credential.
  password_manager::PasswordForm form;
  form.url = url;
  form.signon_realm = base::UTF16ToUTF8(credential.source_site_or_app);
  form.username_value = kTestUsername;
  form.actor_login_approved = true;

  EXPECT_CALL(mock_password_manager_, RemoveObserver(delegate_.get()));

  auto* cleaning_service = mock_cleaning_service_.get();
  EXPECT_CALL(*cleaning_service,
              ClearConflictingPermissions(Eq(credential), _, _));
  delegate_->OnLoginSuccessful(form);
}

}  // namespace actor_login
