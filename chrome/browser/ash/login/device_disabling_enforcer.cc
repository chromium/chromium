// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/device_disabling_enforcer.h"

#include "base/check.h"
#include "base/check_deref.h"
#include "chrome/browser/ash/login/existing_user_controller.h"
#include "chrome/browser/ui/ash/login/login_display_host.h"
#include "chrome/browser/ui/webui/ash/login/device_disabled_screen_handler.h"
#include "components/session_manager/core/session_manager.h"

namespace ash {

DeviceDisablingEnforcer::DeviceDisablingEnforcer(
    session_manager::SessionManager* session_manager,
    system::DeviceDisabledStateTracker* device_disabled_state_tracker)
    : session_manager_(CHECK_DEREF(session_manager)),
      device_disabled_state_tracker_(
          CHECK_DEREF(device_disabled_state_tracker)) {}

DeviceDisablingEnforcer::~DeviceDisablingEnforcer() = default;

void DeviceDisablingEnforcer::Start() {
  CHECK(!device_disabled_state_tracker_observation_.IsObserving());
  device_disabled_state_tracker_observation_.Observe(
      &device_disabled_state_tracker_.get());
  if (device_disabled_state_tracker_
          ->device_disabled_during_normal_operation()) {
    EnforceDeviceDisabled();
  }
}

void DeviceDisablingEnforcer::OnDeviceDisabledDuringNormalOperationChanged(
    bool device_disabled) {
  if (!device_disabled) {
    // The device was disabled and has been re-enabled. Since the device
    // disabled screen abruptly interrupts regular login screen flows, restart
    // Chrome to return to a well-defined state. Use `RequestSignOut()` instead
    // of `RequestRestart()`, which does an in-place restart keeping any active
    // session and hits a CHECK if `RequestSignOut()` was already called
    // (e.g., if disabled during a session/sign-in and re-enabled before exit).
    session_manager_->RequestSignOut();
    return;
  }

  EnforceDeviceDisabled();
}

void DeviceDisablingEnforcer::EnforceDeviceDisabled() {
  if (session_manager_->GetActiveSession()) {
    // If a session is in progress, restart Chrome and return to the login
    // screen. Chrome will show the device disabled screen after the restart.
    session_manager_->RequestSignOut();
    return;
  }

  LoginDisplayHost* host = LoginDisplayHost::default_host();
  if (!host) {
    // `ShowLoginWizardFinish()` checks if the device is disabled on
    // `LoginDisplayHost` creation via `MaybeShowDeviceDisabledScreen()` in
    // chrome/browser/ui/ash/login/login_display_host_webui.cc.
    return;
  }

  if (const ExistingUserController* existing_user_controller =
          host->GetExistingUserController();
      existing_user_controller &&
      existing_user_controller->IsSigninInProgress()) {
    // If a login is in progress, restart Chrome and return to the login screen.
    // Chrome will show the device disabled screen after the restart.
    session_manager_->RequestSignOut();
    return;
  }

  host->StartWizard(DeviceDisabledScreenView::kScreenId);
}

}  // namespace ash
