// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/preferences/browser_prefs_android.h"

#include "chrome/browser/android/preferences/clipboard_android.h"
#include "chrome/browser/android/preferences/pref_names.h"
#include "chrome/browser/android/preferences/shared_preferences_migrator_android.h"
#include "chrome/browser/android/search_permissions/search_permissions_service.h"
#include "chrome/browser/notifications/notification_platform_bridge_android.h"
#include "chrome/browser/readaloud/android/prefs.h"
#include "chrome/browser/webauthn/android/cable_module_android.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry_simple.h"

namespace android {

void RegisterPrefs(PrefRegistrySimple* registry) {
  RegisterClipboardAndroidPrefs(registry);
  readaloud::RegisterLocalPrefs(registry);
  webauthn::authenticator::RegisterLocalState(registry);
}

void RegisterUserProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  NotificationPlatformBridgeAndroid::RegisterProfilePrefs(registry);
  registry->RegisterBooleanPref(prefs::kDesktopSiteWindowSettingEnabled, false);
  registry->RegisterBooleanPref(prefs::kHistoryHomeShowInfo, true);
  registry->RegisterBooleanPref(prefs::kHistoryAppSpecificInfoSeen, false);
  registry->RegisterIntegerPref(prefs::kReaderModeActionShowCount, 0);
  registry->RegisterInt64Pref(prefs::kReaderModeActionFirstShownTimestamp, -1);
  registry->RegisterIntegerPref(prefs::kReaderModeActionSuppressionCount, 0);
  registry->RegisterInt64Pref(prefs::kReaderModeActionSuppressionEndTimestamp,
                              -1);
}

void MigrateSharedPreferencesToProfilePrefs(
    PrefService* profile_prefs,
    const base::FilePath& profile_path) {
  shared_preferences::SharedPreferencesMigrator migrator(profile_prefs,
                                                         profile_path);
  // Added 12/2026.
  migrator.Migrate("history_home_show_info", prefs::kHistoryHomeShowInfo,
                   shared_preferences::SharedPreferenceType::kBoolean);
  migrator.Migrate("Chrome.History.AppSpecificInfoSeen",
                   prefs::kHistoryAppSpecificInfoSeen,
                   shared_preferences::SharedPreferenceType::kBoolean);

  // Added 12/2026.
  migrator.Migrate("Chrome.ReaderMode.ActionShowCount",
                   prefs::kReaderModeActionShowCount,
                   shared_preferences::SharedPreferenceType::kInt);
  migrator.Migrate("Chrome.ReaderMode.ActionFirstShownTimestamp",
                   prefs::kReaderModeActionFirstShownTimestamp,
                   shared_preferences::SharedPreferenceType::kLong);
  migrator.Migrate("Chrome.ReaderMode.ActionSuppressionCount",
                   prefs::kReaderModeActionSuppressionCount,
                   shared_preferences::SharedPreferenceType::kInt);
  migrator.Migrate("Chrome.ReaderMode.ActionSuppressionEndTimestamp",
                   prefs::kReaderModeActionSuppressionEndTimestamp,
                   shared_preferences::SharedPreferenceType::kLong);
}

}  // namespace android
