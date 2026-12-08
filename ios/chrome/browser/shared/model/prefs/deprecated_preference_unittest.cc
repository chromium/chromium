// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/shared/model/prefs/deprecated_preference.h"

#include <array>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/i18n/language_tag.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/platform_test.h"

namespace {

// Represents the preferences used for tests.
constexpr auto kPreferences = std::to_array<DeprecatedPreference>({
    {
        .kind = PreferenceKind::kBoolean,
        .name = "preference.boolean",
    },
    {
        .kind = PreferenceKind::kInteger,
        .name = "preference.integer",
    },
    {
        .kind = PreferenceKind::kDouble,
        .name = "preference.double",
    },
    {
        .kind = PreferenceKind::kString,
        .name = "preference.string",
    },
    {
        .kind = PreferenceKind::kFilePath,
        .name = "preference.file_path",
    },
    {
        .kind = PreferenceKind::kLanguageTag,
        .name = "preference.language_tag",
    },
    {
        .kind = PreferenceKind::kList,
        .name = "preference.list",
    },
    {
        .kind = PreferenceKind::kDict,
        .name = "preference.dict",
    },
    {
        .kind = PreferenceKind::kInt64,
        .name = "preference.int64",
    },
    {
        .kind = PreferenceKind::kUint64,
        .name = "preference.uint64",
    },
    {
        .kind = PreferenceKind::kTime,
        .name = "preference.time",
    },
    {
        .kind = PreferenceKind::kTimeDelta,
        .name = "preference.time_delta",
    },
});

// Represents the deprecated preferences used for tests.
constexpr auto kDeprecatedPrefs = std::to_array<DeprecatedPreference>({
    {
        .kind = PreferenceKind::kBoolean,
        .name = "deprecated.boolean",
    },
    {
        .kind = PreferenceKind::kInteger,
        .name = "deprecated.integer",
        .rename_to = "preference.integer",
    },
    {
        .kind = PreferenceKind::kDouble,
        .name = "deprecated.double",
    },
    {
        .kind = PreferenceKind::kString,
        .name = "deprecated.string",
        .rename_to = "preference.string",
    },
    {
        .kind = PreferenceKind::kFilePath,
        .name = "deprecated.file_path",
    },
    {
        .kind = PreferenceKind::kLanguageTag,
        .name = "deprecated.language_tag",
    },
    {
        .kind = PreferenceKind::kList,
        .name = "deprecated.list",
    },
    {
        .kind = PreferenceKind::kDict,
        .name = "deprecated.dict",
    },
    {
        .kind = PreferenceKind::kInt64,
        .name = "deprecated.int64",
    },
    {
        .kind = PreferenceKind::kUint64,
        .name = "deprecated.uint64",
    },
    {
        .kind = PreferenceKind::kTime,
        .name = "deprecated.time",
        .rename_to = "preference.time",
    },
    {
        .kind = PreferenceKind::kTimeDelta,
        .name = "deprecated.time_delta",
    },
});

// Sets value for `deprecated_pref` to a non-default value in `service`.
void SetPreferenceToNonDefaultValue(
    PrefService* service,
    const DeprecatedPreference& deprecated_pref) {
  switch (deprecated_pref.kind) {
    case PreferenceKind::kBoolean:
      service->SetBoolean(deprecated_pref.name, true);
      break;
    case PreferenceKind::kInteger:
      service->SetInteger(deprecated_pref.name, 1);
      break;
    case PreferenceKind::kDouble:
      service->SetDouble(deprecated_pref.name, 1.0);
      break;
    case PreferenceKind::kString:
      service->SetString(deprecated_pref.name, "non-default");
      break;
    case PreferenceKind::kFilePath:
      service->SetFilePath(
          deprecated_pref.name,
          base::FilePath(FILE_PATH_LITERAL("/non/default/path")));
      break;
    case PreferenceKind::kLanguageTag:
      service->SetLanguageTag(deprecated_pref.name,
                              base::i18n::GetKnownLanguageTag("en"));
      break;
    case PreferenceKind::kList:
      service->SetList(deprecated_pref.name, base::ListValue().Append(1));
      break;
    case PreferenceKind::kDict:
      service->SetDict(deprecated_pref.name, base::DictValue().Set("key", 1));
      break;
    case PreferenceKind::kInt64:
      service->SetInt64(deprecated_pref.name, 1);
      break;
    case PreferenceKind::kUint64:
      service->SetUint64(deprecated_pref.name, 1);
      break;
    case PreferenceKind::kTime:
      service->SetTime(deprecated_pref.name, base::Time::Now());
      break;
    case PreferenceKind::kTimeDelta:
      service->SetTimeDelta(deprecated_pref.name, base::Seconds(10));
      break;
  }
}

}  // namespace

class DeprecatedPreferenceTest : public PlatformTest {
 public:
  DeprecatedPreferenceTest() {
    RegisterDeprecatedPreferences(pref_registry(), kPreferences);
  }

  PrefService* pref_service() { return &pref_service_; }
  PrefRegistrySimple* pref_registry() { return pref_service_.registry(); }

 private:
  TestingPrefServiceSimple pref_service_;
};

// Check that RegisterDeprecatedPreferences() correctly register the prefs.
TEST_F(DeprecatedPreferenceTest, Register) {
  for (const auto& deprecated_pref : kDeprecatedPrefs) {
    ASSERT_FALSE(pref_service()->FindPreference(deprecated_pref.name));
    if (!deprecated_pref.rename_to.empty()) {
      ASSERT_TRUE(pref_service()->FindPreference(deprecated_pref.rename_to));
    }
  }

  // Register all deprecated preferences.
  RegisterDeprecatedPreferences(pref_registry(), kDeprecatedPrefs);
  for (const auto& deprecated_pref : kDeprecatedPrefs) {
    EXPECT_TRUE(pref_service()->FindPreference(deprecated_pref.name));
  }
}

// Check that MigrateAndClearDeprecatedPreferences() correctly migrate if
// necessary and then clear the prefs.
TEST_F(DeprecatedPreferenceTest, MigrateAndClear) {
  // Register all deprecated preferences.
  RegisterDeprecatedPreferences(pref_registry(), kDeprecatedPrefs);

  // For all deprecated preferences, set them with a non-default value.
  for (const auto& deprecated_pref : kDeprecatedPrefs) {
    SetPreferenceToNonDefaultValue(pref_service(), deprecated_pref);
    const PrefService::Preference* preference =
        pref_service()->FindPreference(deprecated_pref.name);

    ASSERT_TRUE(preference);
    ASSERT_FALSE(preference->IsDefaultValue());

    if (!deprecated_pref.rename_to.empty()) {
      const PrefService::Preference* new_preference =
          pref_service()->FindPreference(deprecated_pref.rename_to);

      ASSERT_TRUE(new_preference);
      ASSERT_TRUE(new_preference->IsDefaultValue());
    }
  }

  // Migrate and clear the preference, and check that the value was migrated.
  MigrateAndClearDeprecatedPreferences(pref_service(), kDeprecatedPrefs);
  for (const auto& deprecated_pref : kDeprecatedPrefs) {
    const PrefService::Preference* preference =
        pref_service()->FindPreference(deprecated_pref.name);

    ASSERT_TRUE(preference);
    EXPECT_TRUE(preference->IsDefaultValue());

    // If the preference is renamed, then the value should have been migrated.
    if (!deprecated_pref.rename_to.empty()) {
      const PrefService::Preference* new_preference =
          pref_service()->FindPreference(deprecated_pref.rename_to);

      ASSERT_TRUE(new_preference);
      EXPECT_FALSE(new_preference->IsDefaultValue());
    }
  }
}

// Check that MigrateAndClearDeprecatedPreferences() does not overwrite
// the new preference if it is already set.
TEST_F(DeprecatedPreferenceTest, MigrateAndClear_NoOverwriteNewPreference) {
  // Register all deprecated preferences.
  RegisterDeprecatedPreferences(pref_registry(), kDeprecatedPrefs);

  // For all deprecated preferences, set them with a non-default value.
  for (const auto& deprecated_pref : kDeprecatedPrefs) {
    SetPreferenceToNonDefaultValue(pref_service(), deprecated_pref);
    const PrefService::Preference* preference =
        pref_service()->FindPreference(deprecated_pref.name);

    ASSERT_TRUE(preference);
    ASSERT_FALSE(preference->IsDefaultValue());

    if (!deprecated_pref.rename_to.empty()) {
      const PrefService::Preference* new_preference =
          pref_service()->FindPreference(deprecated_pref.rename_to);

      ASSERT_TRUE(new_preference);
      ASSERT_TRUE(new_preference->IsDefaultValue());
    }
  }

  // Set the new preferences to known values, so that we can check they have
  // not been overwritten.
  const int kKnownInteger = 17;
  const char kKnownString[] = "known-string";
  const base::Time kKnownTime = base::Time::Now() + base::Days(10);

  pref_service()->SetInteger("preference.integer", kKnownInteger);
  pref_service()->SetString("preference.string", kKnownString);
  pref_service()->SetTime("preference.time", kKnownTime);

  // Migrate the preference, and check that the known values have not been
  // overwritten.
  MigrateAndClearDeprecatedPreferences(pref_service(), kDeprecatedPrefs);

  EXPECT_EQ(pref_service()->GetInteger("preference.integer"), kKnownInteger);
  EXPECT_EQ(pref_service()->GetString("preference.string"), kKnownString);
  EXPECT_EQ(pref_service()->GetTime("preference.time"), kKnownTime);
}

// Check that MigrateAndClearDeprecatedPreferences() does not fail if the
// preference already has been cleared.
TEST_F(DeprecatedPreferenceTest, MigrateAndClear_IsNoOpIfAlreadyCleared) {
  // Register all deprecated preferences.
  RegisterDeprecatedPreferences(pref_registry(), kDeprecatedPrefs);
  for (const auto& deprecated_pref : kPreferences) {
    SetPreferenceToNonDefaultValue(pref_service(), deprecated_pref);

    const PrefService::Preference* preference =
        pref_service()->FindPreference(deprecated_pref.name);

    ASSERT_TRUE(preference);
    ASSERT_FALSE(preference->IsDefaultValue());
  }

  // Migrate the preference and check that the preference are still cleared.
  MigrateAndClearDeprecatedPreferences(pref_service(), kDeprecatedPrefs);
  for (const auto& deprecated_pref : kDeprecatedPrefs) {
    const PrefService::Preference* preference =
        pref_service()->FindPreference(deprecated_pref.name);

    ASSERT_TRUE(preference);
    ASSERT_TRUE(preference->IsDefaultValue());

    if (!deprecated_pref.rename_to.empty()) {
      const PrefService::Preference* new_preference =
          pref_service()->FindPreference(deprecated_pref.rename_to);

      ASSERT_TRUE(new_preference);
      ASSERT_FALSE(new_preference->IsDefaultValue());
    }
  }

  // Check that the non-deprecated preferences have been left untouched.
  for (const auto& deprecated_pref : kPreferences) {
    const PrefService::Preference* preference =
        pref_service()->FindPreference(deprecated_pref.name);

    ASSERT_TRUE(preference);
    ASSERT_FALSE(preference->IsDefaultValue());
  }
}
