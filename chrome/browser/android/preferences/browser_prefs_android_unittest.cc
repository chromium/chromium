// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/preferences/browser_prefs_android.h"

#include <string>

#include "base/android/shared_preferences/shared_preferences_manager.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/values_util.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
#include "chrome/browser/android/preferences/pref_names.h"
#include "chrome/browser/android/preferences/shared_preferences_migrator_android.h"
#include "chrome/browser/preferences/android/chrome_shared_preferences.h"
#include "chrome/common/chrome_constants.h"
#include "components/commerce/core/pref_names.h"
#include "components/ntp_tiles/pref_names.h"
#include "components/payments/core/payment_prefs.h"
#include "components/safety_check/safety_check_pref_names.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace android {
namespace {

using shared_preferences::SharedPreferenceType;
using enum SharedPreferenceType;

class BrowserPrefsAndroidTest : public testing::Test {
 protected:
  void SetUp() override {
    RegisterUserProfilePrefs(prefs_.registry());
    // Registered with the other profile prefs elsewhere, e.g. in
    // chrome/browser/prefs/browser_prefs.cc.
    payments::RegisterProfilePrefs(prefs_.registry());
    for (const char* pref :
         {commerce::kPriceTrackingHomeModuleEnabled,
          ntp_tiles::prefs::kAuxiliarySearchHomeModuleEnabled,
          ntp_tiles::prefs::kMagicStackHomeModuleEnabled,
          ntp_tiles::prefs::kTabResumptionHomeModuleEnabled,
          ntp_tiles::prefs::kTipsHomeModuleEnabled,
          safety_check::prefs::kSafetyCheckHomeModuleEnabled}) {
      prefs_.registry()->RegisterBooleanPref(pref, true);
    }
    ASSERT_TRUE(user_data_dir_.CreateUniqueTempDir());
    initial_profile_path_ =
        user_data_dir_.GetPath().AppendASCII(chrome::kInitialProfile);
    ClearSharedPreferences();
  }

  void TearDown() override {
    RunPostedTasks();
    ClearSharedPreferences();
  }

  // Runs tasks posted so far, such as the reply to the prefs write.
  void RunPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void ClearSharedPreferences() {
    for (const MigratedPref& pref : GetMigratedPrefs()) {
      shared_prefs_.RemoveKey(pref.shared_preference_key);
    }
    for (const MigratedPrefixPref& pref : GetMigratedPrefixPrefs()) {
      for (const std::string& key :
           shared_prefs_.ReadKeysWithPrefix(pref.shared_preference_prefix)) {
        shared_prefs_.RemoveKey(key);
      }
    }
  }

  // Writes a key with `pref`'s prefix, which is copied whatever its value.
  void WritePrefixedKey(const MigratedPrefixPref& pref) {
    const std::string key =
        base::StrCat({pref.shared_preference_prefix, "app"});
    switch (pref.type) {
      case SharedPreferenceType::kBoolean:
        shared_prefs_.WriteBoolean(key, true);
        break;
      case SharedPreferenceType::kInt:
        shared_prefs_.WriteInt(key, 1);
        break;
      case SharedPreferenceType::kLong:
        shared_prefs_.WriteLong(key, 1);
        break;
      case SharedPreferenceType::kString:
        shared_prefs_.WriteString(key, "x");
        break;
    }
  }

  // Writes a value that differs from the pref's default, so that it is copied.
  void WriteNonDefaultValue(const MigratedPref& pref) {
    const base::Value* default_value =
        prefs_.GetDefaultPrefValue(pref.pref_name);
    ASSERT_TRUE(default_value) << pref.pref_name;
    switch (pref.type) {
      case SharedPreferenceType::kBoolean:
        shared_prefs_.WriteBoolean(pref.shared_preference_key,
                                   !default_value->GetBool());
        break;
      case SharedPreferenceType::kInt:
        shared_prefs_.WriteInt(pref.shared_preference_key,
                               default_value->GetInt() + 1);
        break;
      case SharedPreferenceType::kLong:
        shared_prefs_.WriteLong(
            pref.shared_preference_key,
            base::ValueToInt64(*default_value).value_or(0) + 1);
        break;
      case SharedPreferenceType::kString:
        shared_prefs_.WriteString(pref.shared_preference_key,
                                  default_value->GetString() + "x");
        break;
    }
  }

  base::test::TaskEnvironment task_environment_;
  sync_preferences::TestingPrefServiceSyncable prefs_;
  base::ScopedTempDir user_data_dir_;
  base::FilePath initial_profile_path_;
  base::android::SharedPreferencesManager shared_prefs_ =
      shared_preferences::GetChromeSharedPreferences();
};

// Migrates every key in GetMigratedPrefs() and GetMigratedPrefixPrefs(), to
// check that the SharedPreferences and pref types match and nothing crashes.
TEST_F(BrowserPrefsAndroidTest, Integration) {
  for (const MigratedPref& pref : GetMigratedPrefs()) {
    WriteNonDefaultValue(pref);
  }
  for (const MigratedPrefixPref& pref : GetMigratedPrefixPrefs()) {
    WritePrefixedKey(pref);
  }

  MigrateSharedPreferencesToProfilePrefs(&prefs_, initial_profile_path_);
  RunPostedTasks();

  for (const MigratedPref& pref : GetMigratedPrefs()) {
    EXPECT_TRUE(prefs_.HasPrefPath(pref.pref_name)) << pref.pref_name;
  }
  for (const MigratedPrefixPref& pref : GetMigratedPrefixPrefs()) {
    EXPECT_TRUE(prefs_.HasPrefPath(pref.pref_name)) << pref.pref_name;
  }
}

TEST_F(BrowserPrefsAndroidTest,
       MigratesCrossDeviceImportBottomOmniboxFallback) {
  constexpr char kImportedAllSettingsSharedPrefKey[] =
      "Chrome.CrossDeviceImport.FinishedAllSettings";
  constexpr char kImportedBottomOmniboxSharedPrefKey[] =
      "Chrome.CrossDeviceImport.FinishedBottomOmnibox";
  shared_prefs_.WriteBoolean(kImportedAllSettingsSharedPrefKey, false);
  shared_prefs_.WriteBoolean(kImportedBottomOmniboxSharedPrefKey, true);

  // Without a non-NTP key, the deprecated bottom omnibox key is copied into
  // the non-NTP pref.
  MigrateSharedPreferencesToProfilePrefs(&prefs_, initial_profile_path_);
  EXPECT_TRUE(
      prefs_.GetBoolean(prefs::kCrossDeviceImportFinishedNonNtpSettings));
  EXPECT_TRUE(shared_prefs_.ContainsKey(kImportedBottomOmniboxSharedPrefKey));

  // The keys are cleared once the prefs have been written.
  RunPostedTasks();
  EXPECT_FALSE(prefs_.GetBoolean(prefs::kCrossDeviceImportFinishedAllSettings));
  EXPECT_TRUE(
      prefs_.GetBoolean(prefs::kCrossDeviceImportFinishedNonNtpSettings));
  EXPECT_FALSE(shared_prefs_.ContainsKey(kImportedAllSettingsSharedPrefKey));
  EXPECT_FALSE(shared_prefs_.ContainsKey(kImportedBottomOmniboxSharedPrefKey));
}

TEST_F(BrowserPrefsAndroidTest,
       IgnoresCrossDeviceImportBottomOmniboxIfNonNtpSettingsKeySet) {
  constexpr char kImportedNonNtpSettingsSharedPrefKey[] =
      "Chrome.CrossDeviceImport.FinishedNonNtpSettings";
  constexpr char kImportedBottomOmniboxSharedPrefKey[] =
      "Chrome.CrossDeviceImport.FinishedBottomOmnibox";
  shared_prefs_.WriteBoolean(kImportedNonNtpSettingsSharedPrefKey, false);
  shared_prefs_.WriteBoolean(kImportedBottomOmniboxSharedPrefKey, true);

  MigrateSharedPreferencesToProfilePrefs(&prefs_, initial_profile_path_);
  RunPostedTasks();

  // The non-NTP value equals the pref's default, so it isn't copied, but the
  // deprecated bottom omnibox key must not be used as a fallback for it.
  EXPECT_FALSE(
      prefs_.GetBoolean(prefs::kCrossDeviceImportFinishedNonNtpSettings));
  EXPECT_FALSE(shared_prefs_.ContainsKey(kImportedNonNtpSettingsSharedPrefKey));
  EXPECT_FALSE(shared_prefs_.ContainsKey(kImportedBottomOmniboxSharedPrefKey));
}

}  // namespace
}  // namespace android
