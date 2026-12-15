// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_SYSTEM_DEVICE_DISABLED_STATE_TRACKER_H_
#define CHROME_BROWSER_ASH_SYSTEM_DEVICE_DISABLED_STATE_TRACKER_H_

#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_controller.h"

class PrefService;

namespace ash {

class CrosSettings;

namespace system {

// If an enrolled device is lost or stolen, it can be remotely disabled by its
// owner. The disabling is triggered in two different ways, depending on the
// state the device is in:
// - If the device has been wiped, it will perform a hash dance during OOBE to
//   find out whether any persistent state has been stored for it on the server.
//   If so, persistent state is retrieved as a |DeviceStateRetrievalResponse|
//   protobuf, parsed and written to the |ash::prefs::kServerBackedDeviceState|
//   local state pref. At the appropriate place in the OOBE flow, the
//   |WizardController| will call CheckWhetherDeviceDisabledDuringOOBE() to find
//   out whether the device is disabled, causing it to either show or skip the
//   device disabled screen.
// - If the device has not been wiped, the disabled state is retrieved with
//   every device policy fetch as part of the |PolicyData| protobuf, parsed and
//   written to the |chromeos::kDeviceDisabled| cros setting. This class
//   monitors the cros setting and the device restriction schedule, tracks
//   whether the device is currently disabled along with the disabled message
//   and location tracking state, and notifies observers when any of these
//   change. Enforcement actions (such as signing out an active session or
//   showing the device disabled screen) are done by `DeviceDisablingEnforcer`.
class DeviceDisabledStateTracker
    : public policy::DeviceRestrictionScheduleController::Observer {
 public:
  using DeviceDisabledCheckCallback = base::OnceCallback<void(bool)>;

  class Observer : public base::CheckedObserver {
   public:
    Observer& operator=(const Observer&) = delete;

    ~Observer() override;

    // Called when `device_disabled_during_normal_operation()` changes (after
    // updating the cached domain, message, and location tracking state when
    // becoming true). Not called by `CheckWhetherDeviceDisabledDuringOOBE()`.
    virtual void OnDeviceDisabledDuringNormalOperationChanged(
        bool device_disabled) {}

    virtual void OnDisabledMessageChanged(const std::string& disabled_message) {
    }

    virtual void OnLocationTrackingEnabledChanged(
        bool location_tracking_enabled) {}
  };

  // `local_state`, `device_restriction_schedule_controller`, and
  // `cros_settings` must be non-null and must outlive `this`.
  DeviceDisabledStateTracker(const PrefService* local_state,
                             policy::DeviceRestrictionScheduleController*
                                 device_restriction_schedule_controller,
                             CrosSettings* cros_settings);

  DeviceDisabledStateTracker(const DeviceDisabledStateTracker&) = delete;
  DeviceDisabledStateTracker& operator=(const DeviceDisabledStateTracker&) =
      delete;

  ~DeviceDisabledStateTracker() override;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Returns whether the device is currently disabled during normal operation.
  bool device_disabled_during_normal_operation() const {
    return device_disabled_during_normal_operation_;
  }

  // Returns the cached domain that owns the device. The domain is only
  // guaranteed to be up to date while the device is disabled (i.e.,
  // `device_disabled_during_normal_operation()` is true or
  // `CheckWhetherDeviceDisabledDuringOOBE()` reported disabled).
  const std::string& enrollment_domain() const { return enrollment_domain_; }

  // Returns the cached disabled message. The message is only guaranteed to be
  // up to date while the device is disabled (i.e.,
  // `device_disabled_during_normal_operation()` is true or
  // `CheckWhetherDeviceDisabledDuringOOBE()` reported disabled).
  const std::string& disabled_message() const { return disabled_message_; }

  // Returns whether location tracking is enabled for the disabled device. The
  // value is only guaranteed to be up to date while the device is disabled
  // (i.e., `device_disabled_during_normal_operation()` is true or
  // `CheckWhetherDeviceDisabledDuringOOBE()` reported disabled).
  bool location_tracking_enabled() const { return location_tracking_enabled_; }

  // Performs a check whether the device is disabled during OOBE. |callback|
  // will be invoked with the result of the check.
  void CheckWhetherDeviceDisabledDuringOOBE(
      DeviceDisabledCheckCallback callback);

  // Returns true if trusted cros settings say the device is disabled and the
  // device disabled setting should be honored.
  static bool IsDeviceDisabledDuringNormalOperation();

  // Whenever trusted cros settings indicate that the device is disabled, this
  // method should be used to check whether the device disabling is to be
  // honored. If this method returns false, the device should not be disabled.
  static bool HonorDeviceDisablingDuringNormalOperation();

 private:
  // Cache the disabled message and inform observers if it changed.
  void CacheDisabledMessageAndNotify(const std::string& disabled_message);

  // Cache the location tracking enabled state and inform observers if it
  // changed.
  void CacheLocationTrackingEnabledAndNotify(bool location_tracking_enabled);

  // DeviceRestrictionScheduleController::Observer:
  void OnRestrictionScheduleStateChanged(bool enabled) override;

  void Update();

  const raw_ref<const PrefService> local_state_;
  const raw_ref<policy::DeviceRestrictionScheduleController>
      device_restriction_schedule_controller_;
  const raw_ref<CrosSettings> cros_settings_;

  base::ObserverList<Observer> observers_;

  base::ScopedObservation<policy::DeviceRestrictionScheduleController,
                          policy::DeviceRestrictionScheduleController::Observer>
      restriction_schedule_observation_{this};
  base::CallbackListSubscription device_disabled_subscription_;
  base::CallbackListSubscription disabled_message_subscription_;
  base::CallbackListSubscription location_tracking_enabled_subscription_;

  // Indicates whether the device was disabled when the cros settings were last
  // read.
  bool device_disabled_during_normal_operation_ = false;

  // A cached copy of the domain that owns the device.
  std::string enrollment_domain_;

  // A cached copy of the message to show on the device disabled screen.
  std::string disabled_message_;

  // A cached copy of whether location tracking is enabled.
  bool location_tracking_enabled_ = false;

  base::WeakPtrFactory<DeviceDisabledStateTracker> weak_factory_{this};
};

}  // namespace system
}  // namespace ash

#endif  // CHROME_BROWSER_ASH_SYSTEM_DEVICE_DISABLED_STATE_TRACKER_H_
