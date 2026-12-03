// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/preferences/shared_preferences_migrator_android.h"

#include <stdint.h>

#include <string>

#include "base/android/shared_preferences/shared_preferences_manager.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/values.h"
#include "chrome/browser/preferences/android/chrome_shared_preferences.h"
#include "chrome/common/chrome_constants.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace android::shared_preferences {
namespace {

// The debug key checker only allows registered SharedPreferences keys, so the
// tests use an existing key. Its type doesn't matter to SharedPreferences.
constexpr char kSharedPreferenceKey[] =
    "Chrome.Sharing.LastSharedComponentName";

constexpr char kBooleanPref[] = "test.boolean";
constexpr char kIntPref[] = "test.int";
constexpr char kLongPref[] = "test.long";
constexpr char kStringPref[] = "test.string";

class SharedPreferencesMigratorAndroidTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(user_data_dir_.CreateUniqueTempDir());
    initial_profile_path_ =
        user_data_dir_.GetPath().AppendASCII(chrome::kInitialProfile);
    other_profile_path_ = user_data_dir_.GetPath().AppendASCII("Profile 1");

    prefs_.registry()->RegisterBooleanPref(kBooleanPref, false);
    prefs_.registry()->RegisterIntegerPref(kIntPref, 0);
    prefs_.registry()->RegisterInt64Pref(kLongPref, 0);
    prefs_.registry()->RegisterStringPref(kStringPref, std::string());

    shared_prefs_.RemoveKey(kSharedPreferenceKey);
  }

  void TearDown() override { shared_prefs_.RemoveKey(kSharedPreferenceKey); }

  void Migrate(const std::string& pref_name, SharedPreferenceType type) {
    MigrateSharedPreferenceToInitialProfilePref(
        &prefs_, initial_profile_path_, kSharedPreferenceKey, pref_name, type);
  }

  bool ContainsSharedPreference() {
    return shared_prefs_.ContainsKey(kSharedPreferenceKey);
  }

  base::ScopedTempDir user_data_dir_;
  base::FilePath initial_profile_path_;
  base::FilePath other_profile_path_;
  TestingPrefServiceSimple prefs_;
  base::android::SharedPreferencesManager shared_prefs_ =
      GetChromeSharedPreferences();
};

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesBoolean) {
  shared_prefs_.WriteBoolean(kSharedPreferenceKey, true);

  // The first launch copies the value but keeps the SharedPreferences key.
  Migrate(kBooleanPref, SharedPreferenceType::kBoolean);
  EXPECT_TRUE(prefs_.GetBoolean(kBooleanPref));
  EXPECT_TRUE(ContainsSharedPreference());

  // A later launch finds the copy and clears the SharedPreferences key.
  Migrate(kBooleanPref, SharedPreferenceType::kBoolean);
  EXPECT_TRUE(prefs_.GetBoolean(kBooleanPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesInt) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  Migrate(kIntPref, SharedPreferenceType::kInt);
  EXPECT_EQ(42, prefs_.GetInteger(kIntPref));
  EXPECT_TRUE(ContainsSharedPreference());

  Migrate(kIntPref, SharedPreferenceType::kInt);
  EXPECT_EQ(42, prefs_.GetInteger(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesLong) {
  // Larger than an int, to check that it is stored with SetInt64().
  constexpr int64_t kValue = 1LL << 40;
  shared_prefs_.WriteLong(kSharedPreferenceKey, kValue);

  Migrate(kLongPref, SharedPreferenceType::kLong);
  EXPECT_EQ(kValue, prefs_.GetInt64(kLongPref));
  EXPECT_TRUE(ContainsSharedPreference());

  Migrate(kLongPref, SharedPreferenceType::kLong);
  EXPECT_EQ(kValue, prefs_.GetInt64(kLongPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesString) {
  shared_prefs_.WriteString(kSharedPreferenceKey, "value");

  Migrate(kStringPref, SharedPreferenceType::kString);
  EXPECT_EQ("value", prefs_.GetString(kStringPref));
  EXPECT_TRUE(ContainsSharedPreference());

  Migrate(kStringPref, SharedPreferenceType::kString);
  EXPECT_EQ("value", prefs_.GetString(kStringPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, DoesNotCopyDefaultValue) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 0);

  // Reading the pref already returns the default, so the key is cleared
  // without copying.
  Migrate(kIntPref, SharedPreferenceType::kInt);
  EXPECT_FALSE(prefs_.GetUserPrefValue(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, CopiesDefaultValueIfRequested) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 0);

  MigrateSharedPreferenceToInitialProfilePref(
      &prefs_, initial_profile_path_, kSharedPreferenceKey, kIntPref,
      SharedPreferenceType::kInt, /*copy_default_value=*/true);
  ASSERT_TRUE(prefs_.GetUserPrefValue(kIntPref));
  EXPECT_EQ(0, prefs_.GetUserPrefValue(kIntPref)->GetInt());
  EXPECT_TRUE(ContainsSharedPreference());

  MigrateSharedPreferenceToInitialProfilePref(
      &prefs_, initial_profile_path_, kSharedPreferenceKey, kIntPref,
      SharedPreferenceType::kInt, /*copy_default_value=*/true);
  EXPECT_TRUE(prefs_.GetUserPrefValue(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, IgnoresOtherProfiles) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  MigrateSharedPreferenceToInitialProfilePref(&prefs_, other_profile_path_,
                                              kSharedPreferenceKey, kIntPref,
                                              SharedPreferenceType::kInt);
  EXPECT_FALSE(prefs_.GetUserPrefValue(kIntPref));
  EXPECT_TRUE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, DoesNothingWithoutKey) {
  Migrate(kIntPref, SharedPreferenceType::kInt);
  EXPECT_FALSE(prefs_.GetUserPrefValue(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, ClearsKeyIfUserValueExists) {
  prefs_.SetInteger(kIntPref, 7);
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  Migrate(kIntPref, SharedPreferenceType::kInt);
  EXPECT_EQ(7, prefs_.GetInteger(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesWhenManaged) {
  // A managed value doesn't mean the SharedPreferences value was copied.
  prefs_.SetManagedPref(kIntPref, base::Value(7));
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  Migrate(kIntPref, SharedPreferenceType::kInt);
  EXPECT_EQ(42, prefs_.GetUserPrefValue(kIntPref)->GetInt());
  EXPECT_TRUE(ContainsSharedPreference());

  Migrate(kIntPref, SharedPreferenceType::kInt);
  EXPECT_FALSE(ContainsSharedPreference());
}

}  // namespace
}  // namespace android::shared_preferences
