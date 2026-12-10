// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/geolocation/system_geolocation_source.h"

#include <utility>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/public/cpp/system_tray_client.h"
#include "ash/session/session_controller_impl.h"
#include "ash/shell.h"
#include "ash/system/model/system_tray_model.h"
#include "ash/system/privacy_hub/privacy_hub_controller.h"
#include "ash/system/privacy_hub/sensor_disabled_notification_delegate.h"
#include "ash/webui/settings/public/constants/routes.mojom-forward.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/ash/privacy_hub/privacy_hub_util.h"
#include "chromeos/ash/experiences/settings_ui/settings_app_manager.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/user_manager.h"
#include "services/device/public/cpp/geolocation/geolocation_system_permission_manager.h"
#include "ui/base/l10n/l10n_util.h"

namespace ash {

SystemGeolocationSource::SystemGeolocationSource()
    : permission_update_callback_(base::DoNothing()) {
  CHECK(Shell::Get(), base::NotFatalUntil::M160);
  CHECK(Shell::Get()->session_controller(), base::NotFatalUntil::M160);
  observer_.Observe(Shell::Get()->session_controller());
}

SystemGeolocationSource::~SystemGeolocationSource() = default;

// static
std::unique_ptr<device::GeolocationSystemPermissionManager>
SystemGeolocationSource::CreateGeolocationSystemPermissionManagerOnAsh() {
  return std::make_unique<device::GeolocationSystemPermissionManager>(
      std::make_unique<SystemGeolocationSource>());
}

void SystemGeolocationSource::RegisterPermissionUpdateCallback(
    PermissionUpdateCallback callback) {
  permission_update_callback_ = std::move(callback);
  if (primary_user_pref_change_registrar_) {
    OnPrefChanged(prefs::kUserGeolocationAccessLevel);
  }
}

void SystemGeolocationSource::OpenSystemPermissionSetting() {
  auto* session = session_manager::SessionManager::Get()->GetActiveSession();
  if (!session) {
    // TODO(crbug.com/447287122): Revisit to check if there already should be
    // an active user session.
    return;
  }
  ash::SettingsAppManager::Get()->Open(
      CHECK_DEREF(
          user_manager::UserManager::Get()->FindUser(session->account_id())),
      {.sub_page =
           chromeos::settings::mojom::kPrivacyHubGeolocationSubpagePath});
}

void SystemGeolocationSource::OnActiveUserPrefServiceChanged(
    PrefService* pref_service) {
  // The primary user has an exclusive control over the system geolocation
  // setting. Stop observation immediately as this class should only observe the
  // primary user pref service.
  CHECK(!primary_user_pref_change_registrar_);
  observer_.Reset();

  // At this point the `pref_service` belongs to the primary user of the
  // seession. Subscribing to pref changes.
  primary_user_pref_change_registrar_ = std::make_unique<PrefChangeRegistrar>();
  primary_user_pref_change_registrar_->Init(pref_service);
  // value might have changed, hence we trigger the update function
  OnPrefChanged(prefs::kUserGeolocationAccessLevel);
  primary_user_pref_change_registrar_->Add(
      prefs::kUserGeolocationAccessLevel,
      base::BindRepeating(&SystemGeolocationSource::OnPrefChanged,
                          base::Unretained(this)));
}

void SystemGeolocationSource::OnPrefChanged(const std::string& pref_name) {
  CHECK_EQ(pref_name, prefs::kUserGeolocationAccessLevel,
           base::NotFatalUntil::M160);
  CHECK(primary_user_pref_change_registrar_, base::NotFatalUntil::M160);
  // Get the actual permission status from CrOS by directly accessing pref
  // service.
  device::LocationSystemPermissionStatus status =
      device::LocationSystemPermissionStatus::kNotDetermined;

  if (ash::features::IsCrosPrivacyHubLocationEnabled()) {
    PrefService* pref_service = primary_user_pref_change_registrar_->prefs();
    if (pref_service) {
      status = (static_cast<GeolocationAccessLevel>(pref_service->GetInteger(
                    prefs::kUserGeolocationAccessLevel)) ==
                GeolocationAccessLevel::kAllowed)
                   ? device::LocationSystemPermissionStatus::kAllowed
                   : device::LocationSystemPermissionStatus::kDenied;
    }
  } else {
    // If the global switch feature is not enabled, we allow explicitly to be
    // backward compatible.
    status = device::LocationSystemPermissionStatus::kAllowed;
  }
  permission_update_callback_.Run(status);
}

}  // namespace ash
