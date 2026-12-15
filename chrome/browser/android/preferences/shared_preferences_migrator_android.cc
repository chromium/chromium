// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/preferences/shared_preferences_migrator_android.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/shared_preferences/shared_preferences_manager.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/json/values_util.h"
#include "base/notreached.h"
#include "base/values.h"
#include "chrome/browser/preferences/android/chrome_shared_preferences.h"
#include "chrome/common/chrome_constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

using base::android::SharedPreferencesManager;

namespace android::shared_preferences {

namespace {

base::Value ReadValue(SharedPreferencesManager& shared_prefs,
                      const std::string& key,
                      SharedPreferenceType type) {
  switch (type) {
    case SharedPreferenceType::kBoolean:
      return base::Value(
          shared_prefs.ReadBoolean(key, /*default_value=*/false));
    case SharedPreferenceType::kInt:
      return base::Value(shared_prefs.ReadInt(key, /*default_value=*/0));
    case SharedPreferenceType::kLong:
      return base::Int64ToValue(
          shared_prefs.ReadLong(key, /*default_value=*/0));
    case SharedPreferenceType::kString:
      return base::Value(
          shared_prefs.ReadString(key, /*default_value=*/std::string()));
  }
  NOTREACHED();
}

}  // namespace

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

SharedPreferencesMigrator::SharedPreferencesMigrator(
    PrefService* profile_prefs,
    const base::FilePath& profile_path)
    : profile_prefs_(profile_prefs),
      is_initial_profile_(profile_path.BaseName().value() ==
                          chrome::kInitialProfile) {}

SharedPreferencesMigrator::~SharedPreferencesMigrator() {
  // Read-only prefs aren't written, so keep the keys for a writable launch.
  if (keys_to_clear_.empty() || profile_prefs_->ReadOnly()) {
    return;
  }
  // The reply runs after the write is attempted.
  profile_prefs_->CommitPendingWrite(base::BindOnce(
      [](const std::vector<std::string>& keys) {
        SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();
        for (const std::string& key : keys) {
          shared_prefs.RemoveKey(key);
        }
      },
      std::move(keys_to_clear_)));
}

void SharedPreferencesMigrator::Migrate(
    const std::string& shared_preference_key,
    const std::string& pref_name,
    SharedPreferenceType type,
    bool copy_default_value,
    bool overwrite_existing) {
  if (!is_initial_profile_) {
    return;
  }
  SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();
  if (!shared_prefs.ContainsKey(shared_preference_key)) {
    return;
  }
  keys_to_clear_.push_back(shared_preference_key);
  if (!overwrite_existing && profile_prefs_->GetUserPrefValue(pref_name)) {
    // Copied on a previous launch (or set since). Only a user value counts: a
    // managed or recommended value doesn't mean the SharedPreferences value was
    // copied.
    return;
  }
  const base::Value* default_value =
      profile_prefs_->GetDefaultPrefValue(pref_name);
  CHECK(default_value) << "Unregistered pref: " << pref_name;
  if (overwrite_existing) {
    profile_prefs_->ClearPref(pref_name);
  }
  switch (type) {
    case SharedPreferenceType::kBoolean: {
      bool value = shared_prefs.ReadBoolean(shared_preference_key,
                                            /*default_value=*/false);
      if (copy_default_value || base::Value(value) != *default_value) {
        profile_prefs_->SetBoolean(pref_name, value);
      }
      break;
    }
    case SharedPreferenceType::kInt: {
      int value =
          shared_prefs.ReadInt(shared_preference_key, /*default_value=*/0);
      if (copy_default_value || base::Value(value) != *default_value) {
        profile_prefs_->SetInteger(pref_name, value);
      }
      break;
    }
    case SharedPreferenceType::kLong: {
      int64_t value =
          shared_prefs.ReadLong(shared_preference_key, /*default_value=*/0);
      if (copy_default_value || base::Int64ToValue(value) != *default_value) {
        profile_prefs_->SetInt64(pref_name, value);
      }
      break;
    }
    case SharedPreferenceType::kString: {
      std::string value = shared_prefs.ReadString(
          shared_preference_key, /*default_value=*/std::string());
      if (copy_default_value || base::Value(value) != *default_value) {
        profile_prefs_->SetString(pref_name, value);
      }
      break;
    }
  }
}

void SharedPreferencesMigrator::MigratePrefixToDict(
    const std::string& shared_preference_prefix,
    const std::string& pref_name,
    SharedPreferenceType type) {
  if (!is_initial_profile_) {
    return;
  }
  SharedPreferencesManager shared_prefs = GetChromeSharedPreferences();
  std::vector<std::string> keys =
      shared_prefs.ReadKeysWithPrefix(shared_preference_prefix);
  if (keys.empty()) {
    return;
  }
  // As in Migrate(), a user value means the keys were copied before.
  if (!profile_prefs_->GetUserPrefValue(pref_name)) {
    ScopedDictPrefUpdate update(profile_prefs_, pref_name);
    for (const std::string& key : keys) {
      update->Set(key.substr(shared_preference_prefix.size()),
                  ReadValue(shared_prefs, key, type));
    }
  }
  keys_to_clear_.insert(keys_to_clear_.end(), keys.begin(), keys.end());
}

}  // namespace android::shared_preferences
