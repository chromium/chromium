// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_PREFERENCES_SHARED_PREFERENCES_MIGRATOR_ANDROID_H_
#define CHROME_BROWSER_ANDROID_PREFERENCES_SHARED_PREFERENCES_MIGRATOR_ANDROID_H_

#include <optional>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"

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

// Moves values from Android SharedPreferences into the initial profile's prefs.
// SharedPreferences values predate multi-profile and belong to the initial
// profile, so other profiles are left alone and start empty. Each Migrate()
// copies a value, and the destructor clears the SharedPreferences keys once
// `profile_prefs` has been written to disk (if Chrome exits first, a later
// launch copies them again).
class SharedPreferencesMigrator {
 public:
  SharedPreferencesMigrator(PrefService* profile_prefs,
                            const base::FilePath& profile_path);
  SharedPreferencesMigrator(const SharedPreferencesMigrator&) = delete;
  SharedPreferencesMigrator& operator=(const SharedPreferencesMigrator&) =
      delete;
  ~SharedPreferencesMigrator();

  // Copies a value of type `type` from `shared_preference_key` into
  // `pref_name`. A value equal to the pref's default is not copied, since
  // reading the pref already returns it, unless `copy_default_value` is true.
  // Set it when readers use PrefService::HasPrefPath() to tell an explicit
  // choice from no choice. An existing user value of `pref_name` is kept,
  // unless `overwrite_existing` is true, in which case it is replaced (or
  // cleared, for a default value that isn't copied). Set it when the pref may
  // hold a stale copy of the value.
  void Migrate(const std::string& shared_preference_key,
               const std::string& pref_name,
               SharedPreferenceType type,
               bool copy_default_value = false,
               bool overwrite_existing = false);

  // Copies every key that starts with `shared_preference_prefix` into the
  // dictionary pref `pref_name`, keyed by the rest of the key. Values of type
  // kLong are stored with base::Int64ToValue(). Like Migrate(), nothing is
  // copied if `pref_name` already has a user value.
  void MigratePrefixToDict(const std::string& shared_preference_prefix,
                           const std::string& pref_name,
                           SharedPreferenceType type);

 private:
  const raw_ptr<PrefService> profile_prefs_;
  const bool is_initial_profile_;
  // Keys to clear once the prefs have been written.
  std::vector<std::string> keys_to_clear_;
};

}  // namespace android::shared_preferences

#endif  // CHROME_BROWSER_ANDROID_PREFERENCES_SHARED_PREFERENCES_MIGRATOR_ANDROID_H_
