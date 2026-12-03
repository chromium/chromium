// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_PREFERENCES_BROWSER_PREFS_ANDROID_H_
#define CHROME_BROWSER_ANDROID_PREFERENCES_BROWSER_PREFS_ANDROID_H_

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

// Moves values from Android SharedPreferences into the prefs of the profile at
// `profile_path`, using
// android::shared_preferences::MigrateSharedPreferenceToInitialProfilePref().
// Called from MigrateObsoleteProfilePrefs(). Like the migrations there, each
// one should be marked with the date it was added and removed after about a
// year.
void MigrateSharedPreferencesToProfilePrefs(PrefService* profile_prefs,
                                            const base::FilePath& profile_path);

}  // namespace android

#endif  // CHROME_BROWSER_ANDROID_PREFERENCES_BROWSER_PREFS_ANDROID_H_
