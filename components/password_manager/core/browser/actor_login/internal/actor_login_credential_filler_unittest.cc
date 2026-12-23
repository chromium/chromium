// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "components/password_manager/core/browser/actor_login/internal/actor_login_credential_filler.h"

#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/affiliations/core/browser/mock_affiliation_service.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/signatures.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/optimization_guide/proto/features/actor_login.pb.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/actor_login/test/actor_login_test_util.h"
#include "components/password_manager/core/browser/actor_login/test/mock_actor_login_quality_logger.h"
#include "components/password_manager/core/browser/fake_form_fetcher.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/mock_password_form_cache.h"
#include "components/password_manager/core/browser/mock_password_manager.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_save_manager_impl.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "components/proto_extras/proto_matchers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/webauthn/android/cred_man_support.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace actor_login {

using autofill::FormData;
using autofill::FormFieldData;
using autofill::test::CreateTestFormField;
using base::test::EqualsProto;
using base::test::RunOnceCallback;
using base::test::RunOnceCallbackRepeatedly;
using device_reauth::DeviceAuthAvailabilityChecker;
using device_reauth::DeviceAuthenticator;
using device_reauth::MockDeviceAuthAvailabilityChecker;
using device_reauth::MockDeviceAuthenticator;
using password_manager::FakeFormFetcher;
using password_manager::MockPasswordFormCache;
using password_manager::MockPasswordManager;
using password_manager::PasswordForm;
using password_manager::PasswordFormCache;
using password_manager::PasswordFormManager;
using password_manager::PasswordManagerInterface;
using password_manager::PasswordSaveManagerImpl;
using password_manager::StubPasswordManagerClient;
using password_manager::StubPasswordManagerDriver;
using testing::_;
using testing::ByMove;
using testing::DoAll;
using testing::ElementsAre;
using testing::Eq;
using testing::Invoke;
using testing::Matcher;
using testing::Return;
using testing::ReturnRef;
using testing::WithArg;

namespace {

using AttemptLoginDetails =
    optimization_guide::proto::ActorLoginQuality_AttemptLoginDetails;
using FillingFormResult = optimization_guide::proto::
    ActorLoginQuality_AttemptLoginDetails_FillingFormResult;
using ParsedFormDetails =
    optimization_guide::proto::ActorLoginQuality_ParsedFormDetails;
using FieldData =
    optimization_guide::proto::ActorLoginQuality_FormData_FieldData;

Matcher<AttemptLoginDetails> EqualsAttemptLoginDetails(
    const AttemptLoginDetails& expected) {
  std::vector<testing::Matcher<const FillingFormResult&>> form_result_matchers;
  form_result_matchers.reserve(expected.filling_form_result().size());
  for (const auto& result : expected.filling_form_result()) {
    form_result_matchers.push_back(EqualsProto(result));
  }

  std::vector<testing::Matcher<const ParsedFormDetails&>> parsed_form_matchers;
  parsed_form_matchers.reserve(expected.parsed_form_details().size());
  for (const auto& detail : expected.parsed_form_details()) {
    parsed_form_matchers.push_back(EqualsProto(detail));
  }

  return testing::AllOf(
      testing::Property("outcome", &AttemptLoginDetails::outcome,
                        expected.outcome()),
      testing::Property("attempt_login_time_ms",
                        &AttemptLoginDetails::attempt_login_time_ms,
                        expected.attempt_login_time_ms()),
      testing::Property(
          "filling_form_result", &AttemptLoginDetails::filling_form_result,
          testing::UnorderedElementsAreArray(form_result_matchers)),
      testing::Property(
          "parsed_form_details", &AttemptLoginDetails::parsed_form_details,
          testing::UnorderedElementsAreArray(parsed_form_matchers)));
}

constexpr char16_t kTestUsername[] = u"username";
constexpr char16_t kTestPassword[] = u"password";
constexpr char kLoginUrl[] = "https://example.com/login";

class MockStubPasswordManagerDriver
    : public password_manager::StubPasswordManagerDriver {
 public:
  MOCK_METHOD(const url::Origin&,
              GetLastCommittedOrigin,
              (),
              (const, override));
  MOCK_METHOD(void,
              FillField,
              (autofill::FieldRendererId,
               const std::u16string&,
               autofill::FieldPropertiesFlags,
               autofill::IsSensitiveValue,
               base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(bool, IsDirectChildOfPrimaryMainFrame, (), (const, override));
  MOCK_METHOD(bool, IsInPrimaryMainFrame, (), (const, override));
  MOCK_METHOD(bool, IsNestedWithinFencedFrame, (), (const, override));
  MOCK_METHOD(bool, HasCrossOriginAncestor, (), (const, override));
  MOCK_METHOD(PasswordManagerInterface*, GetPasswordManager, (), (override));
  MOCK_METHOD(void,
              CheckViewAreaVisible,
              (autofill::FieldRendererId, base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(int, GetFrameId, (), (const, override));
};

class MockPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  MOCK_METHOD(const PasswordManagerInterface*,
              GetPasswordManager,
              (),
              (const, override));
  MOCK_METHOD(bool, IsFillingEnabled, (const url::Origin&), (const, override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequired,
              (DeviceAuthAvailabilityChecker*),
              (override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequiredLegacy,
              (DeviceAuthenticator*),
              (override));
  MOCK_METHOD(std::unique_ptr<DeviceAuthAvailabilityChecker>,
              GetDeviceAuthAvailabilityChecker,
              (),
              (override));
  MOCK_METHOD(std::unique_ptr<DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));
  MOCK_METHOD(affiliations::AffiliationService*,
              GetAffiliationService,
              (),
              (override));
};

template <bool success>
void PostResponse(base::OnceCallback<void(bool)> callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), success));
}

void SetSavedCredential(FakeFormFetcher* form_fetcher,
                        const GURL& url,
                        const std::u16string& username,
                        const std::u16string& password) {
  PasswordForm form = CreateSavedPasswordForm(url, username, password);
  form_fetcher->SetBestMatches({std::move(form)});
}

MockDeviceAuthenticator* SetUpDeviceAuthenticatorToRequireReauth(
    const MockPasswordManagerClient& client,
    bool is_refactor_enabled,
    bool expect_reauth = true) {
  // Set up the device authenticator and pretend that reauth before
  // filling is required.
  auto mock_device_authenticator = std::make_unique<MockDeviceAuthenticator>();
  MockDeviceAuthenticator* weak_device_authenticator =
      mock_device_authenticator.get();
  if (expect_reauth || !is_refactor_enabled) {
    EXPECT_CALL(client, GetDeviceAuthenticator)
        .WillOnce(Return(ByMove(std::move(mock_device_authenticator))));
  } else {
    EXPECT_CALL(client, GetDeviceAuthenticator).Times(0);
  }

  ON_CALL(client, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client, IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled ? 1 : 0);
  EXPECT_CALL(client, IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled ? 0 : 1);
  return weak_device_authenticator;
}

}  // namespace

class ActorLoginCredentialFillerTestBase : public ::testing::Test {
 public:
  ActorLoginCredentialFillerTestBase() = default;
  ~ActorLoginCredentialFillerTestBase() override = default;

  void SetUp() override {
    ON_CALL(mock_client_, GetPasswordManager)
        .WillByDefault(Return(&mock_password_manager_));
    ON_CALL(mock_password_manager_, GetPasswordFormCache())
        .WillByDefault(Return(&mock_form_cache_));
    ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
    ON_CALL(mock_driver_, IsDirectChildOfPrimaryMainFrame)
        .WillByDefault(Return(true));
    ON_CALL(mock_driver_, GetPasswordManager)
        .WillByDefault(Return(&mock_password_manager_));
    ON_CALL(mock_driver_, GetFrameId).WillByDefault(Return(42));
    ON_CALL(mock_driver_, GetLastCommittedOrigin())
        .WillByDefault(ReturnRef(main_frame_origin_));
    // Assume that by default all fields are visible.
    ON_CALL(mock_driver_, CheckViewAreaVisible)
        .WillByDefault(WithArg<1>(&PostResponse<true>));

    ON_CALL(mock_password_manager_, GetClient())
        .WillByDefault(Return(&mock_client_));
    ON_CALL(mock_client_, IsFillingEnabled).WillByDefault(Return(true));
    ON_CALL(mock_client_, IsReauthBeforeFillingRequired)
        .WillByDefault(Return(false));
    ON_CALL(mock_client_, IsReauthBeforeFillingRequiredLegacy)
        .WillByDefault(Return(false));
    ON_CALL(mock_client_, GetAffiliationService)
        .WillByDefault(Return(&mock_affiliation_service_));
#if BUILDFLAG(IS_ANDROID)
    webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
        webauthn::CredManSupport::DISABLED);
#endif  // BUILDFLAG(IS_ANDROID)
  }

  scoped_refptr<MockActorLoginQualityLogger> mqls_logger() {
    return mock_mqls_logger_;
  }

  std::unique_ptr<PasswordFormManager> CreateFormManagerWithParsedForm(
      const url::Origin& origin,
      const autofill::FormData& form_data) {
    return CreateFormManagerWithParsedForm(origin, form_data, mock_driver_,
                                           form_fetcher_);
  }

  std::unique_ptr<PasswordFormManager> CreateFormManagerWithParsedForm(
      const url::Origin& origin,
      const autofill::FormData& form_data,
      MockStubPasswordManagerDriver& mock_driver) {
    return CreateFormManagerWithParsedForm(origin, form_data, mock_driver,
                                           form_fetcher_);
  }

  std::unique_ptr<PasswordFormManager> CreateFormManagerWithParsedForm(
      const url::Origin& origin,
      const autofill::FormData& form_data,
      MockStubPasswordManagerDriver& mock_driver,
      FakeFormFetcher& form_fetcher) {
    ON_CALL(mock_driver, GetLastCommittedOrigin())
        .WillByDefault(ReturnRef(origin));
    ON_CALL(mock_driver, GetPasswordManager)
        .WillByDefault(Return(&mock_password_manager_));
    auto form_manager = std::make_unique<PasswordFormManager>(
        &mock_client_, mock_driver.AsWeakPtr(), form_data, &form_fetcher,
        std::make_unique<PasswordSaveManagerImpl>(&mock_client_),
        /*metrics_recorder=*/nullptr);
    // Force form parsing, otherwise there will be no parsed observed form.
    form_manager->DisableFillingServerPredictionsForTesting();
    form_fetcher.NotifyFetchCompleted();
    return form_manager;
  }

 protected:
  // TODO(crbug.com/469054562): Remove this variable and make the usage
  // clearer.
  url::Origin main_frame_origin_ =
      url::Origin::Create(GURL("https://example.com"));

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  autofill::test::AutofillUnitTestEnvironment autofill_test_environment_{
      {.disable_server_communication = true}};
  base::HistogramTester histogram_tester_;
  testing::NiceMock<MockPasswordManager> mock_password_manager_;
  testing::NiceMock<MockPasswordFormCache> mock_form_cache_;
  base::MockCallback<ActorLoginCredentialFiller::IsTaskInFocus>
      mock_is_task_in_focus_;
  testing::NiceMock<MockPasswordManagerClient> mock_client_;
  MockStubPasswordManagerDriver mock_driver_;
  FakeFormFetcher form_fetcher_;
  scoped_refptr<MockActorLoginQualityLogger> mock_mqls_logger_ =
      base::MakeRefCounted<MockActorLoginQualityLogger>();
  testing::NiceMock<affiliations::MockAffiliationService>
      mock_affiliation_service_;
};

class ActorLoginCredentialFillerTest
    : public ActorLoginCredentialFillerTestBase,
      public ::testing::WithParamInterface<bool> {
 public:
  bool should_store_permission() const { return GetParam(); }
};

TEST_P(ActorLoginCredentialFillerTest, NoSigninForm_NoManagers) {
  url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  filler->AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorNoSigninForm);
  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_NO_SIGN_IN_FORM);
  expected_details.set_attempt_login_time_ms(0);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest, PrimaryPageChanged) {
  url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_FILLING_INTERRUPTED_BY_PAGE_CHANGE);
  expected_details.set_attempt_login_time_ms(0);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));

  filler->OnPrimaryPageChanged();

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(),
            LoginStatusResult::kErrorPageChangedDuringFilling);

  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest, NoSigninForm_CrossSiteIframe) {
  url::Origin origin = url::Origin::Create(GURL("https://example.com/login"));
  url::Origin cross_site_origin =
      url::Origin::Create(GURL("https://other.com/login"));
  Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  std::unique_ptr<PasswordFormManager> form_manager =
      CreateFormManagerWithParsedForm(
          cross_site_origin, CreateSigninFormData(cross_site_origin.GetURL()));
  form_managers.push_back(std::move(form_manager));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));
  filler.AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorNoSigninForm);
}

TEST_P(ActorLoginCredentialFillerTest, NoSigninForm_NoParsedForm) {
  url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  FormData form_data = CreateSigninFormData(origin.GetURL());

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  std::unique_ptr<PasswordFormManager> form_manager =
      std::make_unique<PasswordFormManager>(
          &mock_client_, mock_driver_.AsWeakPtr(), form_data, &form_fetcher_,
          std::make_unique<PasswordSaveManagerImpl>(&mock_client_),
          /*metrics_recorder=*/nullptr);

  form_managers.push_back(std::move(form_manager));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));
  filler.AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorNoSigninForm);
}

TEST_P(ActorLoginCredentialFillerTest, NoSigninForm_NotLoginForm) {
  url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  std::unique_ptr<PasswordFormManager> form_manager =
      CreateFormManagerWithParsedForm(
          origin, CreateChangePasswordFormData(origin.GetURL()));
  form_managers.push_back(std::move(form_manager));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  filler.AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorNoSigninForm);
}

TEST_P(ActorLoginCredentialFillerTest,
       CredentialNotSavedForOrigin_MultipleCredentials) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  std::vector<password_manager::PasswordForm> saved_forms;
  saved_forms.push_back(CreateSavedPasswordForm(origin.GetURL(), u"user1"));
  saved_forms.push_back(CreateSavedPasswordForm(origin.GetURL(), u"user2"));
  form_fetcher_.SetBestMatches(saved_forms);  // No matching username

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  filler->AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorInvalidCredential);
  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_INVALID_CREDENTIAL);
  expected_details.set_attempt_login_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *form_managers[0]->GetParsedObservedForm(), /*is_username_visible=*/true,
      /*is_password_visible=*/true);

  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest,
       CredentialNotSavedForOrigin_NoSavedCredentialsForOrigin) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  // No saved forms for this origin (empty vector)
  std::vector<password_manager::PasswordForm> saved_forms;
  form_fetcher_.SetBestMatches(saved_forms);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));
  filler.AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorInvalidCredential);
}

TEST_P(
    ActorLoginCredentialFillerTest,
    CredentialNotSavedForOrigin_SuppliedAndStoredCredentialSavedSiteDiffers) {
  const url::Origin request_origin =
      url::Origin::Create(GURL("https://example.com/login"));
  const Credential credential = CreateTestCredential(
      kTestUsername, GURL("https://otherexample.com"), request_origin);
  const FormData form_data = CreateSigninFormData(request_origin.GetURL());
  // Prepare a saved credential that does match the requested username, but
  // not the site it was saved on.
  std::vector<password_manager::PasswordForm> saved_forms;
  saved_forms.push_back(
      CreateSavedPasswordForm(request_origin.GetURL(), kTestUsername));
  form_fetcher_.SetBestMatches(saved_forms);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(request_origin, form_data));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      request_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  filler.AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorInvalidCredential);
}

TEST_P(ActorLoginCredentialFillerTest, DontFillGroupedMatch) {
  const url::Origin origin =
      url::Origin::Create(GURL("https://example.com/login"));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  std::vector<password_manager::PasswordForm> saved_forms;
  PasswordForm form =
      CreateSavedPasswordForm(GURL("https://otherexample.com"), kTestUsername);
  form.match_type = affiliations::MatchType::kGrouped;
  saved_forms.push_back(std::move(form));
  form_fetcher_.SetBestMatches(saved_forms);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  filler.AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorInvalidCredential);
}

TEST_P(ActorLoginCredentialFillerTest, FillsAndroidAppCredentialMatch) {
  const url::Origin origin =
      url::Origin::Create(GURL("https://example.com/login"));
  Credential credential = CreateTestCredential(kTestUsername, GURL(), origin);
  credential.signon_realm = "android://hash@com.example.android";

  const FormData form_data = CreateSigninFormData(origin.GetURL());

  std::vector<password_manager::PasswordForm> saved_forms;
  PasswordForm form = CreateSavedPasswordForm(GURL(), kTestUsername);
  form.signon_realm = "android://hash@com.example.android";
  saved_forms.push_back(std::move(form));
  form_fetcher_.SetBestMatches(saved_forms);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  EXPECT_CALL(mock_driver_,
              FillField(parsed_form->username_element_renderer_id, _, _,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(parsed_form->password_element_renderer_id, _, _,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerTest,
       InvalidCredential_SuppliedCredentialRequestOriginDiffers) {
  const url::Origin main_frame_origin =
      url::Origin::Create(GURL("https://example.com/login"));
  ON_CALL(mock_driver_, GetLastCommittedOrigin)
      .WillByDefault(ReturnRef(main_frame_origin));

  // The credential was requested on a different origin than the current one.
  const url::Origin request_origin =
      url::Origin::Create(GURL("https://otherexample.com"));
  const Credential credential = CreateTestCredential(
      kTestUsername, request_origin.GetURL(), request_origin);

  // Prepare a saved credential for the form.
  const FormData form_data = CreateSigninFormData(main_frame_origin.GetURL());
  std::vector<password_manager::PasswordForm> saved_forms;
  saved_forms.push_back(
      CreateSavedPasswordForm(main_frame_origin.GetURL(), kTestUsername));
  form_fetcher_.SetBestMatches(saved_forms);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(main_frame_origin, form_data));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      main_frame_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_affiliation_service_, GetAffiliationsAndBranding)
      .WillOnce(base::test::RunOnceCallback<1>(
          std::vector<affiliations::Facet>{}, true));

  filler.AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorInvalidCredential);
}

TEST_P(ActorLoginCredentialFillerTest, DoesntFillFencedFrameForm) {
  const url::Origin origin =
      url::Origin::Create(GURL("https://example.com/login"));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  std::vector<password_manager::PasswordForm> saved_forms;
  saved_forms.push_back(
      CreateSavedPasswordForm(origin.GetURL(), kTestUsername));
  form_fetcher_.SetBestMatches(saved_forms);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, form_data, mock_driver_));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(false));
  EXPECT_CALL(mock_driver_, IsNestedWithinFencedFrame).WillOnce(Return(true));

  filler.AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorNoSigninForm);
}

TEST_P(ActorLoginCredentialFillerTest,
       DoesntFillNestedFrameWithDifferentOrigin) {
  const url::Origin main_frame_origin =
      url::Origin::Create(GURL("https://example.com"));
  const url::Origin form_origin =
      url::Origin::Create(GURL("https://other.com"));
  const Credential credential = CreateTestCredential(
      kTestUsername, main_frame_origin.GetURL(), main_frame_origin);
  const FormData form_data = CreateSigninFormData(form_origin.GetURL());
  SetSavedCredential(&form_fetcher_, main_frame_origin.GetURL(), kTestUsername,
                     kTestPassword);

  ON_CALL(mock_driver_, GetLastCommittedOrigin)
      .WillByDefault(ReturnRef(form_origin));

  // Neither the form frame or its parent are the primary main frame.
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(false));
  EXPECT_CALL(mock_driver_, IsDirectChildOfPrimaryMainFrame)
      .WillRepeatedly(Return(false));

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(form_origin, form_data, mock_driver_));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ;
  ActorLoginCredentialFiller filler(
      main_frame_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kErrorNoSigninForm);
}

TEST_P(ActorLoginCredentialFillerTest, FillsNestedFrameWithSameOrigin) {
  const url::Origin main_frame_origin =
      url::Origin::Create(GURL("https://example.com"));
  const Credential credential = CreateTestCredential(
      kTestUsername, main_frame_origin.GetURL(), main_frame_origin);
  const FormData form_data = CreateSigninFormData(main_frame_origin.GetURL());
  SetSavedCredential(&form_fetcher_, main_frame_origin.GetURL(), kTestUsername,
                     kTestPassword);

  // The form frame's last committed origin is the same as the main frame
  // origin.
  ON_CALL(mock_driver_, GetLastCommittedOrigin)
      .WillByDefault(ReturnRef(main_frame_origin));

  // Neither the form frame or its parent are in the main frame.
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(false));
  EXPECT_CALL(mock_driver_, IsDirectChildOfPrimaryMainFrame)
      .WillRepeatedly(Return(false));

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(
      main_frame_origin, form_data, mock_driver_));
  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      main_frame_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));
  EXPECT_CALL(mock_driver_,
              FillField(parsed_form->username_element_renderer_id, _, _,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(parsed_form->password_element_renderer_id, _, _,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_SUCCESS);
  expected_details.set_attempt_login_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/true, /*is_password_visible=*/true);
  FillingFormResult* form_result = expected_details.add_filling_form_result();
  *form_result->mutable_form_data() = CreateExpectedFormData(*parsed_form);
  form_result->set_was_username_filled(true);
  form_result->set_was_password_filled(true);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

// TODO(crbug.com/539923959): Re-enable on iOS.
#if !BUILDFLAG(IS_IOS)

TEST_P(ActorLoginCredentialFillerTest,
       DoesntFillNestedFrameWithCrossOriginAncestor) {
  const url::Origin main_frame_origin =
      url::Origin::Create(GURL("https://example.com"));
  const Credential credential = CreateTestCredential(
      kTestUsername, main_frame_origin.GetURL(), main_frame_origin);
  const FormData form_data = CreateSigninFormData(main_frame_origin.GetURL());
  SetSavedCredential(&form_fetcher_, main_frame_origin.GetURL(), kTestUsername,
                     kTestPassword);

  // The form frame's last committed origin is the same as the main frame
  // origin, but it is nested inside a cross-origin iframe (A -> B -> A).
  ON_CALL(mock_driver_, GetLastCommittedOrigin)
      .WillByDefault(ReturnRef(main_frame_origin));

  // Neither the form frame or its parent are in the main frame.
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(false));
  EXPECT_CALL(mock_driver_, IsDirectChildOfPrimaryMainFrame)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(mock_driver_, HasCrossOriginAncestor)
      .WillRepeatedly(Return(true));

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(
      main_frame_origin, form_data, mock_driver_));

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      main_frame_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kErrorNoSigninForm);
}

TEST_P(ActorLoginCredentialFillerTest, DoesntFillSameSiteNestedIframe) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com/"));
  const url::Origin same_site_origin =
      url::Origin::Create(GURL("https://login.example.com"));
  const Credential credential =
      CreateTestCredential(kTestUsername, same_site_origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(same_site_origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, same_site_origin.GetURL(), kTestUsername,
                     kTestPassword);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(same_site_origin, form_data));
  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillOnce(Return(base::span(form_managers)));
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(false));
  EXPECT_CALL(mock_driver_, IsNestedWithinFencedFrame).WillOnce(Return(false));
  EXPECT_CALL(mock_driver_, IsDirectChildOfPrimaryMainFrame)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(mock_driver_, HasCrossOriginAncestor)
      .WillRepeatedly(Return(true));

  EXPECT_FALSE(parsed_form->username_element_renderer_id.is_null());
  EXPECT_FALSE(parsed_form->password_element_renderer_id.is_null());

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kErrorNoSigninForm);
}

#endif  // !BUILDFLAG(IS_IOS)

TEST_P(ActorLoginCredentialFillerTest,
       FillsSameSiteDirectChildOfPrimaryMainFrame) {
  const url::Origin main_frame_origin =
      url::Origin::Create(GURL("https://example.com"));
  const url::Origin form_origin =
      url::Origin::Create(GURL("https://login.example.com"));
  const Credential credential = CreateTestCredential(
      kTestUsername, form_origin.GetURL(), main_frame_origin);
  const FormData form_data = CreateSigninFormData(form_origin.GetURL());
  SetSavedCredential(&form_fetcher_, form_origin.GetURL(), kTestUsername,
                     kTestPassword);

  ON_CALL(mock_driver_, GetLastCommittedOrigin)
      .WillByDefault(ReturnRef(form_origin));

  // Form is not in the main frame, but in the direct child of the main frame.
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(false));

  EXPECT_CALL(mock_driver_, IsDirectChildOfPrimaryMainFrame)
      .WillRepeatedly(Return(true));
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(form_origin, form_data, mock_driver_));
  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      main_frame_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  EXPECT_CALL(mock_driver_,
              FillField(parsed_form->username_element_renderer_id, _, _,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(parsed_form->password_element_renderer_id, _, _,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

// Tests filling username and password succeeds if filling all eligible
// fields.
TEST_P(ActorLoginCredentialFillerTest,
       FillUsernameAndPasswordInAllEligibleFields) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  const FormData username_only_form_data =
      CreateUsernameOnlyFormData(origin.GetURL());
  const FormData password_only_form_data =
      CreatePasswordOnlyFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate signin forms existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, username_only_form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, password_only_form_data));

  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* username_only_parsed_form =
      form_managers[1]->GetParsedObservedForm();
  const PasswordForm* password_only_parsed_form =
      form_managers[2]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  base::TimeTicks start_time = base::TimeTicks::Now();

  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), start_time, mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  // There are 4 fields to fill, so there should be 4 calls to the driver,
  // one for each field. Make the first 2 fail and the last 2 succeed.
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(mock_driver_,
              FillField(username_only_parsed_form->username_element_renderer_id,
                        Eq(kTestUsername),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(password_only_parsed_form->password_element_renderer_id,
                        Eq(kTestPassword),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  const int attempt_login_time = 50;
  base::TimeDelta delay = base::Milliseconds(attempt_login_time);
  task_environment_.AdvanceClock(delay);
  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);

  histogram_tester_.ExpectUniqueTimeSample(
      "PasswordManager.ActorLogin.TimeToUsernameAndPasswordFilled", delay, 1);

  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_SUCCESS);
  expected_details.set_attempt_login_time_ms(attempt_login_time);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/true, /*is_password_visible=*/true);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *username_only_parsed_form, /*is_username_visible=*/true,
      /*is_password_visible=*/false);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *password_only_parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/true);

  FillingFormResult* form_result1 = expected_details.add_filling_form_result();
  *form_result1->mutable_form_data() = CreateExpectedFormData(*parsed_form);
  form_result1->set_was_username_filled(false);
  form_result1->set_was_password_filled(false);
  FillingFormResult* form_result2 = expected_details.add_filling_form_result();
  *form_result2->mutable_form_data() =
      CreateExpectedFormData(*username_only_parsed_form);
  form_result2->set_was_username_filled(true);
  FillingFormResult* form_result3 = expected_details.add_filling_form_result();
  *form_result3->mutable_form_data() =
      CreateExpectedFormData(*password_only_parsed_form);
  form_result3->set_was_password_filled(true);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest,
       FillUsernameAndPasswordInAllEligibleFieldsAcrossSameSiteIframes) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const url::Origin same_site_origin_1 =
      url::Origin::Create(GURL("https://login.example.com"));
  const url::Origin same_site_origin_2 =
      url::Origin::Create(GURL("https://login2.example.com"));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData same_site_form_data_1 =
      CreateSigninFormData(same_site_origin_1.GetURL());
  const FormData same_site_form_data_2 =
      CreateSigninFormData(same_site_origin_2.GetURL());

  // Make sure a saved credential with a matching username exists for both
  // forms.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate signin forms existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  MockStubPasswordManagerDriver same_site_driver_1;
  MockStubPasswordManagerDriver same_site_driver_2;
  form_managers.push_back(CreateFormManagerWithParsedForm(
      same_site_origin_1, same_site_form_data_1, same_site_driver_1));
  form_managers.push_back(CreateFormManagerWithParsedForm(
      same_site_origin_2, same_site_form_data_2, same_site_driver_2));

  const PasswordForm* parsed_form_1 = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* parsed_form_2 = form_managers[1]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  // Set up the iframes to be direct children of the primary main frame.
  ON_CALL(same_site_driver_1, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_1, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(same_site_driver_2, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_2, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));

  // Make all field visibility checks return true;
  ON_CALL(same_site_driver_1, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  ON_CALL(same_site_driver_2, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  // There are 4 fields to fill, so there should be 4 calls to the driver,
  // one for each field. Make the first 2 fail and the last 2 succeed.
  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(
      same_site_driver_2,
      FillField(parsed_form_2->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      same_site_driver_2,
      FillField(parsed_form_2->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_SUCCESS);
  expected_details.set_attempt_login_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form_1, /*is_username_visible=*/true,
      /*is_password_visible=*/true);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form_2, /*is_username_visible=*/true,
      /*is_password_visible=*/true);

  FillingFormResult* form_result1 = expected_details.add_filling_form_result();
  *form_result1->mutable_form_data() = CreateExpectedFormData(*parsed_form_1);
  form_result1->set_was_username_filled(false);
  form_result1->set_was_password_filled(false);
  FillingFormResult* form_result2 = expected_details.add_filling_form_result();
  *form_result2->mutable_form_data() = CreateExpectedFormData(*parsed_form_2);
  form_result2->set_was_username_filled(true);
  form_result2->set_was_password_filled(true);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest,
       DoesNotFillSameSiteSiblingIframeIfExactMatchForTargetedIframe) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const url::Origin same_site_origin_1 =
      url::Origin::Create(GURL("https://login.example.com"));
  const url::Origin same_site_origin_2 =
      url::Origin::Create(GURL("https://login2.example.com"));
  const Credential credential =
      CreateTestCredential(kTestUsername, same_site_origin_1.GetURL(), origin);
  const FormData same_site_form_data_1 =
      CreateSigninFormData(same_site_origin_1.GetURL());
  const FormData same_site_form_data_2 =
      CreateSigninFormData(same_site_origin_2.GetURL());

  SetSavedCredential(&form_fetcher_, same_site_origin_1.GetURL(), kTestUsername,
                     kTestPassword);

  FakeFormFetcher sibling_form_fetcher;
  PasswordForm sibling_psl_match = CreateSavedPasswordForm(
      same_site_origin_1.GetURL(), kTestUsername, kTestPassword);
  sibling_psl_match.match_type = affiliations::MatchType::kPSL;
  sibling_form_fetcher.SetBestMatches({sibling_psl_match});

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  MockStubPasswordManagerDriver same_site_driver_1;
  MockStubPasswordManagerDriver same_site_driver_2;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(same_site_origin_1, same_site_form_data_1,
                                      same_site_driver_1, form_fetcher_));
  form_managers.push_back(CreateFormManagerWithParsedForm(
      same_site_origin_2, same_site_form_data_2, same_site_driver_2,
      sibling_form_fetcher));

  const PasswordForm* parsed_form_1 = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  ON_CALL(same_site_driver_1, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_1, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(same_site_driver_2, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_2, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));

  ON_CALL(same_site_driver_1, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  ON_CALL(same_site_driver_2, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  EXPECT_CALL(same_site_driver_2, FillField).Times(0);

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerTest,
       DoesNotFillSameSiteSiblingIframeIfExactMatchForSecondIframe) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const url::Origin same_site_origin_1 =
      url::Origin::Create(GURL("https://login.example.com"));
  const url::Origin same_site_origin_2 =
      url::Origin::Create(GURL("https://login2.example.com"));
  const Credential credential =
      CreateTestCredential(kTestUsername, same_site_origin_2.GetURL(), origin);
  const FormData same_site_form_data_1 =
      CreateSigninFormData(same_site_origin_1.GetURL());
  const FormData same_site_form_data_2 =
      CreateSigninFormData(same_site_origin_2.GetURL());

  // Saved credential exists for same_site_origin_2 (exact match).
  SetSavedCredential(&form_fetcher_, same_site_origin_2.GetURL(), kTestUsername,
                     kTestPassword);

  // Sibling iframe (same_site_origin_1) has a PSL match.
  FakeFormFetcher sibling_form_fetcher;
  PasswordForm sibling_psl_match = CreateSavedPasswordForm(
      same_site_origin_2.GetURL(), kTestUsername, kTestPassword);
  sibling_psl_match.match_type = affiliations::MatchType::kPSL;
  sibling_form_fetcher.SetBestMatches({sibling_psl_match});

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  MockStubPasswordManagerDriver same_site_driver_1;
  MockStubPasswordManagerDriver same_site_driver_2;
  // Add same_site_origin_1 (the PSL match) first in the list of managers.
  form_managers.push_back(CreateFormManagerWithParsedForm(
      same_site_origin_1, same_site_form_data_1, same_site_driver_1,
      sibling_form_fetcher));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(same_site_origin_2, same_site_form_data_2,
                                      same_site_driver_2, form_fetcher_));

  const PasswordForm* parsed_form_2 = form_managers[1]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  ON_CALL(same_site_driver_1, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_1, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(same_site_driver_2, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_2, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));

  ON_CALL(same_site_driver_1, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  ON_CALL(same_site_driver_2, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  // First iframe (same_site_driver_1) has a PSL match, should NOT be filled.
  EXPECT_CALL(same_site_driver_1, FillField).Times(0);

  // Second iframe (same_site_driver_2) has the exact match, should be filled.
  EXPECT_CALL(
      same_site_driver_2,
      FillField(parsed_form_2->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      same_site_driver_2,
      FillField(parsed_form_2->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerTest,
       DoesNotFillSameSiteSiblingIframeIfAffiliatedMatchForTargetedIframe) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const url::Origin same_site_origin_1 =
      url::Origin::Create(GURL("https://login.example.com"));
  const url::Origin same_site_origin_2 =
      url::Origin::Create(GURL("https://login2.example.com"));
  const Credential credential =
      CreateTestCredential(kTestUsername, same_site_origin_1.GetURL(), origin);
  const FormData same_site_form_data_1 =
      CreateSigninFormData(same_site_origin_1.GetURL());
  const FormData same_site_form_data_2 =
      CreateSigninFormData(same_site_origin_2.GetURL());

  // Saved credential is an affiliated match for same_site_origin_1.
  PasswordForm matching_form = CreateSavedPasswordForm(
      same_site_origin_1.GetURL(), kTestUsername, kTestPassword);
  matching_form.match_type = affiliations::MatchType::kAffiliated;
  form_fetcher_.SetBestMatches({matching_form});

  // Sibling iframe (same_site_origin_2) has a PSL match.
  FakeFormFetcher sibling_form_fetcher;
  PasswordForm sibling_psl_match = CreateSavedPasswordForm(
      same_site_origin_1.GetURL(), kTestUsername, kTestPassword);
  sibling_psl_match.match_type = affiliations::MatchType::kPSL;
  sibling_form_fetcher.SetBestMatches({sibling_psl_match});

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  MockStubPasswordManagerDriver same_site_driver_1;
  MockStubPasswordManagerDriver same_site_driver_2;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(same_site_origin_1, same_site_form_data_1,
                                      same_site_driver_1, form_fetcher_));
  form_managers.push_back(CreateFormManagerWithParsedForm(
      same_site_origin_2, same_site_form_data_2, same_site_driver_2,
      sibling_form_fetcher));

  const PasswordForm* parsed_form_1 = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  ON_CALL(same_site_driver_1, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_1, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(same_site_driver_2, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_2, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));

  ON_CALL(same_site_driver_1, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  ON_CALL(same_site_driver_2, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  // First iframe (same_site_driver_1) has an affiliated match, should be
  // filled.
  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  // Second iframe (same_site_driver_2) has a PSL match, should NOT be filled.
  EXPECT_CALL(same_site_driver_2, FillField).Times(0);

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(
    ActorLoginCredentialFillerTest,
    DoesNotFillSameSiteSiblingIframeIfAffiliatedMatchAndExactMatchForTargetedIframe) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const url::Origin same_site_origin_1 =
      url::Origin::Create(GURL("https://login.example.com"));
  const url::Origin same_site_origin_2 =
      url::Origin::Create(GURL("https://login2.example.com"));
  const Credential credential =
      CreateTestCredential(kTestUsername, same_site_origin_1.GetURL(), origin);
  const FormData same_site_form_data_1 =
      CreateSigninFormData(same_site_origin_1.GetURL());
  const FormData same_site_form_data_2 =
      CreateSigninFormData(same_site_origin_2.GetURL());

  // Saved credential is an exact match for same_site_origin_1.
  PasswordForm matching_form = CreateSavedPasswordForm(
      same_site_origin_1.GetURL(), kTestUsername, kTestPassword);
  matching_form.match_type = affiliations::MatchType::kExact;
  form_fetcher_.SetBestMatches({matching_form});

  // Sibling iframe (same_site_origin_2) has an affiliated match.
  FakeFormFetcher sibling_form_fetcher;
  PasswordForm sibling_affiliated_match = CreateSavedPasswordForm(
      same_site_origin_1.GetURL(), kTestUsername, kTestPassword);
  sibling_affiliated_match.match_type = affiliations::MatchType::kAffiliated;
  sibling_form_fetcher.SetBestMatches({sibling_affiliated_match});

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  MockStubPasswordManagerDriver same_site_driver_1;
  MockStubPasswordManagerDriver same_site_driver_2;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(same_site_origin_1, same_site_form_data_1,
                                      same_site_driver_1, form_fetcher_));
  form_managers.push_back(CreateFormManagerWithParsedForm(
      same_site_origin_2, same_site_form_data_2, same_site_driver_2,
      sibling_form_fetcher));

  const PasswordForm* parsed_form_1 = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  ON_CALL(same_site_driver_1, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_1, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(same_site_driver_2, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_2, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));

  ON_CALL(same_site_driver_1, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  ON_CALL(same_site_driver_2, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  // First iframe (same_site_driver_1) has an exact match, should be filled.
  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  // Second iframe (same_site_driver_2) has an affiliated match, but reference
  // match is exact, so it should NOT be filled.
  EXPECT_CALL(same_site_driver_2, FillField).Times(0);

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

// The primary main frame form is preferred for filling if both the main frame
// and iframe forms only have PSL matches.
TEST_P(ActorLoginCredentialFillerTest,
       PreferMainFrameOverIframeIfBothArePSLMatches) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const url::Origin iframe_origin =
      url::Origin::Create(GURL("https://login.example.com"));
  const url::Origin saved_origin =
      url::Origin::Create(GURL("https://login2.example.com"));

  // The credential request origin is the saved origin.
  const Credential credential =
      CreateTestCredential(kTestUsername, saved_origin.GetURL(), origin);
  const FormData main_frame_form_data = CreateSigninFormData(origin.GetURL());
  const FormData iframe_form_data =
      CreateSigninFormData(iframe_origin.GetURL());

  // Main frame form manager uses a fetcher where this credential is a PSL
  // match.
  FakeFormFetcher main_frame_fetcher;
  PasswordForm main_frame_psl_match = CreateSavedPasswordForm(
      saved_origin.GetURL(), kTestUsername, kTestPassword);
  main_frame_psl_match.match_type = affiliations::MatchType::kPSL;
  main_frame_fetcher.SetBestMatches({main_frame_psl_match});

  // Iframe form manager also uses a fetcher where this credential is a PSL
  // match.
  FakeFormFetcher iframe_fetcher;
  PasswordForm iframe_psl_match = CreateSavedPasswordForm(
      saved_origin.GetURL(), kTestUsername, kTestPassword);
  iframe_psl_match.match_type = affiliations::MatchType::kPSL;
  iframe_fetcher.SetBestMatches({iframe_psl_match});

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  MockStubPasswordManagerDriver iframe_driver;
  form_managers.push_back(CreateFormManagerWithParsedForm(
      origin, main_frame_form_data, mock_driver_, main_frame_fetcher));
  form_managers.push_back(CreateFormManagerWithParsedForm(
      iframe_origin, iframe_form_data, iframe_driver, iframe_fetcher));

  const PasswordForm* parsed_form_main =
      form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  // Set up driver frame statuses.
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));
  ON_CALL(iframe_driver, IsInPrimaryMainFrame).WillByDefault(Return(false));
  ON_CALL(iframe_driver, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(iframe_driver, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));

  ON_CALL(mock_driver_, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  ON_CALL(iframe_driver, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  // The main frame form (with PSL match) is filled because it is preferred.
  EXPECT_CALL(mock_driver_,
              FillField(parsed_form_main->username_element_renderer_id,
                        Eq(kTestUsername),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(parsed_form_main->password_element_renderer_id,
                        Eq(kTestPassword),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  // The iframe form (also with PSL match) should NOT be filled.
  EXPECT_CALL(iframe_driver, FillField).Times(0);

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerTest,
       DoesntFillUsernameAndPasswordThatAreNotBestMatch) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  main_frame_origin_ = origin;
  const url::Origin same_site_origin_1 =
      url::Origin::Create(GURL("https://login.example.com"));
  const url::Origin same_site_origin_2 =
      url::Origin::Create(GURL("https://login2.example.com"));
  const Credential credential =
      CreateTestCredential(kTestUsername, same_site_origin_1.GetURL(), origin);
  const FormData same_site_form_data_1 =
      CreateSigninFormData(same_site_origin_1.GetURL());
  const FormData same_site_form_data_2 =
      CreateSigninFormData(same_site_origin_2.GetURL());
  FakeFormFetcher empty_form_fetcher;

  // Make sure a saved credential with a matching username exists for
  // `same_site_origin1` which will be tied to `form_fetcher_`.
  SetSavedCredential(&form_fetcher_, same_site_origin_1.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate signin forms existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  MockStubPasswordManagerDriver same_site_driver_1;
  MockStubPasswordManagerDriver same_site_driver_2;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(same_site_origin_1, same_site_form_data_1,
                                      same_site_driver_1, form_fetcher_));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(same_site_origin_2, same_site_form_data_2,
                                      same_site_driver_2, empty_form_fetcher));

  const PasswordForm* parsed_form_1 = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* parsed_form_2 = form_managers[1]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  // Set up the iframes to be direct children of the primary main frame.
  ON_CALL(same_site_driver_1, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_1, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(same_site_driver_2, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(same_site_driver_2, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));

  // Make sure field visibility calls return true for fields in both iframes.
  ON_CALL(same_site_driver_1, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  ON_CALL(same_site_driver_2, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  // The first form manager has a matching best_match, fill the corresponding
  // form.
  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      same_site_driver_1,
      FillField(parsed_form_1->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  // The second form manager doesn't have best matches, don't fill the
  // corresponding form.
  EXPECT_CALL(
      same_site_driver_2,
      FillField(parsed_form_2->username_element_renderer_id, _,
                autofill::FieldPropertiesFlags::kAutofilledActorLogin, _, _))
      .Times(0);
  EXPECT_CALL(
      same_site_driver_2,
      FillField(parsed_form_2->password_element_renderer_id, _,
                autofill::FieldPropertiesFlags::kAutofilledActorLogin, _, _))
      .Times(0);

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerTest,
       FillUsernameAndPasswordInAllEligibleFieldsPreferMainframe) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const url::Origin same_site_origin_1 =
      url::Origin::Create(GURL("https://login.example.com"));
  const url::Origin same_site_origin_2 =
      url::Origin::Create(GURL("https://login2.example.com"));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  const FormData same_site_form_data_1 =
      CreateSigninFormData(same_site_origin_1.GetURL());
  const FormData same_site_form_data_2 =
      CreateSigninFormData(same_site_origin_2.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate signin forms existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));

  MockStubPasswordManagerDriver mock_iframe_driver_1;
  form_managers.push_back(CreateFormManagerWithParsedForm(
      same_site_origin_1, same_site_form_data_1, mock_iframe_driver_1));
  MockStubPasswordManagerDriver mock_iframe_driver_2;
  form_managers.push_back(CreateFormManagerWithParsedForm(
      same_site_origin_2, same_site_form_data_2, mock_iframe_driver_2));

  const PasswordForm* parsed_form_1 = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* parsed_form_2 = form_managers[1]->GetParsedObservedForm();
  const PasswordForm* parsed_form_3 = form_managers[2]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  // Set up the iframes to be direct children of the primary main frame.
  ON_CALL(mock_iframe_driver_1, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(mock_iframe_driver_1, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(mock_iframe_driver_2, IsNestedWithinFencedFrame)
      .WillByDefault(Return(false));
  ON_CALL(mock_iframe_driver_2, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));

  // Make sure field visibility calls return true for fields in the iframes too.
  // The main frame is set up by default with visible fields.
  ON_CALL(mock_iframe_driver_1, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  ON_CALL(mock_iframe_driver_2, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  // There are 6 fields to fill but only 2 are in mainframe. Fill the fields
  // the mainframe
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form_1->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form_1->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      mock_iframe_driver_1,
      FillField(parsed_form_2->username_element_renderer_id, _, _, _, _))
      .Times(0);
  EXPECT_CALL(
      mock_iframe_driver_1,
      FillField(parsed_form_2->password_element_renderer_id, _, _, _, _))
      .Times(0);
  EXPECT_CALL(
      mock_iframe_driver_2,
      FillField(parsed_form_3->username_element_renderer_id, _, _, _, _))
      .Times(0);
  EXPECT_CALL(
      mock_iframe_driver_2,
      FillField(parsed_form_3->password_element_renderer_id, _, _, _, _))
      .Times(0);

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerTest, StoresPermissionWhenFillingAllFields) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  FormData form_data = CreateSigninFormData(origin.GetURL());
  FormData username_only_form_data =
      CreateUsernameOnlyFormData(origin.GetURL());
  FormData password_only_form_data =
      CreatePasswordOnlyFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate signin forms existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, username_only_form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, password_only_form_data));

  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* username_only_parsed_form =
      form_managers[1]->GetParsedObservedForm();
  const PasswordForm* password_only_parsed_form =
      form_managers[2]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  // There are 4 fields to fill, make them all succeed.
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(username_only_parsed_form->username_element_renderer_id,
                        Eq(kTestUsername),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(password_only_parsed_form->password_element_renderer_id,
                        Eq(kTestPassword),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler->AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());

  autofill::test_api(form_data).field(0).set_value(kTestUsername);
  autofill::test_api(form_data).field(1).set_value(kTestPassword);
  autofill::test_api(username_only_form_data).field(0).set_value(kTestUsername);
  autofill::test_api(password_only_form_data).field(0).set_value(kTestPassword);
  form_managers[0]->ProvisionallySave(
      form_data, &mock_driver_,
      base::LRUCache<password_manager::PossibleUsernameFieldIdentifier,
                     password_manager::PossibleUsernameData>(
          /*max_size=*/2));
  // Since there is no password here, it will not produce a parsed form.
  form_managers[1]->ProvisionallySave(
      username_only_form_data, &mock_driver_,
      base::LRUCache<password_manager::PossibleUsernameFieldIdentifier,
                     password_manager::PossibleUsernameData>(
          /*max_size=*/2));
  form_managers[2]->ProvisionallySave(
      password_only_form_data, &mock_driver_,
      base::LRUCache<password_manager::PossibleUsernameFieldIdentifier,
                     password_manager::PossibleUsernameData>(
          /*max_size=*/2));

  EXPECT_EQ(form_managers[0]->GetPendingCredentials().actor_login_approved,
            should_store_permission());
  // ProvisionallySave doesn't create parsed password form if there is no
  // password to save.
  EXPECT_EQ(form_managers[1]->GetPendingCredentials().actor_login_approved,
            false);
  EXPECT_EQ(form_managers[2]->GetPendingCredentials().actor_login_approved,
            should_store_permission());
  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_SUCCESS);
  expected_details.set_attempt_login_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/true, /*is_password_visible=*/true);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *username_only_parsed_form, /*is_username_visible=*/true,
      /*is_password_visible=*/false);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *password_only_parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/true);

  FillingFormResult* form_result1 = expected_details.add_filling_form_result();
  *form_result1->mutable_form_data() = CreateExpectedFormData(*parsed_form);
  form_result1->set_was_username_filled(true);
  form_result1->set_was_password_filled(true);
  FillingFormResult* form_result2 = expected_details.add_filling_form_result();
  *form_result2->mutable_form_data() =
      CreateExpectedFormData(*username_only_parsed_form);
  form_result2->set_was_username_filled(true);
  FillingFormResult* form_result3 = expected_details.add_filling_form_result();
  *form_result3->mutable_form_data() =
      CreateExpectedFormData(*password_only_parsed_form);
  form_result3->set_was_password_filled(true);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest, FillOnlyUsernameInAllEligibleFields) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  const FormData username_only_form_data =
      CreateUsernameOnlyFormData(origin.GetURL());
  const FormData password_only_form_data =
      CreatePasswordOnlyFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate signin forms existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, username_only_form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, password_only_form_data));

  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* username_only_parsed_form =
      form_managers[1]->GetParsedObservedForm();
  const PasswordForm* password_only_parsed_form =
      form_managers[2]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  base::TimeTicks start_time = base::TimeTicks::Now();
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), start_time, mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  // There are 4 fields to fill, so there should be 4 calls to the driver,
  // one for each field. Make all password fields filling fail and one
  // username filling succeed.
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(mock_driver_,
              FillField(username_only_parsed_form->username_element_renderer_id,
                        Eq(kTestUsername),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(password_only_parsed_form->password_element_renderer_id,
                        Eq(kTestPassword),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(false));

  const int attempt_login_time = 50;
  base::TimeDelta delay = base::Milliseconds(attempt_login_time);
  task_environment_.AdvanceClock(delay);
  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kSuccessUsernameFilled);

  histogram_tester_.ExpectUniqueTimeSample(
      "PasswordManager.ActorLogin.TimeToUsernameFilled", delay, 1);
  histogram_tester_.ExpectTotalCount(
      "PasswordManager.ActorLogin.TimeToPasswordFilled", 0);
  histogram_tester_.ExpectTotalCount(
      "PasswordManager.ActorLogin.TimeToUsernameAndPasswordFilled", 0);

  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_SUCCESS);
  expected_details.set_attempt_login_time_ms(attempt_login_time);

  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/true, /*is_password_visible=*/true);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *username_only_parsed_form, /*is_username_visible=*/true,
      /*is_password_visible=*/false);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *password_only_parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/true);

  FillingFormResult* form_result1 = expected_details.add_filling_form_result();
  *form_result1->mutable_form_data() = CreateExpectedFormData(*parsed_form);
  form_result1->set_was_username_filled(false);
  form_result1->set_was_password_filled(false);
  FillingFormResult* form_result2 = expected_details.add_filling_form_result();
  *form_result2->mutable_form_data() =
      CreateExpectedFormData(*username_only_parsed_form);
  form_result2->set_was_username_filled(true);
  FillingFormResult* form_result3 = expected_details.add_filling_form_result();
  *form_result3->mutable_form_data() =
      CreateExpectedFormData(*password_only_parsed_form);
  form_result3->set_was_password_filled(false);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest, FillOnlyPasswordInAllEligibleFields) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  const FormData username_only_form_data =
      CreateUsernameOnlyFormData(origin.GetURL());
  const FormData password_only_form_data =
      CreatePasswordOnlyFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate signin forms existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, username_only_form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, password_only_form_data));

  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* username_only_parsed_form =
      form_managers[1]->GetParsedObservedForm();
  const PasswordForm* password_only_parsed_form =
      form_managers[2]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  base::TimeTicks start_time = base::TimeTicks::Now();
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), start_time, mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  // There are 4 fields to fill, so there should be 4 calls to the driver,
  // one for each field. Make all username fields filling fail and one
  // password filling succeed.
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(username_only_parsed_form->username_element_renderer_id,
                        Eq(kTestUsername),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(mock_driver_,
              FillField(password_only_parsed_form->password_element_renderer_id,
                        Eq(kTestPassword),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(false));

  const int attempt_login_time = 50;
  base::TimeDelta delay = base::Milliseconds(attempt_login_time);
  task_environment_.AdvanceClock(delay);
  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kSuccessPasswordFilled);

  histogram_tester_.ExpectTotalCount(
      "PasswordManager.ActorLogin.TimeToUsernameFilled", 0);
  histogram_tester_.ExpectUniqueTimeSample(
      "PasswordManager.ActorLogin.TimeToPasswordFilled", delay, 1);
  histogram_tester_.ExpectTotalCount(
      "PasswordManager.ActorLogin.TimeToUsernameAndPasswordFilled", 0);

  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_SUCCESS);
  expected_details.set_attempt_login_time_ms(attempt_login_time);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/true, /*is_password_visible=*/true);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *username_only_parsed_form, /*is_username_visible=*/true,
      /*is_password_visible=*/false);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *password_only_parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/true);

  FillingFormResult* form_result1 = expected_details.add_filling_form_result();
  *form_result1->mutable_form_data() = CreateExpectedFormData(*parsed_form);
  form_result1->set_was_username_filled(false);
  form_result1->set_was_password_filled(true);
  FillingFormResult* form_result2 = expected_details.add_filling_form_result();
  *form_result2->mutable_form_data() =
      CreateExpectedFormData(*username_only_parsed_form);
  form_result2->set_was_username_filled(false);
  FillingFormResult* form_result3 = expected_details.add_filling_form_result();
  *form_result3->mutable_form_data() =
      CreateExpectedFormData(*password_only_parsed_form);
  form_result3->set_was_password_filled(false);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest, FillingFailsInAllEligibleFields) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  const FormData username_only_form_data =
      CreateUsernameOnlyFormData(origin.GetURL());
  const FormData password_only_form_data =
      CreatePasswordOnlyFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate signin forms existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, username_only_form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, password_only_form_data));

  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* username_only_parsed_form =
      form_managers[1]->GetParsedObservedForm();
  const PasswordForm* password_only_parsed_form =
      form_managers[2]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  base::TimeTicks start_time = base::TimeTicks::Now();
  task_environment_.AdvanceClock(base::Milliseconds(50));
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), start_time, mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));

  // There are 4 fields to fill, so there should be 4 calls to the driver,
  // one for each field. Make all filling attempts fail.
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(mock_driver_,
              FillField(username_only_parsed_form->username_element_renderer_id,
                        Eq(kTestUsername),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(false));
  EXPECT_CALL(mock_driver_,
              FillField(password_only_parsed_form->password_element_renderer_id,
                        Eq(kTestPassword),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(false));

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kErrorNoFillableFields);

  histogram_tester_.ExpectTotalCount(
      "PasswordManager.ActorLogin.TimeToUsernameFilled", 0);
  histogram_tester_.ExpectTotalCount(
      "PasswordManager.ActorLogin.TimeToPasswordFilled", 0);
  histogram_tester_.ExpectTotalCount(
      "PasswordManager.ActorLogin.TimeToUsernameAndPasswordFilled", 0);

  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_NO_FILLABLE_FIELDS);
  expected_details.set_attempt_login_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/true, /*is_password_visible=*/true);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *username_only_parsed_form, /*is_username_visible=*/true,
      /*is_password_visible=*/false);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *password_only_parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/true);

  FillingFormResult* form_result1 = expected_details.add_filling_form_result();
  *form_result1->mutable_form_data() = CreateExpectedFormData(*parsed_form);
  form_result1->set_was_username_filled(false);
  form_result1->set_was_password_filled(false);
  FillingFormResult* form_result2 = expected_details.add_filling_form_result();
  *form_result2->mutable_form_data() =
      CreateExpectedFormData(*username_only_parsed_form);
  form_result2->set_was_username_filled(false);
  FillingFormResult* form_result3 = expected_details.add_filling_form_result();
  *form_result3->mutable_form_data() =
      CreateExpectedFormData(*password_only_parsed_form);
  form_result3->set_was_password_filled(false);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest, FillingIsDisabled) {
  const url::Origin origin =
      url::Origin::Create(GURL("https://example.com/login"));
  const Credential credential =
      CreateTestCredential(u"username", origin.GetURL(), origin);

  EXPECT_CALL(mock_client_, IsFillingEnabled(origin)).WillOnce(Return(false));

  base::MockCallback<LoginStatusResultOrErrorReply> mock_callback;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), mock_callback.Get());

  EXPECT_CALL(mock_callback,
              Run(Eq(base::unexpected(ActorLoginError::kFillingNotAllowed))));

  filler->AttemptLogin(&mock_password_manager_);
  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_FILLING_NOT_ALLOWED);
  expected_details.set_attempt_login_time_ms(0);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest,
       FillAllFields_OnlyUsernamesVisible_AsyncVisibilityCheck) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  const FormData username_only_form_data =
      CreateUsernameOnlyFormData(origin.GetURL());
  const FormData password_only_form_data =
      CreatePasswordOnlyFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, username_only_form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, password_only_form_data));

  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* username_only_parsed_form =
      form_managers[1]->GetParsedObservedForm();
  const PasswordForm* password_only_parsed_form =
      form_managers[2]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));
  EXPECT_CALL(mock_driver_, CheckViewAreaVisible(
                                parsed_form->username_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<true>));
  EXPECT_CALL(mock_driver_, CheckViewAreaVisible(
                                parsed_form->password_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<false>));
  EXPECT_CALL(mock_driver_,
              CheckViewAreaVisible(
                  username_only_parsed_form->username_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<true>));
  EXPECT_CALL(mock_driver_,
              CheckViewAreaVisible(
                  password_only_parsed_form->password_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<false>));

  // There are 4 fields to fill, in 3 forms. The visibility checks only affect
  // the form classification as a sign in form.
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(username_only_parsed_form->username_element_renderer_id,
                        Eq(kTestUsername),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(password_only_parsed_form->password_element_renderer_id,
                        Eq(kTestPassword),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(true), _))
      .Times(0);

  const int kRequestDurationMs = 5;
  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_SUCCESS);
  expected_details.set_attempt_login_time_ms(kRequestDurationMs);
  FillingFormResult* form_result1 = expected_details.add_filling_form_result();
  *form_result1->mutable_form_data() = CreateExpectedFormData(*parsed_form);
  form_result1->set_was_username_filled(true);
  form_result1->set_was_password_filled(true);
  FillingFormResult* form_result2 = expected_details.add_filling_form_result();
  *form_result2->mutable_form_data() =
      CreateExpectedFormData(*username_only_parsed_form);
  form_result2->set_was_username_filled(true);

  // Expect parsed form details for all 3 forms found.
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/true,
      /*is_password_visible=*/false, kRequestDurationMs);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *username_only_parsed_form, /*is_username_visible=*/true,
      /*is_password_visible=*/false, kRequestDurationMs);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *password_only_parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/false, kRequestDurationMs);

  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));

  filler->AttemptLogin(&mock_password_manager_);
  task_environment_.AdvanceClock(base::Milliseconds(kRequestDurationMs));
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest,
       FillAllFields_OnlyPasswordsVisible_AsyncVisibilityCheck) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  const FormData username_only_form_data =
      CreateUsernameOnlyFormData(origin.GetURL());
  const FormData password_only_form_data =
      CreatePasswordOnlyFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, username_only_form_data));
  form_managers.push_back(
      CreateFormManagerWithParsedForm(origin, password_only_form_data));

  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();
  const PasswordForm* username_only_parsed_form =
      form_managers[1]->GetParsedObservedForm();
  const PasswordForm* password_only_parsed_form =
      form_managers[2]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  ON_CALL(mock_form_cache_, GetFormManagers)
      .WillByDefault(Return(base::span(form_managers)));
  EXPECT_CALL(mock_driver_, CheckViewAreaVisible(
                                parsed_form->username_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<false>));
  EXPECT_CALL(mock_driver_, CheckViewAreaVisible(
                                parsed_form->password_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<true>));
  EXPECT_CALL(mock_driver_,
              CheckViewAreaVisible(
                  username_only_parsed_form->username_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<false>));
  EXPECT_CALL(mock_driver_,
              CheckViewAreaVisible(
                  password_only_parsed_form->password_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<true>));

  // There are 4 fields to fill, in 3 forms. For now, the visibility checks only
  // affect the form classification as a sign in form.
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_,
              FillField(username_only_parsed_form->username_element_renderer_id,
                        Eq(kTestUsername),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(false), _))
      .Times(0);
  EXPECT_CALL(mock_driver_,
              FillField(password_only_parsed_form->password_element_renderer_id,
                        Eq(kTestPassword),
                        autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                        autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_SUCCESS);
  expected_details.set_attempt_login_time_ms(0);
  FillingFormResult* form_result1 = expected_details.add_filling_form_result();
  *form_result1->mutable_form_data() = CreateExpectedFormData(*parsed_form);
  form_result1->set_was_username_filled(true);
  form_result1->set_was_password_filled(true);
  FillingFormResult* form_result2 = expected_details.add_filling_form_result();
  *form_result2->mutable_form_data() =
      CreateExpectedFormData(*password_only_parsed_form);
  form_result2->set_was_password_filled(true);

  // Expect parsed form details for all 3 forms found.
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/true);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *username_only_parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/false);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *password_only_parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/true);

  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerTest,
       UsernameAndPasswordFieldAreNotVisible_AsyncCheck) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate a signin form existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));
  EXPECT_CALL(mock_driver_, CheckViewAreaVisible(
                                parsed_form->username_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<false>));
  EXPECT_CALL(mock_driver_, CheckViewAreaVisible(
                                parsed_form->password_element_renderer_id, _))
      .WillOnce(WithArg<1>(&PostResponse<false>));

  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_NO_SIGN_IN_FORM);
  expected_details.set_attempt_login_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/false,
      /*is_password_visible=*/false);

  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kErrorNoSigninForm);
}

TEST_P(ActorLoginCredentialFillerTest, AffiliatedOrigin_FillSuccess) {
  url::Origin current_origin =
      url::Origin::Create(GURL("https://example-login.com"));
  url::Origin credential_origin =
      url::Origin::Create(GURL("https://example.com"));
  main_frame_origin_ = current_origin;

  const Credential credential = CreateTestCredential(
      kTestUsername, credential_origin.GetURL(), credential_origin);
  const FormData form_data = CreateSigninFormData(current_origin.GetURL());
  SetSavedCredential(&form_fetcher_, credential_origin.GetURL(), kTestUsername,
                     kTestPassword);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(current_origin, form_data));
  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      current_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  std::vector<affiliations::Facet> affiliations;
  affiliations.emplace_back(affiliations::FacetURI::FromPotentiallyInvalidSpec(
      "https://example.com"));
  affiliations.emplace_back(affiliations::FacetURI::FromPotentiallyInvalidSpec(
      "https://example-login.com"));

  EXPECT_CALL(mock_affiliation_service_, GetAffiliationsAndBranding)
      .WillOnce(base::test::RunOnceCallback<1>(affiliations, true));

  // Filling should succeed because it is an strongly affiliated origin.
  EXPECT_CALL(mock_driver_, FillField(parsed_form->username_element_renderer_id,
                                      Eq(kTestUsername), _,
                                      autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_, FillField(parsed_form->password_element_renderer_id,
                                      Eq(kTestPassword), _,
                                      autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler->AttemptLogin(&mock_password_manager_);

  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerTest,
       UsesChosenAffiliatedCredentialOverExactMatch) {
  // The origin where the credential is being filled.
  url::Origin current_origin = url::Origin::Create(GURL("https://example.com"));
  // This is the origin where the credential is saved for, and also the origin
  // the credential was requested for in GetCredentials.
  url::Origin credential_request_origin =
      url::Origin::Create(GURL("https://affiliated.com"));
  main_frame_origin_ = current_origin;

  const Credential credential =
      CreateTestCredential(kTestUsername, credential_request_origin.GetURL(),
                           credential_request_origin);
  const FormData form_data = CreateSigninFormData(current_origin.GetURL());
  std::vector<PasswordForm> saved_forms;
  // There are saved matches for both the `credential_request_origin` and
  // `current_origin`.
  saved_forms.push_back(CreateSavedPasswordForm(current_origin.GetURL(),
                                                kTestUsername, u"exact_pass"));
  saved_forms.push_back(CreateSavedPasswordForm(
      credential_request_origin.GetURL(), kTestUsername, u"affiliated_pass"));
  form_fetcher_.SetBestMatches(saved_forms);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(
      CreateFormManagerWithParsedForm(current_origin, form_data));
  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      current_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  std::vector<affiliations::Facet> affiliations;
  affiliations.emplace_back(affiliations::FacetURI::FromPotentiallyInvalidSpec(
      current_origin.GetURL().spec()));
  affiliations.emplace_back(affiliations::FacetURI::FromPotentiallyInvalidSpec(
      credential_request_origin.GetURL().spec()));

  EXPECT_CALL(mock_affiliation_service_, GetAffiliationsAndBranding)
      .WillOnce(base::test::RunOnceCallback<1>(affiliations, true));
  // Eventhought an exact match exists for the `current_origin`, it should use
  // the affiliated password because this is the one it was requested for
  // (`credential_request_origin`).
  EXPECT_CALL(mock_driver_, FillField(parsed_form->password_element_renderer_id,
                                      Eq(u"affiliated_pass"), _,
                                      autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(mock_driver_, FillField(parsed_form->username_element_renderer_id,
                                      Eq(kTestUsername), _,
                                      autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerTest,
       UsesChosenAffiliatedCredentialOverExactMatch_InIframe) {
  // The origin where the credential is being filled.
  url::Origin current_origin = url::Origin::Create(GURL("https://example.com"));
  // The origin where the form is in.
  url::Origin iframe_origin =
      url::Origin::Create(GURL("https://login.example.com"));
  // The origin where the credential was requested for.
  url::Origin credential_request_origin =
      url::Origin::Create(GURL("https://affiliated.com"));

  main_frame_origin_ = current_origin;
  const Credential credential =
      CreateTestCredential(kTestUsername, credential_request_origin.GetURL(),
                           credential_request_origin);

  const FormData form_data = CreateSigninFormData(iframe_origin.GetURL());
  std::vector<PasswordForm> saved_forms;
  saved_forms.push_back(CreateSavedPasswordForm(iframe_origin.GetURL(),
                                                kTestUsername, u"exact_pass"));
  saved_forms.push_back(CreateSavedPasswordForm(
      credential_request_origin.GetURL(), kTestUsername, u"affiliated_pass"));

  form_fetcher_.SetBestMatches(saved_forms);
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  MockStubPasswordManagerDriver iframe_driver;
  form_managers.push_back(CreateFormManagerWithParsedForm(
      iframe_origin, form_data, iframe_driver, form_fetcher_));

  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();
  ON_CALL(iframe_driver, IsInPrimaryMainFrame).WillByDefault(Return(false));
  ON_CALL(iframe_driver, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(iframe_driver, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      current_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  std::vector<affiliations::Facet> affiliations;
  affiliations.emplace_back(affiliations::FacetURI::FromPotentiallyInvalidSpec(
      current_origin.GetURL().spec()));
  EXPECT_CALL(mock_affiliation_service_, GetAffiliationsAndBranding)
      .WillOnce(base::test::RunOnceCallback<1>(affiliations, true));

  // Eventhought an exact match exists for the `current_origin`, it should use
  // the affiliated password because this is the one it was requested for
  // (`credential_request_origin`).
  EXPECT_CALL(
      iframe_driver,
      FillField(parsed_form->password_element_renderer_id,
                Eq(u"affiliated_pass"), _, autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));
  EXPECT_CALL(
      iframe_driver,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername), _,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerTest, UnrelatedOrigin_FillFails) {
  url::Origin current_origin =
      url::Origin::Create(GURL("https://not-affiliated.com"));
  url::Origin credential_origin =
      url::Origin::Create(GURL("https://example.com"));
  main_frame_origin_ = current_origin;

  const Credential credential = CreateTestCredential(
      kTestUsername, credential_origin.GetURL(), credential_origin);
  SetSavedCredential(&form_fetcher_, credential_origin.GetURL(), kTestUsername,
                     kTestPassword);

  base::test::TestFuture<LoginStatusResultOrError> future;
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      current_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  std::vector<affiliations::Facet> affiliations;
  affiliations.emplace_back(affiliations::FacetURI::FromPotentiallyInvalidSpec(
      "https://example.com"));
  EXPECT_CALL(mock_affiliation_service_, GetAffiliationsAndBranding)
      .WillOnce(base::test::RunOnceCallback<1>(affiliations, true));

  EXPECT_CALL(mock_form_cache_, GetFormManagers).Times(0);
  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kErrorInvalidCredential);
}

// Test that the filler doesn't fill the main frame if there is a PSL match.
// This might happen if the page changes in between the call to
// `GetCredentials` and `AttemptLogin`.
TEST_P(ActorLoginCredentialFillerTest,
       DoesntFillMainFramePSLMatchIfPersistentPermissionIsSet) {
  const url::Origin main_frame_origin =
      url::Origin::Create(GURL("https://bad.example.com"));
  const url::Origin saved_origin =
      url::Origin::Create(GURL("https://login.example.com"));

  // The credential being passed has persistent permission, meaning it was
  // automatically selected because the user permanently allowed it for the
  // exact/affiliated origin (login.example.com).
  Credential credential = CreateTestCredential(
      kTestUsername, saved_origin.GetURL(), main_frame_origin);
  credential.has_persistent_permission = true;

  const FormData form_data = CreateSigninFormData(main_frame_origin.GetURL());

  // Create a saved credential that matches the main frame origin ONLY via PSL.
  // The credential was saved on login.example.com.
  password_manager::PasswordForm saved_form = CreateSavedPasswordForm(
      saved_origin.GetURL(), kTestUsername, kTestPassword);
  saved_form.match_type = affiliations::MatchType::kPSL;
  form_fetcher_.SetBestMatches({saved_form});

  ON_CALL(mock_driver_, GetLastCommittedOrigin)
      .WillByDefault(ReturnRef(main_frame_origin));
  // Set IsInPrimaryMainFrame to return true, otherwise IsLoginFormAsync won't
  // run.
  ON_CALL(mock_driver_, IsInPrimaryMainFrame).WillByDefault(Return(true));

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(
      main_frame_origin, form_data, mock_driver_));

  EXPECT_CALL(mock_driver_,
              CheckViewAreaVisible(form_data.fields()[0].renderer_id(), _))
      .WillOnce(WithArg<1>(&PostResponse<true>));
  EXPECT_CALL(mock_driver_,
              CheckViewAreaVisible(form_data.fields()[1].renderer_id(), _))
      .WillOnce(WithArg<1>(&PostResponse<true>));

  base::test::TestFuture<LoginStatusResultOrError> future;
  ActorLoginCredentialFiller filler(
      main_frame_origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kErrorInvalidCredential);
}

TEST_P(ActorLoginCredentialFillerTest,
       AttemptLoginInvokesFrameFillingStartedCallback) {
  const url::Origin origin =
      url::Origin::Create(GURL("https://example.com/login"));
  Credential credential = CreateTestCredential(kTestUsername, GURL(), origin);

  const FormData form_data = CreateSigninFormData(origin.GetURL());

  std::vector<password_manager::PasswordForm> saved_forms;
  saved_forms.push_back(CreateSavedPasswordForm(GURL(), kTestUsername));
  form_fetcher_.SetBestMatches(saved_forms);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));

  std::vector<std::string> execution_order;

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  EXPECT_CALL(mock_driver_, FillField)
      .WillRepeatedly([&](auto, auto, auto, auto,
                          base::OnceCallback<void(bool)> cb) {
        execution_order.push_back("fill_field");
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(std::move(cb), true));
      });

  base::test::TestFuture<LoginStatusResultOrError> attempt_login_future;
  auto on_login_done_cb =
      base::BindLambdaForTesting([&](LoginStatusResultOrError result) {
        execution_order.push_back("attempt_login_done");
        attempt_login_future.SetValue(result);
      });
  url::Origin captured_login_form_origin;
  std::vector<int> captured_frame_ids;
  auto on_frame_filling_started_cb =
      base::BindLambdaForTesting([&](const url::Origin& login_form_origin,
                                     base::span<const int> global_frame_ids) {
        execution_order.push_back("frame_filling_started");
        captured_login_form_origin = login_form_origin;
        captured_frame_ids.assign(global_frame_ids.begin(),
                                  global_frame_ids.end());
      });

  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      std::move(on_frame_filling_started_cb), std::move(on_login_done_cb));

  filler.AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(attempt_login_future.Wait());
  EXPECT_THAT(execution_order,
              ElementsAre("frame_filling_started", "fill_field", "fill_field",
                          "attempt_login_done"));
  EXPECT_EQ(captured_login_form_origin, origin);
  EXPECT_THAT(captured_frame_ids, ElementsAre(mock_driver_.GetFrameId()));
}

TEST_P(ActorLoginCredentialFillerTest,
       AttemptLoginInvokesFrameFillingStartedCallbackWithSomeFramesFiltered) {
  const url::Origin origin =
      url::Origin::Create(GURL("https://example.com/login"));
  Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());
  PasswordForm exact_match =
      CreateSavedPasswordForm(origin.GetURL(), kTestUsername);
  exact_match.match_type = affiliations::MatchType::kExact;
  const url::Origin iframe_origin =
      url::Origin::Create(GURL("https://login.example.com/login"));
  const FormData iframe_form_data =
      CreateSigninFormData(iframe_origin.GetURL());
  FakeFormFetcher& exact_match_fetcher = form_fetcher_;
  exact_match_fetcher.SetBestMatches({exact_match});

  PasswordForm affiliated_match =
      CreateSavedPasswordForm(origin.GetURL(), kTestUsername);
  affiliated_match.match_type = affiliations::MatchType::kAffiliated;
  FakeFormFetcher affiliated_match_fetcher;
  affiliated_match_fetcher.SetBestMatches({affiliated_match});

  MockStubPasswordManagerDriver iframe_driver_1;
  ON_CALL(iframe_driver_1, GetFrameId).WillByDefault(Return(101));
  ON_CALL(iframe_driver_1, IsInPrimaryMainFrame).WillByDefault(Return(false));
  ON_CALL(iframe_driver_1, HasCrossOriginAncestor).WillByDefault(Return(true));
  ON_CALL(iframe_driver_1, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(iframe_driver_1, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  MockStubPasswordManagerDriver iframe_driver_2;
  ON_CALL(iframe_driver_2, GetFrameId).WillByDefault(Return(102));
  ON_CALL(iframe_driver_2, IsInPrimaryMainFrame).WillByDefault(Return(false));
  ON_CALL(iframe_driver_2, HasCrossOriginAncestor).WillByDefault(Return(true));
  ON_CALL(iframe_driver_2, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  ON_CALL(iframe_driver_2, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));
  MockStubPasswordManagerDriver iframe_driver_3;
  ON_CALL(iframe_driver_3, GetFrameId).WillByDefault(Return(103));
  ON_CALL(iframe_driver_3, IsInPrimaryMainFrame).WillByDefault(Return(false));
  ON_CALL(iframe_driver_3, CheckViewAreaVisible)
      .WillByDefault(WithArg<1>(&PostResponse<true>));

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;

  // The main frame manager is added first but it is affiliated, so the iframe
  // manager 1 (which is exact match) will be preferred as reference. The
  // filled iframes have a different (same-site) origin than the main frame, so
  // that the reported login form origin can only come from a filled frame.
  form_managers.push_back(CreateFormManagerWithParsedForm(
      origin, form_data, mock_driver_, affiliated_match_fetcher));
  form_managers.push_back(CreateFormManagerWithParsedForm(
      iframe_origin, iframe_form_data, iframe_driver_1, exact_match_fetcher));
  form_managers.push_back(CreateFormManagerWithParsedForm(
      iframe_origin, iframe_form_data, iframe_driver_2, exact_match_fetcher));
  form_managers.push_back(CreateFormManagerWithParsedForm(
      origin, form_data, iframe_driver_3, affiliated_match_fetcher));

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  base::test::TestFuture<url::Origin, std::vector<int>>
      frame_filling_started_future;
  auto on_frame_filling_started_cb =
      base::BindLambdaForTesting([&](const url::Origin& login_form_origin,
                                     base::span<const int> global_frame_ids) {
        frame_filling_started_future.SetValue(
            login_form_origin,
            std::vector<int>(global_frame_ids.begin(), global_frame_ids.end()));
      });

  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      std::move(on_frame_filling_started_cb),
      /*on_login_done_cb=*/base::DoNothing());

  filler.AttemptLogin(&mock_password_manager_);
  EXPECT_EQ(frame_filling_started_future.Get<0>(), iframe_origin);
  EXPECT_THAT(
      frame_filling_started_future.Get<1>(),
      ElementsAre(iframe_driver_1.GetFrameId(), iframe_driver_2.GetFrameId()));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ActorLoginCredentialFillerTest,
                         ::testing::Bool());

class ActorLoginCredentialFillerReauthTest
    : public ActorLoginCredentialFillerTestBase,
      public ::testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  bool should_store_permission() const { return std::get<0>(GetParam()); }
  bool is_refactor_enabled() const { return std::get<1>(GetParam()); }

  void SetUp() override {
    feature_list_.InitWithFeatureState(
        password_manager::features::kDeviceReauthRefactor,
        is_refactor_enabled());
    ActorLoginCredentialFillerTestBase::SetUp();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(ActorLoginCredentialFillerReauthTest,
       RequestsReauthBeforeFillingAllFields) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate a signin form existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();

  base::test::TestFuture<LoginStatusResultOrError> future;
  ON_CALL(mock_is_task_in_focus_, Run).WillByDefault(Return(true));
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  MockDeviceAuthenticator* weak_device_authenticator =
      SetUpDeviceAuthenticatorToRequireReauth(mock_client_,
                                              is_refactor_enabled());

  // Check that the authenticator is invoked before filling.
  // Simulate successful reauth.
  EXPECT_CALL(*weak_device_authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(true));

  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .WillOnce(RunOnceCallback<4>(true));

  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .WillOnce(RunOnceCallback<4>(true));

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(),
            LoginStatusResult::kSuccessUsernameAndPasswordFilled);
}

TEST_P(ActorLoginCredentialFillerReauthTest,
       TaskNotInFocus_ReturnsErrorBeforeReauth) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate a signin form existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));

  base::test::TestFuture<LoginStatusResultOrError> future;
  EXPECT_CALL(mock_is_task_in_focus_, Run).WillOnce(Return(false));
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  SetUpDeviceAuthenticatorToRequireReauth(mock_client_, is_refactor_enabled(),
                                          /*expect_reauth=*/false);

  filler->AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kErrorDeviceReauthRequired);
  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_REAUTH_REQUIRED);
  expected_details.set_attempt_login_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *form_managers[0]->GetParsedObservedForm(), /*is_username_visible=*/true,
      /*is_password_visible=*/true);
  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerReauthTest, DoesntFillIfReauthFails) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());

  // Make sure a saved credential with a matching username exists.
  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  // Simulate a signin form existing on the page.
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));
  const PasswordForm* parsed_form = form_managers[0]->GetParsedObservedForm();

  // Set up the device authenticator and pretend that reauth before
  // filling is required.
  base::test::TestFuture<LoginStatusResultOrError> future;
  ON_CALL(mock_is_task_in_focus_, Run).WillByDefault(Return(true));
  auto filler = std::make_unique<ActorLoginCredentialFiller>(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback());
  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(Return(base::span(form_managers)));

  MockDeviceAuthenticator* weak_device_authenticator =
      SetUpDeviceAuthenticatorToRequireReauth(mock_client_,
                                              is_refactor_enabled());

  // Check that the authenticator is invoked before filling.
  // Simulate failed reauth.
  EXPECT_CALL(*weak_device_authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(false));

  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->username_element_renderer_id, Eq(kTestUsername),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(false), _))
      .Times(0);

  EXPECT_CALL(
      mock_driver_,
      FillField(parsed_form->password_element_renderer_id, Eq(kTestPassword),
                autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                autofill::IsSensitiveValue(true), _))
      .Times(0);

  filler->AttemptLogin(&mock_password_manager_);
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), LoginStatusResult::kErrorDeviceReauthFailed);
  AttemptLoginDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_AttemptLoginDetails_AttemptLoginOutcome_REAUTH_FAILED);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      *parsed_form, /*is_username_visible=*/true, /*is_password_visible=*/true);

  EXPECT_CALL(
      *mock_mqls_logger_,
      AddAttemptLoginDetails(EqualsAttemptLoginDetails(expected_details)));
  // Destroy the filler, because it sends logs in the destructor.
  filler.reset();
}

TEST_P(ActorLoginCredentialFillerReauthTest,
       DoesNotInvokeFrameFillingStartedCallbackWhenFormsDisappearDuringReauth) {
  const url::Origin origin = url::Origin::Create(GURL(kLoginUrl));
  const Credential credential =
      CreateTestCredential(kTestUsername, origin.GetURL(), origin);
  const FormData form_data = CreateSigninFormData(origin.GetURL());

  SetSavedCredential(&form_fetcher_, origin.GetURL(), kTestUsername,
                     kTestPassword);

  std::vector<std::unique_ptr<PasswordFormManager>> form_managers;
  form_managers.push_back(CreateFormManagerWithParsedForm(origin, form_data));

  bool frame_filling_started_called = false;
  auto on_frame_filling_started_cb =
      base::BindLambdaForTesting([&](const url::Origin& login_form_origin,
                                     base::span<const int> global_frame_ids) {
        frame_filling_started_called = true;
      });

  base::test::TestFuture<LoginStatusResultOrError> future;
  ON_CALL(mock_is_task_in_focus_, Run).WillByDefault(Return(true));
  ActorLoginCredentialFiller filler(
      origin, credential, should_store_permission(), &mock_client_,
      mqls_logger(), base::TimeTicks::Now(), mock_is_task_in_focus_.Get(),
      std::move(on_frame_filling_started_cb), future.GetCallback());

  EXPECT_CALL(mock_form_cache_, GetFormManagers)
      .WillRepeatedly(
          [&]() -> base::span<const std::unique_ptr<PasswordFormManager>> {
            return base::span(form_managers);
          });

  MockDeviceAuthenticator* weak_device_authenticator =
      SetUpDeviceAuthenticatorToRequireReauth(mock_client_,
                                              is_refactor_enabled());
  EXPECT_CALL(*weak_device_authenticator, AuthenticateWithMessage)
      .WillOnce([&](const std::u16string&,
                    base::OnceCallback<void(bool)> on_reauth_completed) {
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting(
                           [&, cb = std::move(on_reauth_completed)]() mutable {
                             form_managers.clear();
                             std::move(cb).Run(true);
                           }));
      });

  filler.AttemptLogin(&mock_password_manager_);
  const LoginStatusResultOrError& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), LoginStatusResult::kErrorNoFillableFields);
  EXPECT_FALSE(frame_filling_started_called);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ActorLoginCredentialFillerReauthTest,
                         ::testing::Combine(::testing::Bool(),
                                            ::testing::Bool()));

}  // namespace actor_login
