// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_LOGIN_DEVICE_DISABLING_ENFORCER_H_
#define CHROME_BROWSER_ASH_LOGIN_DEVICE_DISABLING_ENFORCER_H_

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ash/system/device_disabling_manager.h"

namespace session_manager {
class SessionManager;
}  // namespace session_manager

namespace ash {

// Enforces device-disabled state observed from
// `system::DeviceDisablingManager`:
// - When the device is or becomes disabled while a session or sign-in is in
//   progress, signs out so Chrome restarts on the login screen and shows the
//   device disabled screen.
// - When the device is or becomes disabled on the login screen, shows the
//   device disabled screen.
// - When the device is re-enabled, restarts Chrome via sign-out to resume
//   regular login screen flows from a well-defined state.
class DeviceDisablingEnforcer
    : public system::DeviceDisablingManager::Observer {
 public:
  // `session_manager` and `device_disabling_manager` must be non-null and must
  // outlive `this`. Call `Start()` to begin observing
  // `device_disabling_manager` and enforce its current state.
  DeviceDisablingEnforcer(
      session_manager::SessionManager* session_manager,
      system::DeviceDisablingManager* device_disabling_manager);

  DeviceDisablingEnforcer(const DeviceDisablingEnforcer&) = delete;
  DeviceDisablingEnforcer& operator=(const DeviceDisablingEnforcer&) = delete;

  ~DeviceDisablingEnforcer() override;

  // Starts observing `device_disabling_manager_` and enforces immediately if
  // the device is already disabled during normal operation. Must be called at
  // most once.
  void Start();

 private:
  // system::DeviceDisablingManager::Observer:
  void OnDeviceDisabledDuringNormalOperationChanged(
      bool device_disabled) override;

  void EnforceDeviceDisabled();

  const raw_ref<session_manager::SessionManager> session_manager_;
  const raw_ref<system::DeviceDisablingManager> device_disabling_manager_;
  base::ScopedObservation<system::DeviceDisablingManager,
                          system::DeviceDisablingManager::Observer>
      device_disabling_manager_observation_{this};
};

}  // namespace ash

#endif  // CHROME_BROWSER_ASH_LOGIN_DEVICE_DISABLING_ENFORCER_H_
