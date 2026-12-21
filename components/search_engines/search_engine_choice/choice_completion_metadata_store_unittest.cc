// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/search_engine_choice/choice_completion_metadata_store.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/json/values_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/regional_capabilities/program_settings.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_switches.h"
#include "components/search_engines/search_engines_pref_names.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace search_engines {

namespace {

// Duplicated from choice_completion_metadata_store.cc to verify the persisted
// pref name without exposing it outside the store.
constexpr char kDefaultSearchProviderChoiceScreenCompletionMetadata[] =
    "default_search_provider.choice_screen_completion_metadata";

base::Time TruncateToSeconds(base::Time time) {
  return base::Time::FromDeltaSinceWindowsEpoch(
      base::Seconds(time.ToDeltaSinceWindowsEpoch().InSeconds()));
}

ChoiceCompletionMetadata MakeMetadata(regional_capabilities::Program program,
                                      std::string_view version,
                                      base::TimeDelta age) {
  return {
      .timestamp = TruncateToSeconds(base::Time::Now() - age),
      .version = base::Version(version),
      .serialized_program = regional_capabilities::SerializeProgram(program),
  };
}

testing::Matcher<const ChoiceCompletionMetadata&> MatchesMetadata(
    const ChoiceCompletionMetadata& expected) {
  return testing::AllOf(
      testing::Field(&ChoiceCompletionMetadata::serialized_program,
                     expected.serialized_program),
      testing::Field(&ChoiceCompletionMetadata::version, expected.version),
      testing::Field(&ChoiceCompletionMetadata::timestamp, expected.timestamp),
      testing::Field(&ChoiceCompletionMetadata::one_time_reminder_timestamp,
                     expected.one_time_reminder_timestamp),
      testing::Field(
          &ChoiceCompletionMetadata::last_recurring_reminder_timestamp,
          expected.last_recurring_reminder_timestamp));
}

}  // namespace

class ChoiceCompletionMetadataStoreTest : public ::testing::Test {
 public:
  ChoiceCompletionMetadataStoreTest() {
    ChoiceCompletionMetadataStore::RegisterProfilePrefs(
        pref_service_.registry());
  }

  ~ChoiceCompletionMetadataStoreTest() override = default;

  PrefService* pref_service() { return &pref_service_; }
  ChoiceCompletionMetadataStore& store() { return store_; }

  void SetLegacyCompletionPrefs(const ChoiceCompletionMetadata& metadata) {
    pref_service()->SetInt64(
        prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
        metadata.timestamp.ToDeltaSinceWindowsEpoch().InSeconds());
    pref_service()->SetString(
        prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
        metadata.version.GetString());
    pref_service()->SetInteger(
        prefs::kDefaultSearchProviderChoiceScreenCompletionProgram,
        metadata.serialized_program);
  }

 private:
  TestingPrefServiceSimple pref_service_;
  ChoiceCompletionMetadataStore store_{pref_service_};
};

TEST_F(ChoiceCompletionMetadataStoreTest, GetMetadataForProgram_Success) {
  const base::Time now = base::Time::Now();
  const base::Version version = version_info::GetVersion();

  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      now.ToDeltaSinceWindowsEpoch().InSeconds());
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
      version.GetString());
  pref_service()->SetInteger(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram,
      regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kTaiyaki));

  ChoiceCompletionMetadataOrError metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kTaiyaki));

  ASSERT_TRUE(metadata.has_value());
  EXPECT_EQ(metadata->timestamp.ToDeltaSinceWindowsEpoch().InSeconds(),
            now.ToDeltaSinceWindowsEpoch().InSeconds());
  EXPECT_EQ(metadata->version, version);
  EXPECT_EQ(metadata->serialized_program,
            regional_capabilities::SerializeProgram(
                regional_capabilities::Program::kTaiyaki));

  ChoiceCompletionMetadataOrError other_program_metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle));
  ASSERT_FALSE(other_program_metadata.has_value());
  EXPECT_EQ(other_program_metadata.error(),
            ChoiceCompletionMetadata::ParseError::kAbsent);

  // Also query a program that sorts before `kTaiyaki` so the lookup exercises
  // the comparator when `lower_bound()` does not reach `end()`.
  ChoiceCompletionMetadataOrError smaller_program_metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kDefault));
  ASSERT_FALSE(smaller_program_metadata.has_value());
  EXPECT_EQ(smaller_program_metadata.error(),
            ChoiceCompletionMetadata::ParseError::kAbsent);
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       GetMetadataForProgram_Success_Legacy) {
  const base::Time now = base::Time::Now();
  const base::Version version = version_info::GetVersion();

  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      now.ToDeltaSinceWindowsEpoch().InSeconds());
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
      version.GetString());

  ChoiceCompletionMetadataOrError metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle));

  ASSERT_TRUE(metadata.has_value());
  EXPECT_EQ(metadata->timestamp.ToDeltaSinceWindowsEpoch().InSeconds(),
            now.ToDeltaSinceWindowsEpoch().InSeconds());
  EXPECT_EQ(metadata->version, version);
  EXPECT_EQ(metadata->serialized_program,
            regional_capabilities::SerializeProgram(
                regional_capabilities::Program::kWaffle));
}

TEST_F(ChoiceCompletionMetadataStoreTest, GetMetadataForProgram_Error_Absent) {
  ChoiceCompletionMetadataOrError metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle));
  ASSERT_FALSE(metadata.has_value());
  EXPECT_EQ(metadata.error(), ChoiceCompletionMetadata::ParseError::kAbsent);
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       GetMetadataForProgram_Error_MissingVersion) {
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      base::Time::Now().ToDeltaSinceWindowsEpoch().InSeconds());

  ChoiceCompletionMetadataOrError metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle));
  ASSERT_FALSE(metadata.has_value());
  EXPECT_EQ(metadata.error(),
            ChoiceCompletionMetadata::ParseError::kMissingVersion);
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       GetMetadataForProgram_Error_InvalidVersion) {
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      base::Time::Now().ToDeltaSinceWindowsEpoch().InSeconds());
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion, "invalid");

  ChoiceCompletionMetadataOrError metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle));
  ASSERT_FALSE(metadata.has_value());
  EXPECT_EQ(metadata.error(),
            ChoiceCompletionMetadata::ParseError::kInvalidVersion);
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       GetMetadataForProgram_Error_MissingTimestamp) {
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
      version_info::GetVersion().GetString());
  ChoiceCompletionMetadataOrError metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle));
  ASSERT_FALSE(metadata.has_value());
  EXPECT_EQ(metadata.error(),
            ChoiceCompletionMetadata::ParseError::kMissingTimestamp);
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       GetMetadataForProgram_Error_NullTimestamp) {
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp, 0);
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
      version_info::GetVersion().GetString());
  ChoiceCompletionMetadataOrError metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle));
  ASSERT_FALSE(metadata.has_value());
  EXPECT_EQ(metadata.error(),
            ChoiceCompletionMetadata::ParseError::kNullTimestamp);
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       GetMetadataForProgram_Error_InvalidProgram) {
  const base::Time now = base::Time::Now();
  const base::Version version = version_info::GetVersion();

  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      now.ToDeltaSinceWindowsEpoch().InSeconds());
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
      version.GetString());
  pref_service()->SetInteger(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram, -1);

  ChoiceCompletionMetadataOrError metadata =
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle));
  ASSERT_FALSE(metadata.has_value());
  EXPECT_EQ(metadata.error(),
            ChoiceCompletionMetadata::ParseError::kInvalidProgram);
}

TEST_F(ChoiceCompletionMetadataStoreTest, GetAllMetadata) {
  ChoiceCompletionMetadataSetOrError absent_metadata = store().GetAllMetadata();
  ASSERT_FALSE(absent_metadata.has_value());
  EXPECT_EQ(absent_metadata.error(),
            ChoiceCompletionMetadata::ParseError::kAbsent);

  const base::Time now = base::Time::Now();
  const base::Version version = version_info::GetVersion();
  const int taiyaki_program = regional_capabilities::SerializeProgram(
      regional_capabilities::Program::kTaiyaki);
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      now.ToDeltaSinceWindowsEpoch().InSeconds());
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
      version.GetString());
  pref_service()->SetInteger(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram,
      taiyaki_program);

  ChoiceCompletionMetadataSetOrError valid_metadata = store().GetAllMetadata();
  ASSERT_TRUE(valid_metadata.has_value());
  ASSERT_EQ(valid_metadata->size(), 1u);
  const ChoiceCompletionMetadata& persisted_entry = *valid_metadata->begin();
  EXPECT_EQ(persisted_entry.timestamp.ToDeltaSinceWindowsEpoch().InSeconds(),
            now.ToDeltaSinceWindowsEpoch().InSeconds());
  EXPECT_EQ(persisted_entry.version, version);
  EXPECT_EQ(persisted_entry.serialized_program, taiyaki_program);

  pref_service()->SetInteger(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram, -1);
  ChoiceCompletionMetadataSetOrError invalid_metadata =
      store().GetAllMetadata();
  ASSERT_FALSE(invalid_metadata.has_value());
  EXPECT_EQ(invalid_metadata.error(),
            ChoiceCompletionMetadata::ParseError::kInvalidProgram);
}

TEST_F(ChoiceCompletionMetadataStoreTest, SetAllMetadata) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);

  // Assign the newest timestamp to the middle program in set order
  // (`kDefault` < `kTaiyaki` < `kWaffle`) so neither first-wins nor last-wins
  // selection passes.
  const ChoiceCompletionMetadata older_metadata{
      .timestamp = base::Time::Now() - base::Days(3),
      .version = base::Version("1.0.0.0"),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kDefault),
  };
  const ChoiceCompletionMetadata newer_metadata{
      .timestamp = base::Time::Now() - base::Hours(1),
      .version = version_info::GetVersion(),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kTaiyaki),
  };
  const ChoiceCompletionMetadata middle_metadata{
      .timestamp = base::Time::Now() - base::Days(1),
      .version = base::Version("2.0.0.0"),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle),
  };

  ASSERT_LT(older_metadata.serialized_program,
            newer_metadata.serialized_program);
  ASSERT_LT(newer_metadata.serialized_program,
            middle_metadata.serialized_program);
  const ChoiceCompletionMetadataSet records = {older_metadata, newer_metadata,
                                               middle_metadata};
  store().SetAllMetadata(records);

  ChoiceCompletionMetadataSetOrError persisted = store().GetAllMetadata();
  ASSERT_TRUE(persisted.has_value());
  ASSERT_EQ(persisted->size(), 1u);
  const ChoiceCompletionMetadata& persisted_entry = *persisted->begin();
  EXPECT_EQ(persisted_entry.timestamp.ToDeltaSinceWindowsEpoch().InSeconds(),
            newer_metadata.timestamp.ToDeltaSinceWindowsEpoch().InSeconds());
  EXPECT_EQ(persisted_entry.version, newer_metadata.version);
  EXPECT_EQ(persisted_entry.serialized_program,
            newer_metadata.serialized_program);

  // Passing an empty set clears all completion metadata prefs.
  store().SetAllMetadata({});
  ChoiceCompletionMetadataSetOrError cleared = store().GetAllMetadata();
  ASSERT_FALSE(cleared.has_value());
  EXPECT_EQ(cleared.error(), ChoiceCompletionMetadata::ParseError::kAbsent);
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram));
}

TEST_F(ChoiceCompletionMetadataStoreTest, GetCompletionTimestamp) {
  EXPECT_EQ(store().GetCompletionTimestamp(), std::nullopt);

  const base::Time now = base::Time::Now();
  store().SetMetadata({
      .timestamp = now,
      .version = version_info::GetVersion(),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle),
  });

  std::optional<base::Time> timestamp = store().GetCompletionTimestamp();
  ASSERT_TRUE(timestamp.has_value());
  EXPECT_EQ(timestamp->ToDeltaSinceWindowsEpoch().InSeconds(),
            now.ToDeltaSinceWindowsEpoch().InSeconds());
}

TEST_F(ChoiceCompletionMetadataStoreTest, GetLatestMetadata) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);

  ChoiceCompletionMetadataOrError absent = store().GetLatestMetadata();
  ASSERT_FALSE(absent.has_value());
  EXPECT_EQ(absent.error(), ChoiceCompletionMetadata::ParseError::kAbsent);

  const base::Time now = base::Time::Now();
  const base::Version version = version_info::GetVersion();
  const int taiyaki_program = regional_capabilities::SerializeProgram(
      regional_capabilities::Program::kTaiyaki);
  store().SetMetadata({
      .timestamp = now,
      .version = version,
      .serialized_program = taiyaki_program,
  });

  ChoiceCompletionMetadataOrError latest = store().GetLatestMetadata();
  ASSERT_TRUE(latest.has_value());
  EXPECT_EQ(latest->timestamp.ToDeltaSinceWindowsEpoch().InSeconds(),
            now.ToDeltaSinceWindowsEpoch().InSeconds());
  EXPECT_EQ(latest->version, version);
  EXPECT_EQ(latest->serialized_program, taiyaki_program);

  pref_service()->SetInteger(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram, -1);
  ChoiceCompletionMetadataOrError invalid = store().GetLatestMetadata();
  ASSERT_FALSE(invalid.has_value());
  EXPECT_EQ(invalid.error(),
            ChoiceCompletionMetadata::ParseError::kInvalidProgram);
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       RememberChoiceCompletions_LegacyFallbackAndLazyMigration) {
  const ChoiceCompletionMetadata waffle = MakeMetadata(
      regional_capabilities::Program::kWaffle, "1.0.0.0", base::Days(1));
  const ChoiceCompletionMetadata scone = MakeMetadata(
      regional_capabilities::Program::kScone, "2.0.0.0", base::Days(2));

  // Pre-existing legacy completion stored only in flat prefs.
  SetLegacyCompletionPrefs(waffle);

  base::test::ScopedFeatureList scoped_feature_list{
      switches::kRememberChoiceCompletionsInOtherRegions};

  EXPECT_THAT(store().GetMetadataForProgram(waffle.serialized_program),
              base::test::ValueIs(MatchesMetadata(waffle)));
  EXPECT_THAT(
      store().GetMetadataForProgram(scone.serialized_program),
      base::test::ErrorIs(ChoiceCompletionMetadata::ParseError::kAbsent));

  // Recording Scone lazily copies Waffle into the dictionary and dual-writes
  // Scone to legacy flat prefs.
  store().SetMetadata(scone);
  EXPECT_THAT(store().GetMetadataForProgram(waffle.serialized_program),
              base::test::ValueIs(MatchesMetadata(waffle)));
  EXPECT_THAT(store().GetMetadataForProgram(scone.serialized_program),
              base::test::ValueIs(MatchesMetadata(scone)));
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(testing::UnorderedElementsAre(
                  MatchesMetadata(waffle), MatchesMetadata(scone))));
  EXPECT_THAT(store().GetLatestMetadata(),
              base::test::ValueIs(MatchesMetadata(waffle)));
  EXPECT_EQ(store().GetCompletionTimestamp(), waffle.timestamp);
  EXPECT_EQ(pref_service()->GetInteger(
                prefs::kDefaultSearchProviderChoiceScreenCompletionProgram),
            scone.serialized_program);

  // Updating an existing program entry in the dictionary preserves other
  // programs' entries.
  const ChoiceCompletionMetadata updated_waffle = MakeMetadata(
      regional_capabilities::Program::kWaffle, "3.0.0.0", base::Hours(1));
  store().SetMetadata(updated_waffle);
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(testing::UnorderedElementsAre(
                  MatchesMetadata(updated_waffle), MatchesMetadata(scone))));
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       RememberChoiceCompletions_LazyMigrationEdgeCases) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kRememberChoiceCompletionsInOtherRegions};

  const ChoiceCompletionMetadata old_waffle = MakeMetadata(
      regional_capabilities::Program::kWaffle, "1.0.0.0", base::Days(3));
  const ChoiceCompletionMetadata new_waffle = MakeMetadata(
      regional_capabilities::Program::kWaffle, "2.0.0.0", base::Hours(1));

  // Same-program legacy entry is replaced by the new write.
  SetLegacyCompletionPrefs(old_waffle);
  store().SetMetadata(new_waffle);
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(
                  testing::UnorderedElementsAre(MatchesMetadata(new_waffle))));

  // Malformed legacy prefs with an empty dictionary are skipped on migration
  // and overwritten with the new completion.
  store().ClearAllMetadata();
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      old_waffle.timestamp.ToDeltaSinceWindowsEpoch().InSeconds());
  ASSERT_THAT(store().GetAllMetadata(),
              base::test::ErrorIs(
                  ChoiceCompletionMetadata::ParseError::kMissingVersion));
  const ChoiceCompletionMetadata scone = MakeMetadata(
      regional_capabilities::Program::kScone, "3.0.0.0", base::Days(1));
  store().SetMetadata(scone);
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(
                  testing::UnorderedElementsAre(MatchesMetadata(scone))));
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       RememberChoiceCompletions_DictIsAuthoritativeOverLegacy) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kRememberChoiceCompletionsInOtherRegions};

  const ChoiceCompletionMetadata waffle = MakeMetadata(
      regional_capabilities::Program::kWaffle, "1.0.0.0", base::Days(2));
  const ChoiceCompletionMetadata scone = MakeMetadata(
      regional_capabilities::Program::kScone, "2.0.0.0", base::Days(1));
  const ChoiceCompletionMetadata taiyaki = MakeMetadata(
      regional_capabilities::Program::kTaiyaki, "3.0.0.0", base::Hours(2));

  store().SetMetadata(waffle);
  // Diverge legacy prefs from the dictionary; reads and subsequent writes must
  // ignore legacy prefs once the dictionary is populated.
  SetLegacyCompletionPrefs(scone);
  EXPECT_THAT(
      store().GetMetadataForProgram(scone.serialized_program),
      base::test::ErrorIs(ChoiceCompletionMetadata::ParseError::kAbsent));
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(
                  testing::UnorderedElementsAre(MatchesMetadata(waffle))));

  store().SetMetadata(taiyaki);
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(testing::UnorderedElementsAre(
                  MatchesMetadata(waffle), MatchesMetadata(taiyaki))));
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       RememberChoiceCompletions_BulkSetAllMetadataAndReplacement) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kRememberChoiceCompletionsInOtherRegions};

  // Assign the newest timestamp to the middle program in set order
  // (`kTaiyaki` < `kWaffle` < `kScone`) so neither first-wins nor last-wins
  // selection passes for the legacy dual-write.
  const ChoiceCompletionMetadata taiyaki = MakeMetadata(
      regional_capabilities::Program::kTaiyaki, "1.0.0.0", base::Days(3));
  const ChoiceCompletionMetadata waffle = MakeMetadata(
      regional_capabilities::Program::kWaffle, "2.0.0.0", base::Hours(1));
  const ChoiceCompletionMetadata scone = MakeMetadata(
      regional_capabilities::Program::kScone, "3.0.0.0", base::Days(1));

  store().SetAllMetadata({taiyaki, waffle, scone});
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(testing::UnorderedElementsAre(
                  MatchesMetadata(taiyaki), MatchesMetadata(waffle),
                  MatchesMetadata(scone))));
  EXPECT_EQ(pref_service()->GetInteger(
                prefs::kDefaultSearchProviderChoiceScreenCompletionProgram),
            waffle.serialized_program);
  EXPECT_EQ(pref_service()->GetString(
                prefs::kDefaultSearchProviderChoiceScreenCompletionVersion),
            waffle.version.GetString());

  // Replacing with a different set removes previously stored programs.
  const ChoiceCompletionMetadata taiyaki_updated = MakeMetadata(
      regional_capabilities::Program::kTaiyaki, "4.0.0.0", base::Hours(2));
  store().SetAllMetadata({taiyaki_updated});
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(testing::UnorderedElementsAre(
                  MatchesMetadata(taiyaki_updated))));
  EXPECT_THAT(
      store().GetMetadataForProgram(waffle.serialized_program),
      base::test::ErrorIs(ChoiceCompletionMetadata::ParseError::kAbsent));

  // Passing an empty set clears both dictionary and legacy completion prefs.
  store().SetAllMetadata({});
  EXPECT_FALSE(pref_service()->HasPrefPath(
      kDefaultSearchProviderChoiceScreenCompletionMetadata));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram));
  EXPECT_THAT(
      store().GetAllMetadata(),
      base::test::ErrorIs(ChoiceCompletionMetadata::ParseError::kAbsent));
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       RememberChoiceCompletions_RollbackToLegacy) {
  const ChoiceCompletionMetadata waffle = MakeMetadata(
      regional_capabilities::Program::kWaffle, "1.0.0.0", base::Days(1));
  const ChoiceCompletionMetadata scone = MakeMetadata(
      regional_capabilities::Program::kScone, "2.0.0.0", base::Days(2));

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  store().SetMetadata(waffle);
  store().SetMetadata(scone);

  // Rolling back keeps the most recently written completion in legacy prefs.
  scoped_feature_list.Reset();
  scoped_feature_list.InitAndDisableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  EXPECT_THAT(store().GetMetadataForProgram(scone.serialized_program),
              base::test::ValueIs(MatchesMetadata(scone)));
  EXPECT_THAT(
      store().GetMetadataForProgram(waffle.serialized_program),
      base::test::ErrorIs(ChoiceCompletionMetadata::ParseError::kAbsent));
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       RememberChoiceCompletions_FlagDisabledWritesClearDict) {
  const ChoiceCompletionMetadata waffle = MakeMetadata(
      regional_capabilities::Program::kWaffle, "1.0.0.0", base::Days(1));
  const ChoiceCompletionMetadata scone = MakeMetadata(
      regional_capabilities::Program::kScone, "2.0.0.0", base::Days(2));
  const ChoiceCompletionMetadata taiyaki = MakeMetadata(
      regional_capabilities::Program::kTaiyaki, "3.0.0.0", base::Hours(2));

  base::test::ScopedFeatureList scoped_feature_list;

  // Non-empty `SetAllMetadata()` while disabled clears the dictionary pref and
  // persists only the newest record to legacy prefs.
  scoped_feature_list.InitAndEnableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  store().SetMetadata(waffle);
  ASSERT_TRUE(pref_service()->HasPrefPath(
      kDefaultSearchProviderChoiceScreenCompletionMetadata));
  scoped_feature_list.Reset();
  scoped_feature_list.InitAndDisableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  store().SetAllMetadata({scone, taiyaki});
  EXPECT_FALSE(pref_service()->HasPrefPath(
      kDefaultSearchProviderChoiceScreenCompletionMetadata));
  scoped_feature_list.Reset();
  scoped_feature_list.InitAndEnableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(
                  testing::UnorderedElementsAre(MatchesMetadata(taiyaki))));

  // `SetMetadata()` while disabled clears a populated dictionary pref so
  // re-enabling reads only the newly persisted legacy record.
  store().SetMetadata(waffle);
  ASSERT_TRUE(pref_service()->HasPrefPath(
      kDefaultSearchProviderChoiceScreenCompletionMetadata));
  scoped_feature_list.Reset();
  scoped_feature_list.InitAndDisableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  store().SetMetadata(scone);
  EXPECT_FALSE(pref_service()->HasPrefPath(
      kDefaultSearchProviderChoiceScreenCompletionMetadata));
  scoped_feature_list.Reset();
  scoped_feature_list.InitAndEnableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(
                  testing::UnorderedElementsAre(MatchesMetadata(scone))));

  // Clearing with an empty set while disabled clears both dictionary and legacy
  // prefs.
  store().SetMetadata(waffle);
  ASSERT_TRUE(pref_service()->HasPrefPath(
      kDefaultSearchProviderChoiceScreenCompletionMetadata));
  scoped_feature_list.Reset();
  scoped_feature_list.InitAndDisableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  store().SetAllMetadata({});
  EXPECT_FALSE(pref_service()->HasPrefPath(
      kDefaultSearchProviderChoiceScreenCompletionMetadata));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram));
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       RememberChoiceCompletions_DictParseErrors) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kRememberChoiceCompletionsInOtherRegions};
  const std::string valid_version = version_info::GetVersion().GetString();
  const base::Value valid_timestamp = base::TimeToValue(base::Time::Now());
  const int waffle_program = regional_capabilities::SerializeProgram(
      regional_capabilities::Program::kWaffle);
  const std::string waffle_key = base::NumberToString(waffle_program);
  const std::string scone_key =
      base::NumberToString(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kScone));

  struct ErrorCase {
    std::string label;
    base::DictValue dict;
    ChoiceCompletionMetadata::ParseError expected_error;
  };
  auto make_valid_entry = [&]() {
    return base::DictValue()
        .Set("version", valid_version)
        .Set("timestamp", valid_timestamp.Clone());
  };

  ErrorCase cases[] = {
      {"unknown_program_id", base::DictValue().Set("999", make_valid_entry()),
       ChoiceCompletionMetadata::ParseError::kInvalidProgram},
      {"non_numeric_key",
       base::DictValue().Set("not_a_number", make_valid_entry()),
       ChoiceCompletionMetadata::ParseError::kInvalidProgram},
      {"leading_plus_key",
       base::DictValue().Set("+" + waffle_key, make_valid_entry()),
       ChoiceCompletionMetadata::ParseError::kInvalidProgram},
      {"leading_zero_key",
       base::DictValue().Set("0" + waffle_key, make_valid_entry()),
       ChoiceCompletionMetadata::ParseError::kInvalidProgram},
      {"non_dict_entry", base::DictValue().Set(waffle_key, base::Value(42)),
       ChoiceCompletionMetadata::ParseError::kInvalidProgram},
      {"missing_version", base::DictValue().Set(waffle_key, base::DictValue()),
       ChoiceCompletionMetadata::ParseError::kMissingVersion},
      {"missing_timestamp",
       base::DictValue().Set(waffle_key,
                             base::DictValue().Set("version", valid_version)),
       ChoiceCompletionMetadata::ParseError::kMissingTimestamp},
      {"null_timestamp",
       base::DictValue().Set(
           waffle_key, make_valid_entry().Set("timestamp",
                                              base::TimeToValue(base::Time()))),
       ChoiceCompletionMetadata::ParseError::kNullTimestamp},
      {"non_int64_timestamp",
       base::DictValue().Set(waffle_key,
                             base::DictValue()
                                 .Set("version", valid_version)
                                 .Set("timestamp", "not_a_timestamp")),
       ChoiceCompletionMetadata::ParseError::kMissingTimestamp},
      {"valid_entry_with_malformed_sibling",
       base::DictValue()
           .Set(waffle_key, make_valid_entry())
           .Set(scone_key, base::Value(42)),
       ChoiceCompletionMetadata::ParseError::kInvalidProgram},
  };

  for (const ErrorCase& test_case : cases) {
    SCOPED_TRACE(test_case.label);
    pref_service()->SetDict(
        kDefaultSearchProviderChoiceScreenCompletionMetadata,
        test_case.dict.Clone());
    EXPECT_THAT(store().GetAllMetadata(),
                base::test::ErrorIs(test_case.expected_error));
    EXPECT_THAT(store().GetMetadataForProgram(waffle_program),
                base::test::ErrorIs(test_case.expected_error));
  }
}

TEST_F(ChoiceCompletionMetadataStoreTest,
       ReminderTimestampsRoundTripMigrationAndMalformedValues) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kRememberChoiceCompletionsInOtherRegions};

  // Lazy migration from legacy flat prefs preserves the prior record when
  // writing a record with a reminder timestamp, while unset reminder fields are
  // omitted from the serialized dictionary.
  const ChoiceCompletionMetadata legacy_waffle = MakeMetadata(
      regional_capabilities::Program::kWaffle, "1.0.0.0", base::Days(30));
  SetLegacyCompletionPrefs(legacy_waffle);

  ChoiceCompletionMetadata scone = MakeMetadata(
      regional_capabilities::Program::kScone, "1.0.0.0", base::Days(400));
  // The dictionary preserves subsecond precision, unlike the legacy pref.
  scone.timestamp += base::Microseconds(123);
  scone.one_time_reminder_timestamp = scone.timestamp + base::Days(14);
  store().SetMetadata(scone);

  const std::string scone_key =
      base::NumberToString(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kScone));
  const base::DictValue* scone_dict_after_set =
      pref_service()
          ->GetDict(kDefaultSearchProviderChoiceScreenCompletionMetadata)
          .FindDict(scone_key);
  ASSERT_TRUE(scone_dict_after_set);
  EXPECT_EQ(base::ValueToTime(scone_dict_after_set->Find("timestamp")),
            scone.timestamp);
  EXPECT_EQ(base::ValueToTime(
                scone_dict_after_set->Find("one_time_reminder_timestamp")),
            scone.one_time_reminder_timestamp);
  EXPECT_FALSE(
      scone_dict_after_set->contains("last_recurring_reminder_timestamp"));

  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(testing::UnorderedElementsAre(
                  MatchesMetadata(legacy_waffle), MatchesMetadata(scone))));

  // Round-trip both reminder slots via `SetAllMetadata()` (used by
  // cross-profile `ChoiceData` propagation).
  scone.last_recurring_reminder_timestamp = scone.timestamp + base::Days(365);
  store().SetAllMetadata({legacy_waffle, scone});
  EXPECT_THAT(
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kScone)),
      base::test::ValueIs(MatchesMetadata(scone)));

  // Nonnumeric or null ("0") optional reminder keys degrade cleanly
  // to `std::nullopt` without failing completion parsing.
  base::DictValue dict =
      pref_service()
          ->GetDict(kDefaultSearchProviderChoiceScreenCompletionMetadata)
          .Clone();
  base::DictValue* scone_dict = dict.FindDict(scone_key);
  ASSERT_TRUE(scone_dict);
  scone_dict->Set("one_time_reminder_timestamp", "not_a_timestamp");
  scone_dict->Set("last_recurring_reminder_timestamp",
                  base::TimeToValue(base::Time()));
  pref_service()->SetDict(kDefaultSearchProviderChoiceScreenCompletionMetadata,
                          std::move(dict));

  ChoiceCompletionMetadata expected_degraded = scone;
  expected_degraded.one_time_reminder_timestamp = std::nullopt;
  expected_degraded.last_recurring_reminder_timestamp = std::nullopt;
  EXPECT_THAT(
      store().GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kScone)),
      base::test::ValueIs(MatchesMetadata(expected_degraded)));

  // When `kRememberChoiceCompletionsInOtherRegions` is disabled, `SetMetadata`
  // clears the dict pref and drops optional reminder timestamps.
  scoped_feature_list.Reset();
  scoped_feature_list.InitAndDisableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  store().SetMetadata(scone);
  scoped_feature_list.Reset();
  scoped_feature_list.InitAndEnableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);
  expected_degraded.timestamp = TruncateToSeconds(scone.timestamp);
  EXPECT_THAT(store().GetAllMetadata(),
              base::test::ValueIs(testing::UnorderedElementsAre(
                  MatchesMetadata(expected_degraded))));
}

}  // namespace search_engines
