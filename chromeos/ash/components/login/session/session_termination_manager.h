// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_LOGIN_SESSION_SESSION_TERMINATION_MANAGER_H_
#define CHROMEOS_ASH_COMPONENTS_LOGIN_SESSION_SESSION_TERMINATION_MANAGER_H_

#include <optional>
#include <string>

#include "base/component_export.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chromeos/dbus/power/power_manager_client.h"
#include "third_party/cros_system_api/dbus/login_manager/dbus-constants.h"

namespace user_data_auth {
class GetLoginStatusReply;
}  // namespace user_data_auth

namespace ash {

// SessionTerminationManager is used to handle the session termination.
class COMPONENT_EXPORT(CHROMEOS_ASH_COMPONENTS_LOGIN_SESSION)
    SessionTerminationManager {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Occurs when the session will be terminated.
    virtual void OnSessionWillBeTerminated() {}

    // Bridged to browser_shutdown::NotifyAppTerminating().
    // For historical reasons, the callback here is "slightly" different from
    // the one above.
    // TODO(crbug.com/479113713): Consider to migrate into
    // OnSessionWillBeTerminated().
    virtual void OnAppTerminating() {}
  };

  SessionTerminationManager();

  SessionTerminationManager(const SessionTerminationManager&) = delete;
  SessionTerminationManager& operator=(const SessionTerminationManager&) =
      delete;

  ~SessionTerminationManager();

  static SessionTerminationManager* Get();

  // To be called instead of SessionManagerClient::StopSession.
  void StopSession(login_manager::SessionStopReason reason);

  // To be called on login screen if the policy is set.
  void RebootIfNecessary();

  // Relaunches the entire OS, instead of just relaunching the browser.
  void Reboot(power_manager::RequestRestartReason reason,
              const std::string& description);

  // To be called when the device gets locked to single user.
  void SetDeviceLockedToSingleUser();

  // To be called when the device has to be rebooted on the session end.
  void SetDeviceRebootOnSignoutForRemoteCommand(
      base::OnceClosure before_reboot_callback);

  // Defers StopSession() and Reboot() calls for up to `timeout` while a
  // DEVICE_REMOTE_POWERWASH command is waiting for its server ACK and reboot.
  // If `timeout` elapses without the device rebooting, the deferred Reboot() or
  // StopSession() call (if any) is resumed.
  void SetDevicePowerwashPendingForRemoteCommand(base::TimeDelta timeout);

  // Returns whether StopSession() or Reboot() has already dispatched a session
  // stop or reboot request.
  bool IsSessionStopping() const;

  // Returns whether the device is locked to single user.
  bool IsLockedToSingleUser();

  void AddObserver(Observer* observer);

  void RemoveObserver(Observer* observer);

  // Returns a callback notifying Observer::OnAppTerminating.
  // This should be used only for bridging with Chrome app termination
  // callback.
  base::OnceClosure GetClosureNotifyingAppTerminating();

  // Returns whether app termination has started (i.e. OnAppTerminating() has
  // been called).
  bool IsAppTerminating() const;

  // Returns true if we sent or are planning to send a stop session request to
  // session manager.
  static bool IsSendingStopRequestToSessionManager();

  // Sets the flag to send a stop request to session manager instead of
  // shutting down/restarting Chrome in place.
  static void SetSendStopRequestToSessionManager(
      bool should_send_request = true);

 private:
  struct DeferredReboot {
    power_manager::RequestRestartReason reason;
    std::string description;
  };

  void DidWaitForServiceToBeAvailable(bool service_is_available);
  void ProcessCryptohomeLoginStatusReply(
      const std::optional<user_data_auth::GetLoginStatusReply>& reply);
  void RebootIfNecessaryProcessReply(
      std::optional<user_data_auth::GetLoginStatusReply> reply);
  void OnAppTerminating();
  void OnRemotePowerwashDeferralTimeout();

  base::ObserverList<Observer> observers_;
  bool is_locked_to_single_user_ = false;
  bool should_reboot_on_signout_ = false;
  bool is_app_terminating_ = false;
  bool is_session_stopping_ = false;
  base::OneShotTimer remote_powerwash_deferral_timer_;
  std::optional<login_manager::SessionStopReason> deferred_stop_session_reason_;
  std::optional<DeferredReboot> deferred_reboot_;
  base::OnceClosure before_reboot_callback_;
  base::WeakPtrFactory<SessionTerminationManager> weak_factory_{this};
};

}  // namespace ash

#endif  // CHROMEOS_ASH_COMPONENTS_LOGIN_SESSION_SESSION_TERMINATION_MANAGER_H_
