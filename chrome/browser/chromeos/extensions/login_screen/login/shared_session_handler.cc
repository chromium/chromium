// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chromeos/extensions/login_screen/login/shared_session_handler.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "chrome/browser/ash/login/existing_user_controller.h"
#include "chrome/browser/chromeos/extensions/login_screen/login/cleanup/cleanup_manager_ash.h"
#include "chrome/browser/chromeos/extensions/login_screen/login/errors.h"
#include "chrome/browser/chromeos/extensions/login_screen/login/login_api_lock_handler.h"
#include "chrome/browser/ui/ash/session/session_controller_client_impl.h"
#include "chromeos/ash/components/login/auth/public/user_context.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/session_manager_types.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "crypto/kdf.h"
#include "crypto/random.h"
#include "crypto/secure_util.h"
#include "crypto/subtle_passkey.h"

namespace chromeos {

crypto::SubtlePassKey MakeCryptoPassKeyForSharedSessionHandler() {
  return {};
}

namespace {

constexpr size_t kSessionSecretLength = 64;
constexpr size_t kUserSaltLength = 16;
constexpr size_t kHashKeyLength = 32;

const user_manager::User* GetManagedGuestSessionUser() {
  user_manager::UserManager* user_manager = user_manager::UserManager::Get();
  for (const user_manager::User* user : user_manager->GetPersistedUsers()) {
    if (!user || user->GetType() != user_manager::UserType::kPublicAccount) {
      continue;
    }

    return user;
  }
  return nullptr;
}

bool IsDeviceRestrictedManagedGuestSessionEnabled() {
  bool device_restricted_managed_guest_session_enabled = false;
  return ash::CrosSettings::Get()->GetBoolean(
             ash::kDeviceRestrictedManagedGuestSessionEnabled,
             &device_restricted_managed_guest_session_enabled) &&
         device_restricted_managed_guest_session_enabled;
}

}  // namespace

// static
SharedSessionHandler* SharedSessionHandler::Get() {
  static base::NoDestructor<SharedSessionHandler> instance;
  return instance.get();
}

SharedSessionHandler::SharedSessionHandler() = default;

SharedSessionHandler::~SharedSessionHandler() = default;

std::optional<std::string>
SharedSessionHandler::LaunchSharedManagedGuestSession(
    const std::string& password) {
  if (!IsDeviceRestrictedManagedGuestSessionEnabled()) {
    return extensions::login_api_errors::
        kDeviceRestrictedManagedGuestSessionNotEnabled;
  }

  if (session_manager::SessionManager::Get()->session_state() !=
      session_manager::SessionState::LOGIN_PRIMARY) {
    return extensions::login_api_errors::kLoginScreenIsNotActive;
  }

  CHECK(session_secret_.empty());
  CHECK(user_secret_hash_.empty());
  CHECK(user_secret_salt_.empty());

  auto* existing_user_controller =
      ash::ExistingUserController::current_controller();
  if (existing_user_controller->IsSigninInProgress())
    return extensions::login_api_errors::kAnotherLoginAttemptInProgress;

  const user_manager::User* user = GetManagedGuestSessionUser();
  if (user == nullptr)
    return extensions::login_api_errors::kNoManagedGuestSessionAccounts;

  CreateAndSetUserSecretHashAndSalt(password);

  session_secret_ = GenerateRandomString(kSessionSecretLength);

  ash::UserContext context(user_manager::UserType::kPublicAccount,
                           user->GetAccountId());
  context.SetKey(ash::Key(session_secret_));
  context.SetCanLockManagedGuestSession(true);
  existing_user_controller->Login(context, ash::SigninSpecifics());

  return std::nullopt;
}

void SharedSessionHandler::EnterSharedSession(
    const std::string& password,
    CallbackWithOptionalError callback) {
  if (!IsDeviceRestrictedManagedGuestSessionEnabled()) {
    std::move(callback).Run(extensions::login_api_errors::
                                kDeviceRestrictedManagedGuestSessionNotEnabled);
    return;
  }

  if (session_manager::SessionManager::Get()->session_state() !=
      session_manager::SessionState::LOCKED) {
    std::move(callback).Run(extensions::login_api_errors::kSessionIsNotLocked);
    return;
  }

  if (session_secret_.empty()) {
    std::move(callback).Run(extensions::login_api_errors::kNoSharedMGSFound);
    return;
  }

  if (!user_secret_hash_.empty()) {
    std::move(callback).Run(
        extensions::login_api_errors::kSharedSessionAlreadyLaunched);
    return;
  }

  CHECK(user_secret_salt_.empty());

  if (IsCleanupOrLockPending()) {
    std::move(callback).Run(extensions::login_api_errors::kCleanupInProgress);
    return;
  }

  if (LoginApiLockHandler::Get()->IsUnlockInProgress()) {
    std::move(callback).Run(
        extensions::login_api_errors::kAnotherUnlockAttemptInProgress);
    return;
  }

  CreateAndSetUserSecretHashAndSalt(password);

  UnlockWithSessionSecret(
      base::BindOnce(&SharedSessionHandler::OnAuthenticateDone,
                     base::Unretained(this), std::move(callback)));
}

void SharedSessionHandler::UnlockSharedSession(
    const std::string& password,
    CallbackWithOptionalError callback) {
  if (session_manager::SessionManager::Get()->session_state() !=
      session_manager::SessionState::LOCKED) {
    std::move(callback).Run(extensions::login_api_errors::kSessionIsNotLocked);
    return;
  }

  if (session_secret_.empty()) {
    std::move(callback).Run(extensions::login_api_errors::kNoSharedMGSFound);
    return;
  }

  if (IsCleanupOrLockPending()) {
    std::move(callback).Run(extensions::login_api_errors::kCleanupInProgress);
    return;
  }

  if (user_secret_hash_.empty()) {
    std::move(callback).Run(
        extensions::login_api_errors::kSharedSessionIsNotActive);
    return;
  }

  CHECK(!user_secret_salt_.empty());

  if (LoginApiLockHandler::Get()->IsUnlockInProgress()) {
    std::move(callback).Run(
        extensions::login_api_errors::kAnotherUnlockAttemptInProgress);
    return;
  }

  std::string scrypt_result = GetHashFromScrypt(password, user_secret_salt_);

  if (!crypto::SecureMemEqual(base::as_byte_span(scrypt_result),
                              base::as_byte_span(user_secret_hash_))) {
    std::move(callback).Run(
        extensions::login_api_errors::kAuthenticationFailed);
    return;
  }

  UnlockWithSessionSecret(
      base::BindOnce(&SharedSessionHandler::OnAuthenticateDone,
                     base::Unretained(this), std::move(callback)));
}

void SharedSessionHandler::EndSharedSession(
    CallbackWithOptionalError callback) {
  if (session_secret_.empty()) {
    std::move(callback).Run(extensions::login_api_errors::kNoSharedMGSFound);
    return;
  }

  if (IsCleanupOrLockPending()) {
    std::move(callback).Run(extensions::login_api_errors::kCleanupInProgress);
    return;
  }

  if (user_secret_hash_.empty()) {
    std::move(callback).Run(
        extensions::login_api_errors::kSharedSessionIsNotActive);
    return;
  }

  session_manager::SessionManager* session_manager =
      session_manager::SessionManager::Get();
  session_manager::SessionState session_state =
      session_manager->session_state();
  CHECK(session_state == session_manager::SessionState::LOCKED ||
            session_state == session_manager::SessionState::ACTIVE,
        base::NotFatalUntil::M161);

  if (session_state == session_manager::SessionState::LOCKED) {
    user_secret_hash_.clear();
    user_secret_salt_.clear();
    StartCleanup(std::move(callback));
    return;
  }

  if (!LoginApiLockHandler::Get()->CanLockScreen()) {
    std::move(callback).Run(extensions::login_api_errors::kNoLockableSession);
    return;
  }

  user_secret_hash_.clear();
  user_secret_salt_.clear();
  pending_end_session_callback_ = std::move(callback);
  session_manager_observation_.Observe(session_manager);
  LoginApiLockHandler::Get()->RequestLockScreen();
}

void SharedSessionHandler::OnSessionStateChanged() {
  if (session_manager::SessionManager::Get()->session_state() !=
      session_manager::SessionState::LOCKED) {
    return;
  }

  session_manager_observation_.Reset();
  CallbackWithOptionalError callback = std::move(pending_end_session_callback_);
  StartCleanup(std::move(callback));
}

const std::string& SharedSessionHandler::GetSessionSecretForTesting() const {
  return session_secret_;
}

const std::string& SharedSessionHandler::GetUserSecretHashForTesting() const {
  return user_secret_hash_;
}

const std::string& SharedSessionHandler::GetUserSecretSaltForTesting() const {
  return user_secret_salt_;
}

void SharedSessionHandler::ResetStateForTesting() {
  session_secret_.clear();
  user_secret_hash_.clear();
  user_secret_salt_.clear();
  pending_end_session_callback_.Reset();
  session_manager_observation_.Reset();
}

bool SharedSessionHandler::IsCleanupOrLockPending() const {
  return !pending_end_session_callback_.is_null() ||
         CleanupManagerAsh::Get()->is_cleanup_in_progress();
}

void SharedSessionHandler::StartCleanup(CallbackWithOptionalError callback) {
  CHECK(callback);
  CleanupManagerAsh::Get()->Cleanup(
      base::BindOnce(&SharedSessionHandler::OnCleanupDone,
                     base::Unretained(this), std::move(callback)));
}

std::string SharedSessionHandler::GetHashFromScrypt(const std::string& password,
                                                    const std::string& salt) {
  constexpr crypto::kdf::ScryptParams kScryptParams = {
      .cost = 1 << 12,
      .block_size = 8,
      .parallelization = 1,
      .max_memory_bytes = 1024 * 1024 * 32,
  };
  std::array<uint8_t, kHashKeyLength> result;
  crypto::kdf::Scrypt(kScryptParams, base::as_byte_span(password),
                      base::as_byte_span(salt), result,
                      MakeCryptoPassKeyForSharedSessionHandler());
  return std::string(base::as_string_view(result));
}

void SharedSessionHandler::UnlockWithSessionSecret(
    base::OnceCallback<void(bool)> callback) {
  const user_manager::User* active_user =
      user_manager::UserManager::Get()->GetActiveUser();

  ash::UserContext user_context(user_manager::UserType::kPublicAccount,
                                active_user->GetAccountId());
  user_context.SetKey(ash::Key(session_secret_));
  LoginApiLockHandler::Get()->Authenticate(user_context, std::move(callback));
}

void SharedSessionHandler::CreateAndSetUserSecretHashAndSalt(
    const std::string& password) {
  std::string salt = GenerateRandomString(kUserSaltLength);
  std::string scrypt_result = GetHashFromScrypt(password, salt);

  user_secret_hash_ = std::move(scrypt_result);
  user_secret_salt_ = std::move(salt);
}

void SharedSessionHandler::OnAuthenticateDone(
    CallbackWithOptionalError callback,
    bool auth_success) {
  if (!auth_success) {
    std::move(callback).Run(extensions::login_api_errors::kUnlockFailure);
    return;
  }

  std::move(callback).Run(std::nullopt);
}

void SharedSessionHandler::OnCleanupDone(
    CallbackWithOptionalError callback,
    const std::optional<std::string>& errors) {
  if (errors) {
    std::move(callback).Run(*errors);
    return;
  }

  std::move(callback).Run(std::nullopt);
}

std::string SharedSessionHandler::GenerateRandomString(size_t size) {
  return base::HexEncode(crypto::RandBytesAsVector(size));
}

}  // namespace chromeos
