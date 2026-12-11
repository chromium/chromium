// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/login/session/session_termination_manager.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/time/time.h"
#include "chromeos/ash/components/dbus/cryptohome/UserDataAuth.pb.h"
#include "chromeos/ash/components/dbus/session_manager/session_manager_client.h"
#include "chromeos/ash/components/dbus/userdataauth/cryptohome_misc_client.h"
#include "chromeos/dbus/power/power_manager_client.h"
#include "third_party/cros_system_api/dbus/service_constants.h"

namespace ash {

namespace {

constexpr char kLockedToSingleUserRebootDescription[] =
    "Reboot forced by policy";
constexpr char kRemoteCommandSignoutRebootDescription[] =
    "Reboot remote command (sign out)";
bool g_send_stop_request_to_session_manager = false;

SessionTerminationManager* g_instance = nullptr;

}  // namespace

SessionTerminationManager::SessionTerminationManager() {
  DCHECK(!g_instance);
  g_instance = this;
}

SessionTerminationManager::~SessionTerminationManager() {
  g_instance = nullptr;
}

// static
SessionTerminationManager* SessionTerminationManager::Get() {
  return g_instance;
}

void SessionTerminationManager::AddObserver(
    SessionTerminationManager::Observer* observer) {
  observers_.AddObserver(observer);
}

void SessionTerminationManager::RemoveObserver(
    SessionTerminationManager::Observer* observer) {
  observers_.RemoveObserver(observer);
}

void SessionTerminationManager::StopSession(
    login_manager::SessionStopReason reason) {
  if (remote_powerwash_deferral_timer_.IsRunning()) {
    LOG(WARNING) << "Deferring StopSession (reason=" << static_cast<int>(reason)
                 << ") while remote powerwash is pending.";
    if (!deferred_stop_session_reason_.has_value()) {
      deferred_stop_session_reason_ = reason;
    }
    return;
  }

  is_session_stopping_ = true;

  for (auto& observer : observers_) {
    observer.OnSessionWillBeTerminated();
  }

  if (is_locked_to_single_user_) {
    // If the device is locked to single user, it must reboot on sign out.
    Reboot(power_manager::REQUEST_RESTART_OTHER,
           kLockedToSingleUserRebootDescription);
  } else if (should_reboot_on_signout_) {
    if (before_reboot_callback_) {
      std::move(before_reboot_callback_).Run();
    }
    Reboot(power_manager::REQUEST_RESTART_REMOTE_ACTION_REBOOT,
           kRemoteCommandSignoutRebootDescription);
  } else {
    SessionManagerClient::Get()->StopSession(reason);
  }
}

void SessionTerminationManager::RebootIfNecessary() {
  CryptohomeMiscClient::Get()->WaitForServiceToBeAvailable(
      base::BindOnce(&SessionTerminationManager::DidWaitForServiceToBeAvailable,
                     weak_factory_.GetWeakPtr()));
}

void SessionTerminationManager::Reboot(
    power_manager::RequestRestartReason reason,
    const std::string& description) {
  if (remote_powerwash_deferral_timer_.IsRunning()) {
    LOG(WARNING) << "Deferring Reboot (reason=" << static_cast<int>(reason)
                 << ") while remote powerwash is pending.";
    if (!deferred_reboot_.has_value()) {
      deferred_reboot_ = DeferredReboot{reason, description};
    }
    return;
  }

  is_session_stopping_ = true;
  chromeos::PowerManagerClient::Get()->RequestRestart(reason, description);
}

void SessionTerminationManager::SetDeviceLockedToSingleUser() {
  is_locked_to_single_user_ = true;
}

void SessionTerminationManager::SetDeviceRebootOnSignoutForRemoteCommand(
    base::OnceClosure before_reboot_callback) {
  should_reboot_on_signout_ = true;
  before_reboot_callback_ = std::move(before_reboot_callback);
}

void SessionTerminationManager::SetDevicePowerwashPendingForRemoteCommand(
    base::TimeDelta timeout) {
  remote_powerwash_deferral_timer_.Start(
      FROM_HERE, timeout, this,
      &SessionTerminationManager::OnRemotePowerwashDeferralTimeout);
}

bool SessionTerminationManager::IsSessionStopping() const {
  return is_session_stopping_;
}

bool SessionTerminationManager::IsLockedToSingleUser() {
  return is_locked_to_single_user_;
}

base::OnceClosure
SessionTerminationManager::GetClosureNotifyingAppTerminating() {
  return base::BindOnce(&SessionTerminationManager::OnAppTerminating,
                        weak_factory_.GetWeakPtr());
}

bool SessionTerminationManager::IsAppTerminating() const {
  return is_app_terminating_;
}

// static
bool SessionTerminationManager::IsSendingStopRequestToSessionManager() {
  return g_send_stop_request_to_session_manager;
}

// static
void SessionTerminationManager::SetSendStopRequestToSessionManager(
    bool should_send_request) {
  g_send_stop_request_to_session_manager = should_send_request;
}

void SessionTerminationManager::DidWaitForServiceToBeAvailable(
    bool service_is_available) {
  if (!service_is_available) {
    LOG(ERROR) << "WaitForServiceToBeAvailable failed.";
    return;
  }
  CryptohomeMiscClient::Get()->GetLoginStatus(
      user_data_auth::GetLoginStatusRequest(),
      base::BindOnce(&SessionTerminationManager::RebootIfNecessaryProcessReply,
                     weak_factory_.GetWeakPtr()));
}

void SessionTerminationManager::ProcessCryptohomeLoginStatusReply(
    const std::optional<user_data_auth::GetLoginStatusReply>& reply) {
  if (!reply.has_value() ||
      reply->error() !=
          user_data_auth::CryptohomeErrorCode::CRYPTOHOME_ERROR_NOT_SET) {
    LOG(ERROR) << "Login status request failed, error: "
               << (reply.has_value() ? reply->error() : 0);
    return;
  }
  if (reply->is_locked_to_single_user()) {
    is_locked_to_single_user_ = true;
  }
}

void SessionTerminationManager::RebootIfNecessaryProcessReply(
    std::optional<user_data_auth::GetLoginStatusReply> reply) {
  ProcessCryptohomeLoginStatusReply(reply);
  if (is_locked_to_single_user_) {
    Reboot(power_manager::REQUEST_RESTART_OTHER,
           kLockedToSingleUserRebootDescription);
  }
}

void SessionTerminationManager::OnAppTerminating() {
  is_app_terminating_ = true;
  observers_.Notify(&Observer::OnAppTerminating);
}

void SessionTerminationManager::OnRemotePowerwashDeferralTimeout() {
  if (deferred_reboot_.has_value()) {
    LOG(WARNING) << "Remote powerwash did not reboot within deferral timeout; "
                    "resuming deferred Reboot.";
    DeferredReboot reboot = std::move(*deferred_reboot_);
    deferred_reboot_.reset();
    deferred_stop_session_reason_.reset();
    Reboot(reboot.reason, reboot.description);
    return;
  }
  if (!deferred_stop_session_reason_.has_value()) {
    return;
  }
  LOG(WARNING) << "Remote powerwash did not reboot within deferral timeout; "
                  "resuming deferred StopSession.";
  const login_manager::SessionStopReason reason =
      *deferred_stop_session_reason_;
  deferred_stop_session_reason_.reset();
  StopSession(reason);
}

}  // namespace ash
