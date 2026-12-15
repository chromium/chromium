// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/preferences/shared_preferences_migrator_android.h"

#include <stdint.h>

#include <string>

#include "base/android/shared_preferences/shared_preferences_manager.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/values_util.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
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

// A registered KeyPrefix, without the trailing '*'.
constexpr char kSharedPreferencePrefix[] =
    "Chrome.TabPersistence.CurrentAuthoritativeStore.";

constexpr char kBooleanPref[] = "test.boolean";
constexpr char kIntPref[] = "test.int";
constexpr char kLongPref[] = "test.long";
constexpr char kStringPref[] = "test.string";
constexpr char kDictPref[] = "test.dict";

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
    prefs_.registry()->RegisterDictionaryPref(kDictPref);

    shared_prefs_.RemoveKey(kSharedPreferenceKey);
    ClearPrefixKeys();
  }

  void TearDown() override {
    RunPostedTasks();
    shared_prefs_.RemoveKey(kSharedPreferenceKey);
    ClearPrefixKeys();
  }

  // Runs tasks posted so far, such as the write's reply.
  void RunPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void ClearPrefixKeys() {
    for (const std::string& key :
         shared_prefs_.ReadKeysWithPrefix(kSharedPreferencePrefix)) {
      shared_prefs_.RemoveKey(key);
    }
  }

  bool ContainsSharedPreference() {
    return shared_prefs_.ContainsKey(kSharedPreferenceKey);
  }

  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir user_data_dir_;
  base::FilePath initial_profile_path_;
  base::FilePath other_profile_path_;
  TestingPrefServiceSimple prefs_;
  base::android::SharedPreferencesManager shared_prefs_ =
      GetChromeSharedPreferences();
};

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesBoolean) {
  shared_prefs_.WriteBoolean(kSharedPreferenceKey, true);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kBooleanPref,
                     SharedPreferenceType::kBoolean);
    EXPECT_TRUE(prefs_.GetBoolean(kBooleanPref));
    EXPECT_TRUE(ContainsSharedPreference());
  }
  // The key is cleared once the copy is written.
  RunPostedTasks();
  EXPECT_TRUE(prefs_.GetBoolean(kBooleanPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesInt) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref,
                     SharedPreferenceType::kInt);
    EXPECT_EQ(42, prefs_.GetInteger(kIntPref));
    EXPECT_TRUE(ContainsSharedPreference());
  }
  RunPostedTasks();
  EXPECT_EQ(42, prefs_.GetInteger(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesLong) {
  // Larger than an int, to check that it is stored with SetInt64().
  constexpr int64_t kValue = 1LL << 40;
  shared_prefs_.WriteLong(kSharedPreferenceKey, kValue);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kLongPref,
                     SharedPreferenceType::kLong);
    EXPECT_EQ(kValue, prefs_.GetInt64(kLongPref));
    EXPECT_TRUE(ContainsSharedPreference());
  }
  RunPostedTasks();
  EXPECT_EQ(kValue, prefs_.GetInt64(kLongPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesString) {
  shared_prefs_.WriteString(kSharedPreferenceKey, "value");

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kStringPref,
                     SharedPreferenceType::kString);
    EXPECT_EQ("value", prefs_.GetString(kStringPref));
    EXPECT_TRUE(ContainsSharedPreference());
  }
  RunPostedTasks();
  EXPECT_EQ("value", prefs_.GetString(kStringPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, DoesNotCopyDefaultValue) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 0);

  // Reading the pref already returns the default, so the key is cleared
  // without copying.
  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref,
                     SharedPreferenceType::kInt);
  }
  RunPostedTasks();
  EXPECT_FALSE(prefs_.HasPrefPath(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, CopiesDefaultValueIfRequested) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 0);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref, SharedPreferenceType::kInt,
                     /*copy_default_value=*/true);
    EXPECT_TRUE(prefs_.HasPrefPath(kIntPref));
    EXPECT_EQ(0, prefs_.GetInteger(kIntPref));
    EXPECT_TRUE(ContainsSharedPreference());
  }
  RunPostedTasks();
  EXPECT_TRUE(prefs_.HasPrefPath(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, IgnoresOtherProfiles) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  {
    SharedPreferencesMigrator migrator(&prefs_, other_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref,
                     SharedPreferenceType::kInt);
  }
  RunPostedTasks();
  EXPECT_FALSE(prefs_.HasPrefPath(kIntPref));
  EXPECT_TRUE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, DoesNothingWithoutKey) {
  SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
  migrator.Migrate(kSharedPreferenceKey, kIntPref, SharedPreferenceType::kInt);
  EXPECT_FALSE(prefs_.HasPrefPath(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, ClearsKeyIfUserValueExists) {
  prefs_.SetInteger(kIntPref, 7);
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref,
                     SharedPreferenceType::kInt);
  }
  RunPostedTasks();
  EXPECT_EQ(7, prefs_.GetInteger(kIntPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, OverwritesUserValueIfRequested) {
  prefs_.SetBoolean(kBooleanPref, false);
  shared_prefs_.WriteBoolean(kSharedPreferenceKey, true);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kBooleanPref,
                     SharedPreferenceType::kBoolean,
                     /*copy_default_value=*/false,
                     /*overwrite_existing=*/true);
  }
  RunPostedTasks();
  EXPECT_TRUE(prefs_.GetBoolean(kBooleanPref));
  EXPECT_FALSE(ContainsSharedPreference());

  // A value equal to the default clears the user value.
  shared_prefs_.WriteBoolean(kSharedPreferenceKey, false);
  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kBooleanPref,
                     SharedPreferenceType::kBoolean,
                     /*copy_default_value=*/false,
                     /*overwrite_existing=*/true);
  }
  RunPostedTasks();
  EXPECT_FALSE(prefs_.HasPrefPath(kBooleanPref));
  EXPECT_FALSE(ContainsSharedPreference());

  // Or copies it, if requested.
  prefs_.SetBoolean(kBooleanPref, true);
  shared_prefs_.WriteBoolean(kSharedPreferenceKey, false);
  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kBooleanPref,
                     SharedPreferenceType::kBoolean,
                     /*copy_default_value=*/true,
                     /*overwrite_existing=*/true);
  }
  RunPostedTasks();
  EXPECT_TRUE(prefs_.HasPrefPath(kBooleanPref));
  EXPECT_FALSE(prefs_.GetBoolean(kBooleanPref));
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, KeepsKeyIfReadOnly) {
  // Read-only prefs aren't written, so the value is copied but the key is kept.
  prefs_.user_prefs_store()->set_read_only(true);
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref,
                     SharedPreferenceType::kInt);
  }
  RunPostedTasks();
  EXPECT_EQ(42, prefs_.GetInteger(kIntPref));
  EXPECT_TRUE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesWhenManaged) {
  // A managed value doesn't mean the SharedPreferences value was copied.
  prefs_.SetManagedPref(kIntPref, base::Value(7));
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref,
                     SharedPreferenceType::kInt);
    EXPECT_EQ(42, prefs_.GetUserPrefValue(kIntPref)->GetInt());
    EXPECT_TRUE(ContainsSharedPreference());
  }
  RunPostedTasks();
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, KeepsKeyUntilWritten) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref,
                     SharedPreferenceType::kInt);
  }
  // The write's reply hasn't run yet.
  EXPECT_TRUE(ContainsSharedPreference());

  RunPostedTasks();
  EXPECT_FALSE(ContainsSharedPreference());
}

TEST_F(SharedPreferencesMigratorAndroidTest, ClearPrefAfterWriteIsNotUndone) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);
  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref,
                     SharedPreferenceType::kInt);
  }
  RunPostedTasks();

  // A feature clears the pref, and the next launch must not copy it back.
  prefs_.ClearPref(kIntPref);
  SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
  migrator.Migrate(kSharedPreferenceKey, kIntPref, SharedPreferenceType::kInt);
  EXPECT_FALSE(prefs_.HasPrefPath(kIntPref));
}

TEST_F(SharedPreferencesMigratorAndroidTest, CopiesAgainIfNotWritten) {
  shared_prefs_.WriteInt(kSharedPreferenceKey, 42);
  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.Migrate(kSharedPreferenceKey, kIntPref,
                     SharedPreferenceType::kInt);
    // Simulates Chrome exiting before the write, losing the copy.
    prefs_.ClearPref(kIntPref);
  }
  // Don't run the write's reply, so the key is kept.
  EXPECT_TRUE(ContainsSharedPreference());

  SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
  migrator.Migrate(kSharedPreferenceKey, kIntPref, SharedPreferenceType::kInt);
  EXPECT_EQ(42, prefs_.GetInteger(kIntPref));
}

TEST_F(SharedPreferencesMigratorAndroidTest, MigratesPrefixToDict) {
  shared_prefs_.WriteLong(base::StrCat({kSharedPreferencePrefix, "a.b"}), 5);
  shared_prefs_.WriteLong(base::StrCat({kSharedPreferencePrefix, "c"}), 0);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.MigratePrefixToDict(kSharedPreferencePrefix, kDictPref,
                                 SharedPreferenceType::kLong);
  }
  RunPostedTasks();
  // Keys with dots aren't split into paths, and default values are copied.
  const base::DictValue& dict = prefs_.GetDict(kDictPref);
  EXPECT_EQ(2u, dict.size());
  EXPECT_EQ(5, base::ValueToInt64(dict.Find("a.b")));
  EXPECT_EQ(0, base::ValueToInt64(dict.Find("c")));
  EXPECT_TRUE(
      shared_prefs_.ReadKeysWithPrefix(kSharedPreferencePrefix).empty());
}

TEST_F(SharedPreferencesMigratorAndroidTest,
       PrefixClearsKeysIfUserValueExists) {
  prefs_.SetDict(kDictPref, base::DictValue().Set("a", 7));
  shared_prefs_.WriteInt(base::StrCat({kSharedPreferencePrefix, "b"}), 42);

  {
    SharedPreferencesMigrator migrator(&prefs_, initial_profile_path_);
    migrator.MigratePrefixToDict(kSharedPreferencePrefix, kDictPref,
                                 SharedPreferenceType::kInt);
  }
  RunPostedTasks();
  EXPECT_EQ(base::DictValue().Set("a", 7), prefs_.GetDict(kDictPref));
  EXPECT_TRUE(
      shared_prefs_.ReadKeysWithPrefix(kSharedPreferencePrefix).empty());
}

TEST_F(SharedPreferencesMigratorAndroidTest, PrefixIgnoresOtherProfiles) {
  shared_prefs_.WriteInt(base::StrCat({kSharedPreferencePrefix, "b"}), 42);

  {
    SharedPreferencesMigrator migrator(&prefs_, other_profile_path_);
    migrator.MigratePrefixToDict(kSharedPreferencePrefix, kDictPref,
                                 SharedPreferenceType::kInt);
  }
  RunPostedTasks();
  EXPECT_FALSE(prefs_.GetUserPrefValue(kDictPref));
  EXPECT_EQ(1u,
            shared_prefs_.ReadKeysWithPrefix(kSharedPreferencePrefix).size());
}

}  // namespace
}  // namespace android::shared_preferences
