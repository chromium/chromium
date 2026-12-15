// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_PREFERENCES_BROWSER_PREFS_ANDROID_H_
#define CHROME_BROWSER_ANDROID_PREFERENCES_BROWSER_PREFS_ANDROID_H_

#include "base/containers/span.h"
#include "chrome/browser/android/preferences/shared_preferences_migrator_android.h"

class PrefRegistrySimple;
class PrefService;

namespace base {
class FilePath;
}  // namespace base

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace android {

// Register all prefs that will be used via the local state PrefService.
void RegisterPrefs(PrefRegistrySimple* registry);

// Register all prefs that will be used via a PrefService attached to a user
// Profile on Android.
void RegisterUserProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

// A SharedPreferences value that MigrateSharedPreferencesToProfilePrefs()
// copies into a profile pref.
struct MigratedPref {
  const char* shared_preference_key;
  const char* pref_name;
  shared_preferences::SharedPreferenceType type;
  bool copy_default_value = false;
  bool overwrite_existing = false;
};

// Returns the simple migrations done by
// MigrateSharedPreferencesToProfilePrefs(). Add new migrations here.
base::span<const MigratedPref> GetMigratedPrefs();

// SharedPreferences keys that start with `shared_preference_prefix`, which
// MigrateSharedPreferencesToProfilePrefs() copies into the dictionary pref
// `pref_name`. See SharedPreferencesMigrator::MigratePrefixToDict().
struct MigratedPrefixPref {
  const char* shared_preference_prefix;
  const char* pref_name;
  shared_preferences::SharedPreferenceType type;
};

// Returns the prefix migrations done by
// MigrateSharedPreferencesToProfilePrefs(). Add new migrations here.
base::span<const MigratedPrefixPref> GetMigratedPrefixPrefs();

// Moves values from Android SharedPreferences into the prefs of the profile at
// `profile_path`, using android::shared_preferences::SharedPreferencesMigrator.
// Called from MigrateObsoleteProfilePrefs(). Like the migrations there, each
// one should be marked with the date it was added and removed after about a
// year.
void MigrateSharedPreferencesToProfilePrefs(PrefService* profile_prefs,
                                            const base::FilePath& profile_path);

}  // namespace android

#endif  // CHROME_BROWSER_ANDROID_PREFERENCES_BROWSER_PREFS_ANDROID_H_
