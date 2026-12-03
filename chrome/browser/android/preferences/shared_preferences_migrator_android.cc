// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/preferences/shared_preferences_migrator_android.h"

#include <optional>
#include <string>

#include "base/android/shared_preferences/shared_preferences_manager.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/json/values_util.h"
#include "base/values.h"
#include "chrome/browser/preferences/android/chrome_shared_preferences.h"
#include "chrome/common/chrome_constants.h"
#include "components/prefs/pref_service.h"

using base::android::SharedPreferencesManager;

namespace android::shared_preferences {

void ClearKey(const std::string& shared_preference_key) {
  SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();
  shared_prefs.RemoveKey(shared_preference_key);
}

std::optional<bool> GetAndClearBoolean(
    const std::string& shared_preference_key) {
  SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();

  if (!shared_prefs.ContainsKey(shared_preference_key)) {
    return std::nullopt;
  }

  bool result =
      shared_prefs.ReadBoolean(shared_preference_key, /*default_value=*/false);
  shared_prefs.RemoveKey(shared_preference_key);
  return result;
}

std::optional<int> GetAndClearInt(const std::string& shared_preference_key) {
  SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();

  if (!shared_prefs.ContainsKey(shared_preference_key)) {
    return std::nullopt;
  }

  int result = shared_prefs.ReadInt(shared_preference_key, /*default_value=*/0);
  shared_prefs.RemoveKey(shared_preference_key);
  return result;
}

bool ContainsKey(const std::string& shared_preference_key) {
  SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();
  return shared_prefs.ContainsKey(shared_preference_key);
}

std::string GetString(const std::string& shared_preference_key,
                      const std::string& default_value) {
  SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();
  return shared_prefs.ReadString(shared_preference_key, default_value);
}

void SetString(const std::string& shared_preference_key,
               const std::string& value) {
  SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();
  shared_prefs.WriteString(shared_preference_key, value);
}

void MigrateSharedPreferenceToInitialProfilePref(
    PrefService* profile_prefs,
    const base::FilePath& profile_path,
    const std::string& shared_preference_key,
    const std::string& pref_name,
    SharedPreferenceType type,
    bool copy_default_value) {
  if (profile_path.BaseName().value() != chrome::kInitialProfile) {
    return;
  }
  SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();
  if (!shared_prefs.ContainsKey(shared_preference_key)) {
    return;
  }
  if (profile_prefs->GetUserPrefValue(pref_name)) {
    // Copied on a previous launch (or set since), so the old key can go. Only
    // a user value counts: a managed or recommended value doesn't mean the
    // SharedPreferences value was copied.
    shared_prefs.RemoveKey(shared_preference_key);
    return;
  }
  const base::Value* default_value =
      profile_prefs->GetDefaultPrefValue(pref_name);
  CHECK(default_value) << "Unregistered pref: " << pref_name;
  switch (type) {
    case SharedPreferenceType::kBoolean: {
      bool value = shared_prefs.ReadBoolean(shared_preference_key,
                                            /*default_value=*/false);
      if (copy_default_value || base::Value(value) != *default_value) {
        profile_prefs->SetBoolean(pref_name, value);
        return;
      }
      break;
    }
    case SharedPreferenceType::kInt: {
      int value =
          shared_prefs.ReadInt(shared_preference_key, /*default_value=*/0);
      if (copy_default_value || base::Value(value) != *default_value) {
        profile_prefs->SetInteger(pref_name, value);
        return;
      }
      break;
    }
    case SharedPreferenceType::kLong: {
      int64_t value =
          shared_prefs.ReadLong(shared_preference_key, /*default_value=*/0);
      if (copy_default_value || base::Int64ToValue(value) != *default_value) {
        profile_prefs->SetInt64(pref_name, value);
        return;
      }
      break;
    }
    case SharedPreferenceType::kString: {
      std::string value = shared_prefs.ReadString(
          shared_preference_key, /*default_value=*/std::string());
      if (copy_default_value || base::Value(value) != *default_value) {
        profile_prefs->SetString(pref_name, value);
        return;
      }
      break;
    }
  }
  // The value equals the pref's default, which reading the pref already
  // returns, so there is nothing to copy.
  shared_prefs.RemoveKey(shared_preference_key);
}

}  // namespace android::shared_preferences
