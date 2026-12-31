// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/login/auth/auth_session_authenticator.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_login_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chromeos/ash/components/cryptohome/system_salt_getter.h"
#include "chromeos/ash/components/dbus/cryptohome/UserDataAuth.pb.h"
#include "chromeos/ash/components/dbus/cryptohome/auth_factor.pb.h"
#include "chromeos/ash/components/dbus/cryptohome/key.pb.h"
#include "chromeos/ash/components/dbus/userdataauth/cryptohome_misc_client.h"
#include "chromeos/ash/components/dbus/userdataauth/mock_userdataauth_client.h"
#include "chromeos/ash/components/login/auth/auth_events_recorder.h"
#include "chromeos/ash/components/login/auth/authenticator.h"
#include "chromeos/ash/components/login/auth/mock_auth_status_consumer.h"
#include "chromeos/ash/components/login/auth/mock_safe_mode_delegate.h"
#include "chromeos/ash/components/login/auth/public/auth_failure.h"
#include "chromeos/ash/components/login/auth/public/cryptohome_key_constants.h"
#include "chromeos/ash/components/login/auth/public/online_password_mismatch_behavior.h"
#include "chromeos/ash/components/login/auth/public/user_context.h"
#include "components/account_id/account_id.h"
#include "components/prefs/testing_pref_service.h"
#include "components/user_manager/known_user.h"
#include "components/user_manager/user_type.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using cryptohome::KeyData;
using testing::_;
using testing::AllOf;
using testing::AtMost;
using testing::Return;
using user_data_auth::AddAuthFactorReply;
using user_data_auth::AUTH_FACTOR_TYPE_KIOSK;
using user_data_auth::AUTH_FACTOR_TYPE_PASSWORD;
using user_data_auth::AUTH_INTENT_DECRYPT;
using user_data_auth::AUTH_INTENT_VERIFY_ONLY;
using user_data_auth::AuthenticateAuthFactorReply;
using user_data_auth::AuthFactor;
using user_data_auth::CreatePersistentUserReply;
using user_data_auth::ListAuthFactorsReply;
using user_data_auth::PrepareEphemeralVaultReply;
using user_data_auth::PrepareGuestVaultReply;
using user_data_auth::PreparePersistentVaultReply;
using user_data_auth::RemoveReply;
using user_data_auth::StartAuthSessionReply;

namespace ash {

namespace {

constexpr char kEmail[] = "fake-email@example.com";
constexpr char kPassword[] = "pass";
constexpr char kFirstAuthSessionId[] = "123";
constexpr char kSecondAuthSessionId[] = "456";

// Matchers that verify the given cryptohome ...Request protobuf has the
// expected auth_session_id.
MATCHER(WithFirstAuthSessionId, "") {
  return arg.auth_session_id() == kFirstAuthSessionId;
}

MATCHER(WithSecondAuthSessionId, "") {
  return arg.auth_session_id() == kSecondAuthSessionId;
}

// Matcher for `ListAuthFactors` that checks its account_id.
MATCHER(WithAccountId, "") {
  return arg.account_id().account_id() == kEmail;
}

// Matcher for `StartAuthSessionRequest` that checks its account_id, intent, and
// that the user is persistent.
MATCHER_P(WithPersistentAccountId, intent, "") {
  return arg.account_id().account_id() == kEmail && !arg.is_ephemeral_user() &&
         arg.intent() == intent;
}

// Matcher for `StartAuthSessionRequest` that checks its account_id, intent, and
// that the user is ephemeral.
MATCHER_P(WithEphemeralAccountId, intent, "") {
  return arg.account_id().account_id() == kEmail && arg.is_ephemeral_user() &&
         arg.intent() == intent;
}

// Matcher for `AuthenticateAuthFactorRequest` that verify the key properties.
MATCHER_P(WithPasswordFactorAuth, expected_label, "") {
  if (!arg.auth_input().has_password_input()) {
    return false;
  }
  if (arg.auth_factor_labels().size() != 1 ||
      arg.auth_factor_labels(0) != expected_label) {
    return false;
  }

  // Validate the password is already hashed here.
  EXPECT_NE(arg.auth_input().password_input().secret(), "");
  EXPECT_NE(arg.auth_input().password_input().secret(), kPassword);
  return true;
}

// Matcher `AddAuthFactorRequest` that verify the key properties.
MATCHER_P(WithPasswordFactorAdd, expected_label, "") {
  if (!arg.auth_input().has_password_input()) {
    return false;
  }
  if (arg.auth_factor().label() != expected_label) {
    return false;
  }
  if (arg.auth_factor().type() != user_data_auth::AUTH_FACTOR_TYPE_PASSWORD) {
    return false;
  }

  // Validate the password is already hashed here.
  EXPECT_NE(arg.auth_input().password_input().secret(), "");
  EXPECT_NE(arg.auth_input().password_input().secret(), kPassword);
  return true;
}

MATCHER(WithKioskKey, "") {
  return arg.authorization().key().data().type() == KeyData::KEY_TYPE_KIOSK &&
         arg.authorization().key().data().label() ==
             kCryptohomePublicMountLabel;
}

MATCHER(WithKioskFactorAdd, "") {
  if (!arg.auth_input().has_kiosk_input()) {
    return false;
  }
  if (arg.auth_factor().label() != kCryptohomePublicMountLabel) {
    return false;
  }
  if (arg.auth_factor().type() != user_data_auth::AUTH_FACTOR_TYPE_KIOSK) {
    return false;
  }
  return true;
}

MATCHER(WithKioskFactorAuth, "") {
  if (!arg.auth_input().has_kiosk_input()) {
    return false;
  }
  if (arg.auth_factor_labels().size() != 1 ||
      arg.auth_factor_labels(0) != kCryptohomePublicMountLabel) {
    return false;
  }
  return true;
}

// GMock action that runs the callback (which is expected to be the second
// argument in the mocked function) with the given reply.
template <typename ReplyType>
auto ReplyWith(const ReplyType& reply) {
  return base::test::RunOnceCallback<1>(reply);
}

StartAuthSessionReply BuildStartReply(const std::string& auth_session_id,
                                      bool user_exists,
                                      const std::vector<AuthFactor>& factors) {
  StartAuthSessionReply reply;
  reply.set_auth_session_id(auth_session_id);
  reply.set_user_exists(user_exists);
  for (const auto& factor : factors) {
    (*reply.add_auth_factors()) = factor;

    auto* factor_with_status = reply.add_configured_auth_factors_with_status();
    factor_with_status->mutable_status_info();
    *factor_with_status->mutable_auth_factor() = factor;
    factor_with_status->mutable_status_info()->set_time_available_in(0);
    factor_with_status->mutable_status_info()->set_time_expiring_in(
        std::numeric_limits<uint64_t>::max());
  }
  return reply;
}

AuthenticateAuthFactorReply BuildAuthenticateFactorSuccessReply() {
  AuthenticateAuthFactorReply reply;
  reply.mutable_auth_properties()->add_authorized_for(
      user_data_auth::AUTH_INTENT_DECRYPT);
  reply.mutable_auth_properties()->set_seconds_left(5 * 60);
  return reply;
}

AuthenticateAuthFactorReply BuildAuthenticateFactorFailureReply() {
  AuthenticateAuthFactorReply reply;
  reply.set_error(user_data_auth::CRYPTOHOME_ERROR_AUTHORIZATION_KEY_FAILED);
  reply.mutable_error_info()->set_primary_action(
      user_data_auth::PRIMARY_INCORRECT_AUTH);
  return reply;
}

CreatePersistentUserReply BuildCreatePersistentUserReply() {
  CreatePersistentUserReply reply;
  reply.mutable_auth_properties()->add_authorized_for(
      user_data_auth::AUTH_INTENT_DECRYPT);
  reply.mutable_auth_properties()->set_seconds_left(5 * 60);
  return reply;
}

PrepareEphemeralVaultReply BuildPrepareEphemeralVaultReply() {
  PrepareEphemeralVaultReply reply;
  reply.mutable_auth_properties()->add_authorized_for(
      user_data_auth::AUTH_INTENT_DECRYPT);
  reply.mutable_auth_properties()->set_seconds_left(5 * 60);
  return reply;
}

// Reply for an attempt on an already locked out PinWeaver-backed factor (the
// secret is not checked), as observed on devices.
AuthenticateAuthFactorReply BuildAuthenticateFactorLockedReply() {
  AuthenticateAuthFactorReply reply;
  reply.set_error(user_data_auth::CRYPTOHOME_ERROR_TPM_DEFEND_LOCK);
  reply.mutable_error_info()->set_primary_action(
      user_data_auth::PRIMARY_FACTOR_LOCKED_OUT);
  return reply;
}

// Reply for the wrong attempt that triggers the lockout of a PinWeaver-backed
// factor, as observed on devices.
AuthenticateAuthFactorReply BuildAuthenticateFactorLockTriggeredReply() {
  AuthenticateAuthFactorReply reply;
  reply.set_error(user_data_auth::CRYPTOHOME_ERROR_CREDENTIAL_LOCKED);
  reply.mutable_error_info()->set_primary_action(
      user_data_auth::PRIMARY_FACTOR_LOCKED_OUT);
  return reply;
}

// Reply for an attempt during a TPM-wide dictionary attack lockout.
AuthenticateAuthFactorReply BuildAuthenticateFactorTpmLockoutReply() {
  AuthenticateAuthFactorReply reply;
  reply.set_error(user_data_auth::CRYPTOHOME_ERROR_TPM_DEFEND_LOCK);
  reply.mutable_error_info()->set_primary_action(
      user_data_auth::PRIMARY_TPM_LOCKOUT);
  return reply;
}

// Reply for an attempt on a locked out factor from a cryptohome that doesn't
// report the error info.
AuthenticateAuthFactorReply BuildAuthenticateFactorLockedReplyWithoutInfo() {
  AuthenticateAuthFactorReply reply;
  reply.set_error(user_data_auth::CRYPTOHOME_ERROR_TPM_DEFEND_LOCK);
  return reply;
}

AuthFactor PasswordFactor(const std::string& label) {
  AuthFactor factor;
  factor.set_type(AUTH_FACTOR_TYPE_PASSWORD);
  factor.set_label(label);
  factor.mutable_common_metadata();
  factor.mutable_password_metadata();
  return factor;
}

AuthFactor KioskFactor() {
  AuthFactor factor;
  factor.set_type(AUTH_FACTOR_TYPE_KIOSK);
  factor.set_label(kCryptohomePublicMountLabel);
  factor.mutable_common_metadata();
  factor.mutable_kiosk_metadata();
  return factor;
}

AuthFactor RecoveryFactor() {
  AuthFactor factor;
  factor.set_type(user_data_auth::AUTH_FACTOR_TYPE_CRYPTOHOME_RECOVERY);
  factor.set_label(kCryptohomeRecoveryKeyLabel);
  factor.mutable_common_metadata();
  factor.mutable_cryptohome_recovery_metadata();
  return factor;
}

}  // namespace

class AuthSessionAuthenticatorTest : public testing::Test {
 protected:
  const AccountId kAccountId = AccountId::FromUserEmail(kEmail);

  AuthSessionAuthenticatorTest() {
    auth_events_recorder_ = AuthEventsRecorder::CreateForTesting();
    auth_events_recorder_->OnAuthenticationSurfaceChange(
        AuthEventsRecorder::AuthenticationSurface::kLogin);
    CryptohomeMiscClient::InitializeFake();
    SystemSaltGetter::Initialize();
    UserDataAuthClient::OverrideGlobalInstanceForTesting(&userdataauth_);

    EXPECT_CALL(auth_status_consumer_, OnAuthSuccess(_))
        .Times(AtMost(1))
        .WillOnce([this](const UserContext& user_context) {
          on_auth_success_future_.SetValue(user_context);
        });
    EXPECT_CALL(auth_status_consumer_, OnAuthFailure(_))
        .Times(AtMost(1))
        .WillOnce([this](const AuthFailure& error) {
          on_auth_failure_future_.SetValue(error);
        });
    EXPECT_CALL(auth_status_consumer_, OnOnlinePasswordUnusable(_, _))
        .Times(AtMost(1))
        .WillOnce([this](std::unique_ptr<UserContext> user_context,
                         bool online_password_mismatch) {
          on_online_password_unusable_future_.SetValue(
              *user_context, online_password_mismatch);
          if (online_password_mismatch) {
            on_password_change_detected_future_.SetValue(*user_context);
          }
        });
    EXPECT_CALL(auth_status_consumer_, OnOffTheRecordAuthSuccess())
        .Times(AtMost(1))
        .WillOnce([this]() {
          on_off_the_record_auth_success_future_.SetValue(true);
        });
  }

  ~AuthSessionAuthenticatorTest() override {
    SystemSaltGetter::Shutdown();
    CryptohomeMiscClient::Shutdown();
  }

  void RegisterPrefs() {
    user_manager::UserDirectoryIntegrityManager::RegisterLocalStatePrefs(
        local_state_.registry());
    user_manager::KnownUser::RegisterPrefs(local_state_.registry());
    local_state_.registry()->RegisterIntegerPref(
        prefs::kDeviceOnlinePasswordMismatchBehavior,
        static_cast<int>(DeviceOnlinePasswordMismatchBehavior::kDefault));
  }

  void CreateAuthenticator() {
    auto owned_safe_mode_delegate = std::make_unique<MockSafeModeDelegate>();
    safe_mode_delegate_ = owned_safe_mode_delegate.get();
    ON_CALL(*safe_mode_delegate_, IsSafeMode).WillByDefault(Return(false));
    RegisterPrefs();
    authenticator_ = base::MakeRefCounted<AuthSessionAuthenticator>(
        &auth_status_consumer_, std::move(owned_safe_mode_delegate),
        /*user_recorder=*/base::DoNothing(), /* new_user_can_be_owner=*/false,
        &local_state_);
  }

  MockUserDataAuthClient& userdataauth() { return userdataauth_; }

  Authenticator& authenticator() {
    DCHECK(authenticator_);
    return *authenticator_;
  }

  base::test::TestFuture<UserContext>& on_auth_success_future() {
    return on_auth_success_future_;
  }
  base::test::TestFuture<AuthFailure>& on_auth_failure_future() {
    return on_auth_failure_future_;
  }
  base::test::TestFuture<UserContext>& on_password_change_detected_future() {
    return on_password_change_detected_future_;
  }
  base::test::TestFuture<UserContext, bool>&
  on_online_password_unusable_future() {
    return on_online_password_unusable_future_;
  }
  base::test::TestFuture<bool>& on_off_the_record_auth_success_future() {
    return on_off_the_record_auth_success_future_;
  }

  // Configures the DeviceOnlinePasswordMismatchBehavior AutoWipe policy, for
  // an enterprise-managed user if `managed`. Must be called after
  // `CreateAuthenticator()`.
  void SetAutoWipePolicy(bool managed) {
    local_state_.SetInteger(
        prefs::kDeviceOnlinePasswordMismatchBehavior,
        static_cast<int>(DeviceOnlinePasswordMismatchBehavior::kAutoWipe));
    user_manager::KnownUser(&local_state_)
        .SetIsEnterpriseManaged(kAccountId, managed);
  }

  TestingPrefServiceSimple& local_state() { return local_state_; }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  base::test::TestFuture<UserContext> on_auth_success_future_;
  base::test::TestFuture<AuthFailure> on_auth_failure_future_;
  base::test::TestFuture<UserContext> on_password_change_detected_future_;
  base::test::TestFuture<UserContext, bool> on_online_password_unusable_future_;
  base::test::TestFuture<bool> on_off_the_record_auth_success_future_;
  MockUserDataAuthClient userdataauth_;
  MockAuthStatusConsumer auth_status_consumer_{
      /*quit_closure=*/base::DoNothing()};
  scoped_refptr<AuthSessionAuthenticator> authenticator_;
  // Unowned (points to the object owned by `authenticator_`).
  raw_ptr<MockSafeModeDelegate> safe_mode_delegate_ = nullptr;
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<AuthEventsRecorder> auth_events_recorder_;
};

// Test the `CompleteLogin()` method in the new regular user scenario.
TEST_F(AuthSessionAuthenticatorTest, CompleteLoginRegularNew) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(ReplyWith(BuildStartReply(kFirstAuthSessionId,
                                          /*user_exists=*/false,
                                          /*factors=*/{})));
  EXPECT_CALL(userdataauth(), CreatePersistentUser(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(BuildCreatePersistentUserReply()));
  EXPECT_CALL(userdataauth(),
              PreparePersistentVault(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(PreparePersistentVaultReply()));

  EXPECT_CALL(userdataauth(), ListAuthFactors(WithAccountId(), _))
      .WillOnce(ReplyWith(ListAuthFactorsReply()));

  // Act.
  authenticator().CompleteLogin(/*ephemeral=*/false, std::move(user_context));
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `CompleteLogin()` method in the existing regular user scenario.
TEST_F(AuthSessionAuthenticatorTest, CompleteLoginRegularExisting) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(ReplyWith(BuildStartReply(
          kFirstAuthSessionId, /*user_exists=*/true,
          /*factors=*/{PasswordFactor(kCryptohomeGaiaKeyLabel)})));
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorSuccessReply()));
  EXPECT_CALL(userdataauth(),
              PreparePersistentVault(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(PreparePersistentVaultReply()));

  user_data_auth::ListAuthFactorsReply reply;
  auto* factor = reply.add_configured_auth_factors();
  factor->set_type(user_data_auth::AUTH_FACTOR_TYPE_PASSWORD);
  factor->set_label(kCryptohomeGaiaKeyLabel);
  reply.add_supported_auth_factors(user_data_auth::AUTH_FACTOR_TYPE_PASSWORD);
  reply.add_supported_auth_factors(user_data_auth::AUTH_FACTOR_TYPE_PIN);
  EXPECT_CALL(userdataauth(), ListAuthFactors(WithAccountId(), _))
      .WillOnce(ReplyWith(reply));

  // Act.
  authenticator().CompleteLogin(/*ephemeral=*/false, std::move(user_context));
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `CompleteLogin()` method in the password change scenario for the
// existing regular user.
TEST_F(AuthSessionAuthenticatorTest,
       CompleteLoginRegularExistingPasswordChangeRecoveryEnabled) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(ReplyWith(BuildStartReply(
          kFirstAuthSessionId,
          /*user_exists=*/true,
          /*factors=*/{PasswordFactor(kCryptohomeGaiaKeyLabel)})));
  // Set up the cryptohome authentication request to return a failure, since
  // we're simulating the case when it only knows about the old password.
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorFailureReply()));

  // Act.
  authenticator().CompleteLogin(/*ephemeral=*/false, std::move(user_context));
  const UserContext got_user_context =
      on_password_change_detected_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `CompleteLogin()` method in the ephemeral user scenario.
TEST_F(AuthSessionAuthenticatorTest, CompleteLoginEphemeral) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithEphemeralAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(ReplyWith(BuildStartReply(kFirstAuthSessionId,
                                          /*user_exists=*/false,
                                          /*factors=*/{})));
  EXPECT_CALL(userdataauth(),
              PrepareEphemeralVault(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(BuildPrepareEphemeralVaultReply()));

  // TODO(b/344603210): restore parameter once we have
  // long-term implementation.
  EXPECT_CALL(
      userdataauth(),
      AddAuthFactor(AllOf(WithFirstAuthSessionId(),
                          WithPasswordFactorAdd(kCryptohomeGaiaKeyLabel)),
                    _))
      .WillOnce(ReplyWith(AddAuthFactorReply()));
  EXPECT_CALL(userdataauth(), ListAuthFactors(WithAccountId(), _))
      .WillOnce(ReplyWith(ListAuthFactorsReply()));

  // Act.
  authenticator().CompleteLogin(/*ephemeral=*/true, std::move(user_context));
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `CompleteLogin()` method in the scenario when an ephemeral login is
// requested while having stale persistent data for the same user.
TEST_F(AuthSessionAuthenticatorTest, CompleteLoginEphemeralStaleData) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  {
    testing::InSequence seq;
    EXPECT_CALL(
        userdataauth(),
        StartAuthSession(WithEphemeralAccountId(AUTH_INTENT_DECRYPT), _))
        .WillOnce(
            ReplyWith(BuildStartReply(kFirstAuthSessionId, /*user_exists=*/true,
                                      /*factors=*/{})))
        .RetiresOnSaturation();
    EXPECT_CALL(userdataauth(), Remove(WithFirstAuthSessionId(), _))
        .WillOnce(ReplyWith(RemoveReply()));
    EXPECT_CALL(
        userdataauth(),
        StartAuthSession(WithEphemeralAccountId(AUTH_INTENT_DECRYPT), _))
        .WillOnce(ReplyWith(BuildStartReply(kSecondAuthSessionId,
                                            /*user_exists=*/false,
                                            /*factors=*/{})));
    EXPECT_CALL(userdataauth(),
                PrepareEphemeralVault(WithSecondAuthSessionId(), _))
        .WillOnce(ReplyWith(BuildPrepareEphemeralVaultReply()));

    // TODO(b/344603210): restore parameter once we have
    // long-term implementation.
    EXPECT_CALL(
        userdataauth(),
        AddAuthFactor(AllOf(WithSecondAuthSessionId(),
                            WithPasswordFactorAdd(kCryptohomeGaiaKeyLabel)),
                      _))
        .WillOnce(ReplyWith(AddAuthFactorReply()));
    EXPECT_CALL(userdataauth(), ListAuthFactors(WithAccountId(), _))
        .WillOnce(ReplyWith(ListAuthFactorsReply()));
  }

  // Act.
  authenticator().CompleteLogin(/*ephemeral=*/true, std::move(user_context));
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kSecondAuthSessionId);
}

// Test the `AuthenticateToLogin()` method in the successful scenario.
TEST_F(AuthSessionAuthenticatorTest, AuthenticateToLogin) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(ReplyWith(BuildStartReply(
          kFirstAuthSessionId,
          /*user_exists=*/true,
          /*factors=*/{PasswordFactor(kCryptohomeGaiaKeyLabel)})));
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorSuccessReply()));
  EXPECT_CALL(userdataauth(),
              PreparePersistentVault(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(PreparePersistentVaultReply()));

  // Act.
  authenticator().AuthenticateToLogin(/*ephemeral=*/false,
                                      std::move(user_context));
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `AuthenticateToLogin()` method in the authentication failure
// scenario.
TEST_F(AuthSessionAuthenticatorTest, AuthenticateToLoginAuthFailure) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(ReplyWith(BuildStartReply(
          kFirstAuthSessionId, /*user_exists=*/true,
          /*factors=*/{PasswordFactor(kCryptohomeGaiaKeyLabel)})));
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorFailureReply()));

  // Act.
  authenticator().AuthenticateToLogin(/*ephemeral=*/false,
                                      std::move(user_context));
  const AuthFailure auth_failure = on_auth_failure_future().Get();

  // Assert.
  EXPECT_EQ(auth_failure.reason(), AuthFailure::COULD_NOT_MOUNT_CRYPTOHOME);
}

// Test the `LoginOffTheRecord()` method in the successful scenario.
TEST_F(AuthSessionAuthenticatorTest, LoginOffTheRecord) {
  // Arrange.
  CreateAuthenticator();
  EXPECT_CALL(userdataauth(), PrepareGuestVault(_, _))
      .WillOnce(ReplyWith(PrepareGuestVaultReply()));

  // Act.
  authenticator().LoginOffTheRecord();
  EXPECT_TRUE(on_off_the_record_auth_success_future().Wait());
}

// Test the `LoginAsPublicSession()` method in the successful scenario.
TEST_F(AuthSessionAuthenticatorTest, LoginAsPublicSession) {
  // Arrange.
  CreateAuthenticator();
  UserContext user_context(user_manager::UserType::kPublicAccount, kAccountId);
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithEphemeralAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(ReplyWith(BuildStartReply(kFirstAuthSessionId,
                                          /*user_exists=*/false,
                                          /*factors=*/{})));
  EXPECT_CALL(userdataauth(),
              PrepareEphemeralVault(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(BuildPrepareEphemeralVaultReply()));

  // Act.
  authenticator().LoginAsPublicSession(user_context);
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `LoginAsKioskAccount()` method in the scenario when the kiosk
// homedir needs to be created.
TEST_F(AuthSessionAuthenticatorTest, LoginAsKioskAccountNew) {
  // Arrange.
  CreateAuthenticator();
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(
          ReplyWith(BuildStartReply(kFirstAuthSessionId, /*user_exists=*/false,
                                    /*factors=*/{})));
  EXPECT_CALL(userdataauth(), CreatePersistentUser(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(BuildCreatePersistentUserReply()));
  EXPECT_CALL(userdataauth(),
              PreparePersistentVault(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(PreparePersistentVaultReply()));
  EXPECT_CALL(
      userdataauth(),
      AddAuthFactor(AllOf(WithFirstAuthSessionId(), WithKioskFactorAdd()), _))
      .WillOnce(ReplyWith(AddAuthFactorReply()));
  // Note: kiosk flow, unlike other, does not request to list auth factors,
  // as no further editing is assumed.

  // Act.
  authenticator().LoginAsKioskAccount(kAccountId, /*ephemeral=*/false);
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `LoginAsKioskAccount()` method in the scenario when the kiosk
// homedir already exists.
TEST_F(AuthSessionAuthenticatorTest, LoginAsKioskAccountExisting) {
  // Arrange.
  CreateAuthenticator();
  KeyData key_data;
  key_data.set_type(KeyData::KEY_TYPE_KIOSK);
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(
          ReplyWith(BuildStartReply(kFirstAuthSessionId, /*user_exists=*/true,
                                    /*factors=*/{KioskFactor()})));
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(), WithKioskFactorAuth()), _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorSuccessReply()));
  EXPECT_CALL(userdataauth(),
              PreparePersistentVault(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(PreparePersistentVaultReply()));

  // Act.
  authenticator().LoginAsKioskAccount(kAccountId, /*ephemeral=*/false);
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `LoginAsKioskAccount()` method in the ephemeral kiosk scenario.
TEST_F(AuthSessionAuthenticatorTest, LoginAsKioskAccountEphemeral) {
  // Arrange.
  CreateAuthenticator();
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithEphemeralAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(ReplyWith(BuildStartReply(kFirstAuthSessionId,
                                          /*user_exists=*/false,
                                          /*factors=*/{})));
  EXPECT_CALL(userdataauth(),
              PrepareEphemeralVault(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(BuildPrepareEphemeralVaultReply()));

  // Act.
  authenticator().LoginAsKioskAccount(kAccountId, /*ephemeral=*/true);
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `LoginAsKioskAccount()` method in the scenario when an ephemeral
// kiosk is requested while having stale persistent data for the same user.
TEST_F(AuthSessionAuthenticatorTest, LoginAsKioskAccountEphemeralStaleData) {
  // Arrange.
  CreateAuthenticator();
  {
    testing::InSequence seq;
    EXPECT_CALL(
        userdataauth(),
        StartAuthSession(WithEphemeralAccountId(AUTH_INTENT_DECRYPT), _))
        .WillOnce(ReplyWith(BuildStartReply(kFirstAuthSessionId,
                                            /*user_exists=*/true,
                                            /*factors=*/{})))
        .RetiresOnSaturation();
    EXPECT_CALL(userdataauth(), Remove(WithFirstAuthSessionId(), _))
        .WillOnce(ReplyWith(RemoveReply()));
    EXPECT_CALL(
        userdataauth(),
        StartAuthSession(WithEphemeralAccountId(AUTH_INTENT_DECRYPT), _))
        .WillOnce(ReplyWith(BuildStartReply(kSecondAuthSessionId,
                                            /*user_exists=*/false,
                                            /*factors=*/{})));
    EXPECT_CALL(userdataauth(),
                PrepareEphemeralVault(WithSecondAuthSessionId(), _))
        .WillOnce(ReplyWith(BuildPrepareEphemeralVaultReply()));
  }

  // Act.
  authenticator().LoginAsKioskAccount(kAccountId, /*ephemeral=*/true);
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kSecondAuthSessionId);
}

// Test the `AuthenticateToUnlock()` method in the successful scenario.
TEST_F(AuthSessionAuthenticatorTest, AuthenticateToUnlock) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(
      userdataauth(),
      StartAuthSession(WithPersistentAccountId(AUTH_INTENT_VERIFY_ONLY), _))
      .WillOnce(ReplyWith(BuildStartReply(
          kFirstAuthSessionId,
          /*user_exists=*/true,
          /*factors=*/{PasswordFactor(kCryptohomeGaiaKeyLabel)})));
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorSuccessReply()));

  // Act.
  authenticator().AuthenticateToUnlock(/*ephemeral=*/false,
                                       std::move(user_context));
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `AuthenticateToUnlock()` method in the successful scenario for
// ephemeral user with the configured password.
TEST_F(AuthSessionAuthenticatorTest, AuthenticateToUnlockEphemeral) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(
      userdataauth(),
      StartAuthSession(WithEphemeralAccountId(AUTH_INTENT_VERIFY_ONLY), _))
      .WillOnce(ReplyWith(BuildStartReply(
          kFirstAuthSessionId,
          /*user_exists=*/true,
          /*factors=*/{PasswordFactor(kCryptohomeGaiaKeyLabel)})));
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorSuccessReply()));

  // Act.
  authenticator().AuthenticateToUnlock(/*ephemeral=*/true,
                                       std::move(user_context));
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `AuthenticateToUnlock()` method in the successful scenario for
// Managed Guest Session with the configured password (e.g., Imprivata).
TEST_F(AuthSessionAuthenticatorTest, AuthenticateToUnlockMgs) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kPublicAccount, kAccountId);
  EXPECT_CALL(
      userdataauth(),
      StartAuthSession(WithEphemeralAccountId(AUTH_INTENT_VERIFY_ONLY), _))
      .WillOnce(ReplyWith(BuildStartReply(
          kFirstAuthSessionId,
          /*user_exists=*/true,
          /*factors=*/{PasswordFactor(kCryptohomeGaiaKeyLabel)})));
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorSuccessReply()));

  // Act.
  authenticator().AuthenticateToUnlock(/*ephemeral=*/true,
                                       std::move(user_context));
  const UserContext got_user_context = on_auth_success_future().Get();

  // Assert.
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// Test the `AuthenticateToUnlock()` method in the authentication failure
// scenario.
TEST_F(AuthSessionAuthenticatorTest, AuthenticateToUnlockinAuthFailure) {
  // Arrange.
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(
      userdataauth(),
      StartAuthSession(WithPersistentAccountId(AUTH_INTENT_VERIFY_ONLY), _))
      .WillOnce(ReplyWith(BuildStartReply(
          kFirstAuthSessionId, /*user_exists=*/true,
          /*factors=*/{PasswordFactor(kCryptohomeGaiaKeyLabel)})));
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorFailureReply()));

  // Act.
  authenticator().AuthenticateToUnlock(/*ephemeral=*/false,
                                       std::move(user_context));
  const AuthFailure auth_failure = on_auth_failure_future().Get();

  // Assert.
  EXPECT_EQ(auth_failure.reason(), AuthFailure::UNLOCK_FAILED);
}

// Tests for routing a password lockout during online re-authentication to
// cryptohome recovery for users who have a recovery factor
// (PasswordLockoutRecoveryRouting feature).
class AuthSessionAuthenticatorRecoveryRoutingTest
    : public AuthSessionAuthenticatorTest {
 protected:
  AuthSessionAuthenticatorRecoveryRoutingTest() {
    feature_list_.InitAndEnableFeature(
        features::kPasswordLockoutRecoveryRouting);
  }

  std::unique_ptr<UserContext> CreatePasswordUserContext() {
    auto user_context = std::make_unique<UserContext>(
        user_manager::UserType::kRegular, kAccountId);
    user_context->SetKey(Key(kPassword));
    return user_context;
  }

  // Sets up an auth session for a user with a GAIA password factor (and a
  // recovery factor if `with_recovery`), where authenticating with the
  // password replies with `reply`. The factor status is never checked.
  void ExpectPasswordAuthentication(bool with_recovery,
                                    const AuthenticateAuthFactorReply& reply) {
    std::vector<AuthFactor> factors = {PasswordFactor(kCryptohomeGaiaKeyLabel)};
    if (with_recovery) {
      factors.push_back(RecoveryFactor());
    }
    EXPECT_CALL(
        userdataauth(),
        StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
        .WillOnce(ReplyWith(BuildStartReply(kFirstAuthSessionId,
                                            /*user_exists=*/true, factors)));
    EXPECT_CALL(userdataauth(),
                AuthenticateAuthFactor(
                    AllOf(WithFirstAuthSessionId(),
                          WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                    _))
        .WillOnce(ReplyWith(reply));
    EXPECT_CALL(userdataauth(), ListAuthFactors(_, _)).Times(0);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The online re-authentication attempt that triggers the lockout: a user with
// a recovery factor is sent to recovery.
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginLockTriggeredWithRecovery) {
  CreateAuthenticator();
  ExpectPasswordAuthentication(/*with_recovery=*/true,
                               BuildAuthenticateFactorLockTriggeredReply());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_password_change_detected_future().Get().GetAccountId(),
            kAccountId);
  EXPECT_FALSE(on_auth_failure_future().IsReady());
}

// Online re-authentication of a user with a recovery factor whose password is
// already locked out: sent to recovery as well.
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginLockedWithRecovery) {
  CreateAuthenticator();
  ExpectPasswordAuthentication(/*with_recovery=*/true,
                               BuildAuthenticateFactorLockedReply());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_password_change_detected_future().Get().GetAccountId(),
            kAccountId);
  EXPECT_FALSE(on_auth_failure_future().IsReady());
}

// A TPM-wide dictionary attack lockout isn't a password lockout: today's
// behavior.
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginTpmLockoutWithRecoveryUnchanged) {
  CreateAuthenticator();
  ExpectPasswordAuthentication(/*with_recovery=*/true,
                               BuildAuthenticateFactorTpmLockoutReply());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_auth_failure_future().Get().reason(),
            AuthFailure::COULD_NOT_MOUNT_CRYPTOHOME);
}

// Without the error info (e.g. older cryptohome), nothing changes.
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginLockedWithoutInfoUnchanged) {
  CreateAuthenticator();
  ExpectPasswordAuthentication(/*with_recovery=*/true,
                               BuildAuthenticateFactorLockedReplyWithoutInfo());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_auth_failure_future().Get().reason(),
            AuthFailure::COULD_NOT_MOUNT_CRYPTOHOME);
}

// Without a recovery factor, nothing changes.
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginLockTriggeredWithoutRecovery) {
  CreateAuthenticator();
  ExpectPasswordAuthentication(/*with_recovery=*/false,
                               BuildAuthenticateFactorLockTriggeredReply());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_auth_failure_future().Get().reason(),
            AuthFailure::COULD_NOT_MOUNT_CRYPTOHOME);
}

TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginLockedWithoutRecovery) {
  CreateAuthenticator();
  ExpectPasswordAuthentication(/*with_recovery=*/false,
                               BuildAuthenticateFactorLockedReply());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_auth_failure_future().Get().reason(),
            AuthFailure::COULD_NOT_MOUNT_CRYPTOHOME);
}

// The login pod is not affected.
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       AuthenticateToLoginLockedWithRecoveryUnchanged) {
  CreateAuthenticator();
  ExpectPasswordAuthentication(/*with_recovery=*/true,
                               BuildAuthenticateFactorLockedReply());

  authenticator().AuthenticateToLogin(/*ephemeral=*/false,
                                      CreatePasswordUserContext());

  EXPECT_EQ(on_auth_failure_future().Get().reason(),
            AuthFailure::COULD_NOT_MOUNT_CRYPTOHOME);
}

// With the AutoWipe policy, routing an attempt on an already locked out factor
// to the alternative authentication flow would wipe the cryptohome of a managed
// user whose password might not have changed: today's behavior.
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginLockedWithRecoveryAutoWipeUnchanged) {
  CreateAuthenticator();
  SetAutoWipePolicy(/*managed=*/true);
  ExpectPasswordAuthentication(/*with_recovery=*/true,
                               BuildAuthenticateFactorLockedReply());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_auth_failure_future().Get().reason(),
            AuthFailure::COULD_NOT_MOUNT_CRYPTOHOME);
}

// The attempt that triggers the lockout proves a password mismatch, so it is
// routed even with the AutoWipe policy (the wipe is what the admin wants).
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginLockTriggeredWithRecoveryAutoWipe) {
  CreateAuthenticator();
  SetAutoWipePolicy(/*managed=*/true);
  ExpectPasswordAuthentication(/*with_recovery=*/true,
                               BuildAuthenticateFactorLockTriggeredReply());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_password_change_detected_future().Get().GetAccountId(),
            kAccountId);
  EXPECT_FALSE(on_auth_failure_future().IsReady());
}

// The AutoWipe policy doesn't apply to consumer users.
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginLockedWithRecoveryAutoWipeConsumer) {
  CreateAuthenticator();
  SetAutoWipePolicy(/*managed=*/false);
  ExpectPasswordAuthentication(/*with_recovery=*/true,
                               BuildAuthenticateFactorLockedReply());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_password_change_detected_future().Get().GetAccountId(),
            kAccountId);
  EXPECT_FALSE(on_auth_failure_future().IsReady());
}

// Managed users without the AutoWipe policy are routed as usual.
TEST_F(AuthSessionAuthenticatorRecoveryRoutingTest,
       CompleteLoginLockedWithRecoveryManagedWithoutAutoWipe) {
  CreateAuthenticator();
  user_manager::KnownUser(&local_state())
      .SetIsEnterpriseManaged(kAccountId, true);
  ExpectPasswordAuthentication(/*with_recovery=*/true,
                               BuildAuthenticateFactorLockedReply());

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreatePasswordUserContext());

  EXPECT_EQ(on_password_change_detected_future().Get().GetAccountId(),
            kAccountId);
  EXPECT_FALSE(on_auth_failure_future().IsReady());
}

// With the feature disabled, a locked out password keeps today's behavior even
// with a recovery factor.
TEST_F(AuthSessionAuthenticatorTest, RecoveryRoutingIgnoredWhenFeatureOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kPasswordLockoutRecoveryRouting);
  CreateAuthenticator();
  auto user_context = std::make_unique<UserContext>(
      user_manager::UserType::kRegular, kAccountId);
  user_context->SetKey(Key(kPassword));
  EXPECT_CALL(userdataauth(),
              StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
      .WillOnce(ReplyWith(BuildStartReply(
          kFirstAuthSessionId, /*user_exists=*/true,
          /*factors=*/
          {PasswordFactor(kCryptohomeGaiaKeyLabel), RecoveryFactor()})));
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorLockTriggeredReply()));
  EXPECT_CALL(userdataauth(), ListAuthFactors(_, _)).Times(0);

  authenticator().CompleteLogin(/*ephemeral=*/false, std::move(user_context));

  EXPECT_EQ(on_auth_failure_future().Get().reason(),
            AuthFailure::COULD_NOT_MOUNT_CRYPTOHOME);
}

// Tests for skipping cryptohome password authentication in `CompleteLogin()`
// when an existing user completes online sign-in without a password.
class AuthSessionAuthenticatorEmptyPasswordTest
    : public AuthSessionAuthenticatorTest {
 protected:
  std::unique_ptr<UserContext> CreateEmptyPasswordUserContext() {
    auto user_context = std::make_unique<UserContext>(
        user_manager::UserType::kRegular, kAccountId);
    user_context->SetKey(Key(""));
    return user_context;
  }

  void ExpectStartSessionWithOnlinePassword() {
    EXPECT_CALL(
        userdataauth(),
        StartAuthSession(WithPersistentAccountId(AUTH_INTENT_DECRYPT), _))
        .WillOnce(ReplyWith(BuildStartReply(
            kFirstAuthSessionId, /*user_exists=*/true,
            /*factors=*/{PasswordFactor(kCryptohomeGaiaKeyLabel)})));
  }
};

// When an existing user with an online password factor completes online
// sign-in with an empty password (e.g. passwordless Gaia login), skip
// `AuthenticateAuthFactor` so no PinWeaver attempt is burned, and route to
// alternative authentication preserving existing mismatch-flow behavior.
TEST_F(AuthSessionAuthenticatorEmptyPasswordTest,
       SkipsAuthAndNotifiesOnlinePasswordUnusable) {
  CreateAuthenticator();
  ExpectStartSessionWithOnlinePassword();
  EXPECT_CALL(userdataauth(), AuthenticateAuthFactor(_, _)).Times(0);
  EXPECT_CALL(userdataauth(), PreparePersistentVault(_, _)).Times(0);
  EXPECT_CALL(userdataauth(), ListAuthFactors(_, _)).Times(0);

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreateEmptyPasswordUserContext());

  const auto [got_user_context, online_password_mismatch] =
      on_online_password_unusable_future().Take();
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
  EXPECT_TRUE(online_password_mismatch);
  EXPECT_FALSE(on_auth_failure_future().IsReady());
  EXPECT_FALSE(on_auth_success_future().IsReady());
}

// With the AutoWipe policy on a managed user, an empty password does not prove
// a password mismatch, so fail instead of routing to the flow that would wipe
// the cryptohome.
TEST_F(AuthSessionAuthenticatorEmptyPasswordTest,
       AutoWipeManagedUserFailsWithoutAuth) {
  CreateAuthenticator();
  SetAutoWipePolicy(/*managed=*/true);
  ExpectStartSessionWithOnlinePassword();
  EXPECT_CALL(userdataauth(), AuthenticateAuthFactor(_, _)).Times(0);
  EXPECT_CALL(userdataauth(), PreparePersistentVault(_, _)).Times(0);
  EXPECT_CALL(userdataauth(), ListAuthFactors(_, _)).Times(0);

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreateEmptyPasswordUserContext());

  EXPECT_EQ(on_auth_failure_future().Get().reason(),
            AuthFailure::COULD_NOT_MOUNT_CRYPTOHOME);
  EXPECT_FALSE(on_online_password_unusable_future().IsReady());
}

// The AutoWipe policy does not apply to consumer users.
TEST_F(AuthSessionAuthenticatorEmptyPasswordTest,
       AutoWipeConsumerRoutesToAlternativeAuth) {
  CreateAuthenticator();
  SetAutoWipePolicy(/*managed=*/false);
  ExpectStartSessionWithOnlinePassword();
  EXPECT_CALL(userdataauth(), AuthenticateAuthFactor(_, _)).Times(0);

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreateEmptyPasswordUserContext());

  const auto [got_user_context, online_password_mismatch] =
      on_online_password_unusable_future().Take();
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_TRUE(online_password_mismatch);
}

// Legacy tests using `--allow-empty-passwords-in-tests` continue to
// authenticate with an empty password.
TEST_F(AuthSessionAuthenticatorEmptyPasswordTest,
       AllowedInTestsSwitchStillAuthenticates) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kTemporaryAllowEmptyPasswordsInTests);
  CreateAuthenticator();
  ExpectStartSessionWithOnlinePassword();
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorSuccessReply()));
  EXPECT_CALL(userdataauth(),
              PreparePersistentVault(WithFirstAuthSessionId(), _))
      .WillOnce(ReplyWith(PreparePersistentVaultReply()));
  EXPECT_CALL(userdataauth(), ListAuthFactors(WithAccountId(), _))
      .WillOnce(ReplyWith(ListAuthFactorsReply()));

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreateEmptyPasswordUserContext());

  const UserContext got_user_context = on_auth_success_future().Get();
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_EQ(got_user_context.GetAuthSessionId(), kFirstAuthSessionId);
}

// With the kill-switch disabled, legacy behavior is preserved: cryptohome
// authentication is attempted with the empty password and fails as a password
// mismatch.
TEST_F(AuthSessionAuthenticatorEmptyPasswordTest,
       KillSwitchDisabledAttemptsAuth) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAuthSessionSkipEmptyOnlinePasswordAuth);
  CreateAuthenticator();
  ExpectStartSessionWithOnlinePassword();
  EXPECT_CALL(userdataauth(),
              AuthenticateAuthFactor(
                  AllOf(WithFirstAuthSessionId(),
                        WithPasswordFactorAuth(kCryptohomeGaiaKeyLabel)),
                  _))
      .WillOnce(ReplyWith(BuildAuthenticateFactorFailureReply()));
  EXPECT_CALL(userdataauth(), ListAuthFactors(_, _)).Times(0);

  authenticator().CompleteLogin(/*ephemeral=*/false,
                                CreateEmptyPasswordUserContext());

  const auto [got_user_context, online_password_mismatch] =
      on_online_password_unusable_future().Take();
  EXPECT_EQ(got_user_context.GetAccountId(), kAccountId);
  EXPECT_TRUE(online_password_mismatch);
}

}  // namespace ash
