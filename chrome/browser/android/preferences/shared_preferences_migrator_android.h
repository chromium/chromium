// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_PREFERENCES_SHARED_PREFERENCES_MIGRATOR_ANDROID_H_
#define CHROME_BROWSER_ANDROID_PREFERENCES_SHARED_PREFERENCES_MIGRATOR_ANDROID_H_

#include <optional>
#include <string>

class PrefService;

namespace base {
class FilePath;
}  // namespace base

namespace android::shared_preferences {

// Clears the `SharedPreference` value for `shared_preference_key`.
void ClearKey(const std::string& shared_preference_key);

// Attempts to get the value of a `SharedPreference` and then remove it.
// Returns `std::nullopt` if the key cannot be found.
std::optional<bool> GetAndClearBoolean(
    const std::string& shared_preference_key);

// Attempts to get the value of a `SharedPreference` and then remove it.
// Returns `std::nullopt` if the key cannot be found.
std::optional<int> GetAndClearInt(const std::string& shared_preference_key);

// Returns whether a `SharedPreference` value exists for
// `shared_preference_key`.
bool ContainsKey(const std::string& shared_preference_key);

// Attempts to read a value of a `SharedPreference` returning
// `default_value` if the value is empty.
std::string GetString(const std::string& shared_preference_key,
                      const std::string& default_value);

// Attempts to write `value` as a `SharedPreference` value.
void SetString(const std::string& shared_preference_key,
               const std::string& value);

// The type of a SharedPreferences value, and of the pref it is migrated to.
enum class SharedPreferenceType {
  kBoolean,
  kInt,
  kLong,  // Migrated with PrefService::SetInt64().
  kString,
};

// Moves a value of type `type` from the Android SharedPreferences key
// `shared_preference_key` into the initial profile's pref `pref_name`.
// SharedPreferences values predate multi-profile and belong to the initial
// profile, so other profiles are left alone and start empty. To avoid losing
// the value if `profile_prefs` is not written to disk, this is done across two
// launches: the first copies the value, and a later one clears the
// SharedPreferences key once the copy is in `profile_prefs`. A value equal to
// the pref's default is not copied, since reading the pref already returns it,
// unless `copy_default_value` is true. Set it when readers use
// PrefService::HasPrefPath() to tell an explicit choice from no choice.
void MigrateSharedPreferenceToInitialProfilePref(
    PrefService* profile_prefs,
    const base::FilePath& profile_path,
    const std::string& shared_preference_key,
    const std::string& pref_name,
    SharedPreferenceType type,
    bool copy_default_value = false);

}  // namespace android::shared_preferences

#endif  // CHROME_BROWSER_ANDROID_PREFERENCES_SHARED_PREFERENCES_MIGRATOR_ANDROID_H_
