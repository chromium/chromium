// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/system/device_disabled_state_tracker.h"

#include <string>

#include "ash/constants/ash_switches.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "chrome/browser/ash/policy/server_backed_state/server_backed_device_state.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "chromeos/ash/components/install_attributes/install_attributes.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_controller.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "chromeos/ash/components/settings/cros_settings_provider.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"

namespace ash {
namespace system {

DeviceDisabledStateTracker::Observer::~Observer() = default;

DeviceDisabledStateTracker::DeviceDisabledStateTracker(
    const PrefService* local_state,
    policy::DeviceRestrictionScheduleController*
        device_restriction_schedule_controller,
    CrosSettings* cros_settings)
    : local_state_(CHECK_DEREF(local_state)),
      device_restriction_schedule_controller_(
          CHECK_DEREF(device_restriction_schedule_controller)),
      cros_settings_(CHECK_DEREF(cros_settings)) {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableDeviceDisabling)) {
    // If device disabling is turned off by flags, do not start monitoring cros
    // settings.
    return;
  }

  device_disabled_subscription_ = cros_settings_->AddSettingsObserver(
      kDeviceDisabled, base::BindRepeating(&DeviceDisabledStateTracker::Update,
                                           weak_factory_.GetWeakPtr()));
  disabled_message_subscription_ = cros_settings_->AddSettingsObserver(
      kDeviceDisabledMessage,
      base::BindRepeating(&DeviceDisabledStateTracker::Update,
                          weak_factory_.GetWeakPtr()));
  location_tracking_enabled_subscription_ = cros_settings_->AddSettingsObserver(
      kDeviceDisabledLocationTrackingEnabled,
      base::BindRepeating(&DeviceDisabledStateTracker::Update,
                          weak_factory_.GetWeakPtr()));

  restriction_schedule_observation_.Observe(
      &device_restriction_schedule_controller_.get());

  Update();
}

DeviceDisabledStateTracker::~DeviceDisabledStateTracker() = default;

void DeviceDisabledStateTracker::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void DeviceDisabledStateTracker::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void DeviceDisabledStateTracker::CacheDisabledMessageAndNotify(
    const std::string& disabled_message) {
  if (disabled_message == disabled_message_) {
    return;
  }

  disabled_message_ = disabled_message;
  for (auto& observer : observers_) {
    observer.OnDisabledMessageChanged(disabled_message_);
  }
}

void DeviceDisabledStateTracker::CacheLocationTrackingEnabledAndNotify(
    bool location_tracking_enabled) {
  if (location_tracking_enabled == location_tracking_enabled_) {
    return;
  }

  location_tracking_enabled_ = location_tracking_enabled;
  for (auto& observer : observers_) {
    observer.OnLocationTrackingEnabledChanged(location_tracking_enabled_);
  }
}

void DeviceDisabledStateTracker::CheckWhetherDeviceDisabledDuringOOBE(
    DeviceDisabledCheckCallback callback) {
  if (policy::GetDeviceStateMode(local_state_.get()) !=
          policy::RESTORE_MODE_DISABLED ||
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableDeviceDisabling)) {
    // Indicate that the device is not disabled if it is not marked as such in
    // local state or device disabling has been turned off by flag.
    std::move(callback).Run(false);
    return;
  }

  // The device is marked as disabled in local state (based on the device state
  // retrieved early during OOBE). Since device disabling has not been turned
  // off by flag and the device is still unowned, we honor the information in
  // local state and consider the device disabled.

  // Update the enrollment domain.
  enrollment_domain_ =
      policy::GetDeviceStateManagementDomain(local_state_.get());

  // Update the disabled message.
  CacheDisabledMessageAndNotify(
      policy::GetDeviceStateDisabledMessage(local_state_.get()));

  // Update the location tracking enabled state.
  CacheLocationTrackingEnabledAndNotify(
      policy::GetDeviceStateLocationTrackingEnabled(local_state_.get()));

  // Indicate that the device is disabled.
  std::move(callback).Run(true);
}

// static
bool DeviceDisabledStateTracker::IsDeviceDisabledDuringNormalOperation() {
  // TODO(crbug.com/404133899): Pass it from the caller.
  auto* device_restriction_schedule_controller =
      g_browser_process->platform_part()
          ->device_restriction_schedule_controller();

  if (!HonorDeviceDisablingDuringNormalOperation()) {
    return false;
  }

  if (device_restriction_schedule_controller &&
      device_restriction_schedule_controller->RestrictionScheduleEnabled()) {
    return true;
  }

  bool device_disabled = false;
  CrosSettings::Get()->GetBoolean(kDeviceDisabled, &device_disabled);
  return device_disabled;
}

// static
bool DeviceDisabledStateTracker::HonorDeviceDisablingDuringNormalOperation() {
  // Device disabling should be honored when the device is enterprise managed
  // and device disabling has not been turned off by flag.
  return ash::InstallAttributes::Get()->IsEnterpriseManaged() &&
         !base::CommandLine::ForCurrentProcess()->HasSwitch(
             switches::kDisableDeviceDisabling);
}

void DeviceDisabledStateTracker::OnRestrictionScheduleStateChanged(
    bool enabled) {
  Update();
}

void DeviceDisabledStateTracker::Update() {
  if (cros_settings_->PrepareTrustedValues(base::BindOnce(
          &DeviceDisabledStateTracker::Update, weak_factory_.GetWeakPtr())) !=
      CrosSettingsProvider::TRUSTED) {
    // If the cros settings are not trusted yet, request to be called back
    // later.
    return;
  }

  if (!IsDeviceDisabledDuringNormalOperation()) {
    // The device should not be disabled because: (a) device is not enterprise
    // managed, (b) device disabling has been turned off by flag, or (c)
    // cros settings indicates that device should not be disabled.

    if (!device_disabled_during_normal_operation_) {
      // If the device is currently not disabled, there is nothing to do.
      return;
    }

    // Re-enable the device.
    device_disabled_during_normal_operation_ = false;
    observers_.Notify(&Observer::OnDeviceDisabledDuringNormalOperationChanged,
                      /*device_disabled=*/false);
    return;
  }

  // Update the disabled message.
  std::string disabled_message;
  cros_settings_->GetString(kDeviceDisabledMessage, &disabled_message);
  CacheDisabledMessageAndNotify(disabled_message);

  // Update the location tracking enabled state.
  bool location_tracking_enabled = false;
  cros_settings_->GetBoolean(kDeviceDisabledLocationTrackingEnabled,
                             &location_tracking_enabled);
  CacheLocationTrackingEnabledAndNotify(location_tracking_enabled);

  if (device_disabled_during_normal_operation_) {
    // If the device was disabled already, updating the disabled message and
    // location tracking state is the only action required.
    return;
  }

  // Cache the enrollment domain.
  enrollment_domain_ = InstallAttributes::Get()->GetDomain();

  device_disabled_during_normal_operation_ = true;
  observers_.Notify(&Observer::OnDeviceDisabledDuringNormalOperationChanged,
                    /*device_disabled=*/true);
}

}  // namespace system
}  // namespace ash
