// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/search_engine_choice/choice_completion_metadata_store.h"

#include <optional>
#include <vector>

#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/regional_capabilities/program_settings.h"
#include "components/search_engines/search_engines_pref_names.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace search_engines {

class ChoiceCompletionMetadataStoreTest : public ::testing::Test {
 public:
  ChoiceCompletionMetadataStoreTest() {
    ChoiceCompletionMetadataStore::RegisterProfilePrefs(
        pref_service_.registry());
  }

  ~ChoiceCompletionMetadataStoreTest() override = default;

  PrefService* pref_service() { return &pref_service_; }
  ChoiceCompletionMetadataStore& store() { return store_; }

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
  ChoiceCompletionMetadataListOrError absent_metadata =
      store().GetAllMetadata();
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

  ChoiceCompletionMetadataListOrError valid_metadata = store().GetAllMetadata();
  ASSERT_TRUE(valid_metadata.has_value());
  ASSERT_EQ(valid_metadata->size(), 1u);
  EXPECT_EQ(
      valid_metadata->at(0).timestamp.ToDeltaSinceWindowsEpoch().InSeconds(),
      now.ToDeltaSinceWindowsEpoch().InSeconds());
  EXPECT_EQ(valid_metadata->at(0).version, version);
  EXPECT_EQ(valid_metadata->at(0).serialized_program, taiyaki_program);

  pref_service()->SetInteger(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram, -1);
  ChoiceCompletionMetadataListOrError invalid_metadata =
      store().GetAllMetadata();
  ASSERT_FALSE(invalid_metadata.has_value());
  EXPECT_EQ(invalid_metadata.error(),
            ChoiceCompletionMetadata::ParseError::kInvalidProgram);
}

TEST_F(ChoiceCompletionMetadataStoreTest, SetAllMetadata) {
  const ChoiceCompletionMetadata older_metadata{
      .timestamp = base::Time::Now() - base::Days(3),
      .version = base::Version("1.0.0.0"),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kTaiyaki),
  };
  const ChoiceCompletionMetadata newer_metadata{
      .timestamp = base::Time::Now() - base::Hours(1),
      .version = version_info::GetVersion(),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle),
  };
  const ChoiceCompletionMetadata middle_metadata{
      .timestamp = base::Time::Now() - base::Days(1),
      .version = base::Version("2.0.0.0"),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kDefault),
  };

  // Put the newest record in the middle so neither first-wins nor last-wins
  // selection passes.
  const std::vector<ChoiceCompletionMetadata> records = {
      older_metadata, newer_metadata, middle_metadata};
  store().SetAllMetadata(records);

  ChoiceCompletionMetadataListOrError persisted = store().GetAllMetadata();
  ASSERT_TRUE(persisted.has_value());
  ASSERT_EQ(persisted->size(), 1u);
  EXPECT_EQ(persisted->at(0).timestamp.ToDeltaSinceWindowsEpoch().InSeconds(),
            newer_metadata.timestamp.ToDeltaSinceWindowsEpoch().InSeconds());
  EXPECT_EQ(persisted->at(0).version, newer_metadata.version);
  EXPECT_EQ(persisted->at(0).serialized_program,
            newer_metadata.serialized_program);

  // Passing an empty span clears all completion metadata prefs.
  store().SetAllMetadata({});
  ChoiceCompletionMetadataListOrError cleared = store().GetAllMetadata();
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

}  // namespace search_engines
