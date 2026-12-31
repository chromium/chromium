// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/actor_login_service_impl.h"

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "components/password_manager/core/browser/actor_login/actor_login_service.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/actor_login/internal/actor_login_metrics.h"
#include "components/password_manager/core/browser/actor_login/test/fake_actor_login_delegate_client.h"
#include "components/password_manager/core/browser/actor_login/test/mock_actor_login_delegate.h"
#include "components/password_manager/core/browser/actor_login/test/mock_actor_login_quality_logger.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor_login {

namespace {

using base::test::RunOnceCallback;
using testing::_;
using testing::Eq;
using testing::Return;

Credential CreateTestCredential() {
  Credential credential;
  credential.username = u"testusername";
  credential.source_site_or_app = u"example.com";
  credential.type = CredentialType::kPassword;
  return credential;
}

struct AttemptLoginTestCase {
  LoginStatusResult result;
  AttemptLoginResult metric;
  std::string test_case_name;
};

}  // namespace

class ActorLoginServiceImplTest : public testing::Test {
 public:
  ActorLoginServiceImplTest() {
    service_ = std::make_unique<ActorLoginServiceImpl>();
    service_->SetActorLoginDelegateFactoryForTesting(base::BindRepeating(
        [](MockActorLoginDelegate* delegate, ActorLoginDelegateClient*)
            -> ActorLoginDelegate* { return delegate; },
        base::Unretained(&mock_delegate_)));
  }

  scoped_refptr<MockActorLoginQualityLogger> mqls_logger() {
    return mock_mqls_logger_;
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  MockActorLoginDelegate mock_delegate_;
  std::unique_ptr<ActorLoginServiceImpl> service_;
  scoped_refptr<MockActorLoginQualityLogger> mock_mqls_logger_ =
      base::MakeRefCounted<MockActorLoginQualityLogger>();
};

TEST_F(ActorLoginServiceImplTest, GetCredentialsInvalidTabInterface) {
  base::HistogramTester histogram_tester;

  base::test::TestFuture<CredentialsOrError> future;
  service_->GetCredentials(/*client=*/nullptr,
                           /*has_sign_in_with_google_button=*/false,
                           mqls_logger(), future.GetCallback());

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), ActorLoginError::kInvalidTabInterface);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ActorLogin.GetCredentials.Result",
      GetCredentialsResult::kErrorInvalidTabInterface, 1);
}

TEST_F(ActorLoginServiceImplTest, GetCredentialsDelegatesToActorLoginDelegate) {
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);

  EXPECT_CALL(mock_delegate_,
              GetCredentials(/*has_sign_in_with_google_button=*/false, _, _));
  service_->GetCredentials(client.get(),
                           /*has_sign_in_with_google_button=*/false,
                           mqls_logger(), base::DoNothing());
}

TEST_F(ActorLoginServiceImplTest,
       GetCredentialsDelegatesToActorLoginDelegate_WithSiwgButton) {
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);

  EXPECT_CALL(mock_delegate_,
              GetCredentials(/*has_sign_in_with_google_button=*/true, _, _));
  service_->GetCredentials(client.get(),
                           /*has_sign_in_with_google_button=*/true,
                           mqls_logger(), base::DoNothing());
}

TEST_F(ActorLoginServiceImplTest, GetCredentials_Success) {
  base::HistogramTester histogram_tester;
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);

  std::vector<Credential> credentials;
  credentials.push_back(CreateTestCredential());

  base::test::TestFuture<CredentialsOrError> future;
  EXPECT_CALL(mock_delegate_, GetCredentials)
      .WillOnce(RunOnceCallback<2>(credentials));
  service_->GetCredentials(client.get(),
                           /*has_sign_in_with_google_button=*/false,
                           mqls_logger(), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  ASSERT_EQ(future.Get().value().size(), 1u);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ActorLogin.GetCredentials.Result",
      GetCredentialsResult::kSuccess, 1);
}

TEST_F(ActorLoginServiceImplTest, GetCredentials_ServiceBusy) {
  base::HistogramTester histogram_tester;
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);

  base::test::TestFuture<CredentialsOrError> future;
  EXPECT_CALL(mock_delegate_, GetCredentials)
      .WillOnce(RunOnceCallback<2>(
          base::unexpected(ActorLoginError::kFillingNotAllowed)));
  service_->GetCredentials(client.get(),
                           /*has_sign_in_with_google_button=*/false,
                           mqls_logger(), future.GetCallback());

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), ActorLoginError::kFillingNotAllowed);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ActorLogin.GetCredentials.Result",
      GetCredentialsResult::kErrorFillingNotAllowed, 1);
}

TEST_F(ActorLoginServiceImplTest, GetCredentials_FillingNotAllowed) {
  base::HistogramTester histogram_tester;
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);

  base::test::TestFuture<CredentialsOrError> future;
  EXPECT_CALL(mock_delegate_, GetCredentials)
      .WillOnce(
          RunOnceCallback<2>(base::unexpected(ActorLoginError::kServiceBusy)));
  service_->GetCredentials(client.get(),
                           /*has_sign_in_with_google_button=*/false,
                           mqls_logger(), future.GetCallback());

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), ActorLoginError::kServiceBusy);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ActorLogin.GetCredentials.Result",
      GetCredentialsResult::kErrorServiceBusy, 1);
}

TEST_F(ActorLoginServiceImplTest, AttemptLoginInvalidTabInterface) {
  base::HistogramTester histogram_tester;

  Credential credential = CreateTestCredential();
  base::test::TestFuture<LoginStatusResultOrError> future;
  service_->AttemptLogin(/*client=*/nullptr, credential, false, mqls_logger(),
                         base::TimeTicks::Now(),
                         /*frame_filling_started_cb=*/base::DoNothing(),
                         future.GetCallback(),
                         /*action_sequence_delegate=*/nullptr);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), ActorLoginError::kInvalidTabInterface);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ActorLogin.AttemptLogin.Result",
      AttemptLoginResult::kErrorInvalidTabInterface, 1);
}

TEST_F(ActorLoginServiceImplTest, AttemptLoginDelegatesToActorLoginDelegate) {
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);
  Credential credential = CreateTestCredential();

  EXPECT_CALL(mock_delegate_, AttemptLogin(Eq(credential), _, _, _, _, _, _));
  service_->AttemptLogin(
      client.get(), credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), base::DoNothing(),
      /*action_sequence_delegate=*/nullptr);
}

TEST_F(ActorLoginServiceImplTest, AttemptLogin_ServiceBusy) {
  base::HistogramTester histogram_tester;
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);
  Credential credential = CreateTestCredential();

  base::test::TestFuture<LoginStatusResultOrError> future;
  EXPECT_CALL(mock_delegate_, AttemptLogin(Eq(credential), _, _, _, _, _, _))
      .WillOnce(
          RunOnceCallback<5>(base::unexpected(ActorLoginError::kServiceBusy)));
  service_->AttemptLogin(
      client.get(), credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), ActorLoginError::kServiceBusy);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ActorLogin.AttemptLogin.Result",
      AttemptLoginResult::kErrorServiceBusy, 1);
}

TEST_F(ActorLoginServiceImplTest, AttemptLogin_FillingNotAllowed) {
  base::HistogramTester histogram_tester;
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);
  Credential credential = CreateTestCredential();

  base::test::TestFuture<LoginStatusResultOrError> future;
  EXPECT_CALL(mock_delegate_, AttemptLogin(Eq(credential), _, _, _, _, _, _))
      .WillOnce(RunOnceCallback<5>(
          base::unexpected(ActorLoginError::kFillingNotAllowed)));
  service_->AttemptLogin(
      client.get(), credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), ActorLoginError::kFillingNotAllowed);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ActorLogin.AttemptLogin.Result",
      AttemptLoginResult::kErrorFillingNotAllowed, 1);
}

class ActorLoginServiceImplAttemptLoginTest
    : public ActorLoginServiceImplTest,
      public testing::WithParamInterface<AttemptLoginTestCase> {};

TEST_P(ActorLoginServiceImplAttemptLoginTest, AttemptLoginResults) {
  const AttemptLoginTestCase& test_case = GetParam();
  base::HistogramTester histogram_tester;
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);
  Credential credential = CreateTestCredential();

  base::test::TestFuture<LoginStatusResultOrError> future;
  EXPECT_CALL(mock_delegate_, AttemptLogin(Eq(credential), _, _, _, _, _, _))
      .WillOnce(RunOnceCallback<5>(test_case.result));
  service_->AttemptLogin(
      client.get(), credential, false, mqls_logger(), base::TimeTicks::Now(),
      /*frame_filling_started_cb=*/base::DoNothing(), future.GetCallback(),
      /*action_sequence_delegate=*/nullptr);

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get().value(), test_case.result);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ActorLogin.AttemptLogin.Result", test_case.metric, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ActorLoginServiceImplAttemptLoginTest,
    testing::Values(
        AttemptLoginTestCase{LoginStatusResult::kErrorNoSigninForm,
                             AttemptLoginResult::kErrorNoSigninForm,
                             "ErrorNoSigninForm"},
        AttemptLoginTestCase{LoginStatusResult::kErrorInvalidCredential,
                             AttemptLoginResult::kErrorInvalidCredential,
                             "ErrorInvalidCredential"},
        AttemptLoginTestCase{
            LoginStatusResult::kSuccessUsernameAndPasswordFilled,
            AttemptLoginResult::kSuccessUsernameAndPasswordFilled,
            "SuccessUsernameAndPasswordFilled"},
        AttemptLoginTestCase{LoginStatusResult::kSuccessUsernameFilled,
                             AttemptLoginResult::kSuccessUsernameFilled,
                             "SuccessUsernameFilled"},
        AttemptLoginTestCase{LoginStatusResult::kSuccessPasswordFilled,
                             AttemptLoginResult::kSuccessPasswordFilled,
                             "SuccessPasswordFilled"},
        AttemptLoginTestCase{LoginStatusResult::kErrorNoFillableFields,
                             AttemptLoginResult::kErrorNoFillableFields,
                             "ErrorNoFillableFields"},
        AttemptLoginTestCase{LoginStatusResult::kErrorDeviceReauthRequired,
                             AttemptLoginResult::kErrorDeviceReauthRequired,
                             "ErrorDeviceReauthRequired"},
        AttemptLoginTestCase{LoginStatusResult::kErrorDeviceReauthFailed,
                             AttemptLoginResult::kErrorDeviceReauthFailed,
                             "ErrorDeviceReauthFailed"}),

    [](const testing::TestParamInfo<AttemptLoginTestCase>& info) {
      return info.param.test_case_name;
    });

TEST_F(ActorLoginServiceImplTest, AuthorizeFillingInvalidTabInterface) {
  base::test::TestFuture<PasswordOrError> future;
  service_->AuthorizeFilling(
      /*client=*/nullptr, CreateTestCredential(), /*target_frame=*/nullptr,
      future.GetCallback());

  EXPECT_EQ(future.Get(),
            base::unexpected(AuthorizeFillingError::kInvalidTabInterface));
}

TEST_F(ActorLoginServiceImplTest,
       AuthorizeFillingDelegatesToActorLoginDelegate) {
  auto client = std::make_unique<FakeActorLoginDelegateClient>(
      /*prefs=*/nullptr, /*origin=*/url::Origin(), /*client=*/nullptr,
      /*cleaning_service=*/nullptr);
  const Credential credential = CreateTestCredential();
  password_manager::StubPasswordManagerDriver driver;

  EXPECT_CALL(
      mock_delegate_,
      AuthorizeFilling(
          Eq(credential),
          testing::Property(
              &base::WeakPtr<password_manager::PasswordManagerDriver>::get,
              &driver),
          _));
  service_->AuthorizeFilling(client.get(), credential, driver.AsWeakPtr(),
                             base::DoNothing());
}

}  // namespace actor_login
