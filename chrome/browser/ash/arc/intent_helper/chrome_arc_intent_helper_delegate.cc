// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/arc/intent_helper/chrome_arc_intent_helper_delegate.h"

#include <string>

#include "ash/constants/ash_pref_names.h"
#include "ash/constants/geolocation_access_level.h"
#include "ash/system/privacy_hub/geolocation_privacy_switch_controller.h"
#include "ash/system/privacy_hub/privacy_hub_controller.h"
#include "base/logging.h"
#include "chrome/browser/ash/arc/intent_helper/arc_settings_service.h"
#include "chrome/browser/ash/arc/session/arc_session_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chromeos/ash/experiences/arc/arc_prefs.h"
#include "components/prefs/pref_service.h"

namespace arc {

ChromeArcIntentHelperDelegate::ChromeArcIntentHelperDelegate(Profile* profile)
    : profile_(profile) {}

ChromeArcIntentHelperDelegate::~ChromeArcIntentHelperDelegate() = default;

void ChromeArcIntentHelperDelegate::ResetArc() {
  ArcSessionManager::Get()->RequestArcDataRemoval();
  ArcSessionManager::Get()->StopAndEnableArc();
}

void ChromeArcIntentHelperDelegate::HandleUpdateAndroidSettings(
    mojom::AndroidSetting setting,
    bool is_enabled) {
  switch (setting) {
    // We need kGeoLocationAtBoot and kGeoLocationUserTriggered to avoid race
    // condition when we are trying to sync location setting from ChromeOS to
    // android as well as user trigger comes due to change in
    // kArcLocationServiceEnabled.
    // This is potentially seen in CTS/GTS test and hence splitting the two
    // update.
    case mojom::AndroidSetting::kGeoLocationAtBoot:
      if (IsInitialLocationSettingsSyncRequired()) {
        // One-time initial sync from Android: import a disabled state into
        // ChromeOS, or push ChromeOS's blocking state back to Android if
        // Android reports location enabled.
        VLOG(1) << "Syncing initial location settings from Android.";
        UpdateLocationSettings(is_enabled);
        UpdateLocationAccuracySettings(is_enabled);
        profile_->GetPrefs()->SetBoolean(
            prefs::kArcInitialLocationSettingSyncRequired, false);
      }
      return;
    case mojom::AndroidSetting::kGeoLocation:
    case mojom::AndroidSetting::kGeoLocationUserTriggered:
        UpdateLocationSettings(is_enabled);
      return;
    case mojom::AndroidSetting::kGeoLocationAccuracyUserTriggered:
      UpdateLocationAccuracySettings(is_enabled);
      return;
    case mojom::AndroidSetting::kUnknown:
      // `AndroidSetting` is an extensible enum; ignore unknown values from
      // newer Android images.
      DVLOG(1) << "Unknown Android Setting: " << setting;
      return;
  }
  NOTREACHED() << "Invalid Android Setting: " << setting;
}

void ChromeArcIntentHelperDelegate::UpdateLocationSettings(bool is_enabled) {
  CHECK(profile_);
  VLOG(1) << "Update Location toggle called with value: " << is_enabled;

  auto* controller = ash::GeolocationPrivacySwitchController::Get();
  if (!controller) {
    LOG(ERROR) << "GeolocationPrivacySwitchController is not available.";
    return;
  }

  controller->ApplyArcLocationUpdate(is_enabled);
  if (is_enabled && controller->IsReady() &&
      controller->AccessLevel() != ash::GeolocationAccessLevel::kAllowed) {
    // ChromeOS rejected the ARC enable update; push the blocking state back
    // to Android so both sides stay synchronized.
    if (auto* settings_service =
            ArcSettingsService::GetForBrowserContext(profile_)) {
      settings_service->SyncUserGeolocation();
    }
  }
}

bool ChromeArcIntentHelperDelegate::IsInitialLocationSettingsSyncRequired() {
  CHECK(profile_);
  return profile_->GetPrefs()->GetBoolean(
      prefs::kArcInitialLocationSettingSyncRequired);
}

void ChromeArcIntentHelperDelegate::UpdateLocationAccuracySettings(
    bool is_enabled) {
  CHECK(profile_);
  VLOG(1) << "Update Location Accuracy toggle called with value: "
          << is_enabled;
  if (is_enabled) {
    // Location accuracy is only re-enabled from ChromeOS surfaces; push the
    // disabled state back to Android if ChromeOS currently has it off.
    if (!profile_->GetPrefs()->GetBoolean(
            ash::prefs::kUserGeolocationAccuracyEnabled)) {
      if (auto* settings_service =
              ArcSettingsService::GetForBrowserContext(profile_)) {
        settings_service->SyncUserGeolocationAccuracy();
      }
    }
    return;
  }
  profile_->GetPrefs()->SetBoolean(ash::prefs::kUserGeolocationAccuracyEnabled,
                                   false);
}

}  // namespace arc
