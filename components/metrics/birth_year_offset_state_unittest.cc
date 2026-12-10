// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/birth_year_offset_state.h"

#include "components/metrics/metrics_pref_names.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {
namespace {

class BirthYearOffsetStateTest : public testing::Test {
 public:
  BirthYearOffsetStateTest() {
    BirthYearOffsetState::RegisterPrefs(prefs_.registry());
  }

 protected:
  int GetOffset() const {
    return prefs_.GetInteger(prefs::kMetricsUserDemographicsBirthYearOffset);
  }

  void SetOffset(int offset) {
    prefs_.SetInteger(prefs::kMetricsUserDemographicsBirthYearOffset, offset);
  }

  TestingPrefServiceSimple prefs_;
};

TEST_F(BirthYearOffsetStateTest, RegisterPrefsDefaultsToUnset) {
  EXPECT_EQ(GetOffset(), BirthYearOffsetState::kUnsetValue);
  EXPECT_FALSE(
      prefs_.HasPrefPath(prefs::kMetricsUserDemographicsBirthYearOffset));
}

TEST_F(BirthYearOffsetStateTest, DisabledStateIsNoOp) {
  BirthYearOffsetState state(&prefs_, /*enabled=*/false);

  EXPECT_FALSE(state.EnsureOffset());
  EXPECT_FALSE(state.OnClientIdBackupRecovered());
  EXPECT_FALSE(state.OnNewClientIdCreated(/*clear_suppression=*/true));
  state.OnMetricsIdsReset(/*had_prior_client_id=*/true);

  EXPECT_EQ(GetOffset(), BirthYearOffsetState::kUnsetValue);
  EXPECT_FALSE(
      prefs_.HasPrefPath(prefs::kMetricsUserDemographicsBirthYearOffset));
}

TEST_F(BirthYearOffsetStateTest, EnsureOffsetGeneratesOnceAndIsIdempotent) {
  BirthYearOffsetState state(&prefs_, /*enabled=*/true);

  EXPECT_TRUE(state.EnsureOffset());
  const int offset = GetOffset();
  EXPECT_GE(offset, -BirthYearOffsetState::kRange);
  EXPECT_LE(offset, BirthYearOffsetState::kRange);

  EXPECT_FALSE(state.EnsureOffset());
  EXPECT_EQ(GetOffset(), offset);
}

TEST_F(BirthYearOffsetStateTest, EnsureOffsetPreservesUnavailableSentinel) {
  SetOffset(BirthYearOffsetState::kUnavailableValue);
  BirthYearOffsetState state(&prefs_, /*enabled=*/true);

  EXPECT_FALSE(state.EnsureOffset());
  EXPECT_EQ(GetOffset(), BirthYearOffsetState::kUnavailableValue);
}

TEST_F(BirthYearOffsetStateTest, OnClientIdBackupRecoveredMarksUnavailable) {
  SetOffset(1);
  BirthYearOffsetState state(&prefs_, /*enabled=*/true);

  EXPECT_TRUE(state.OnClientIdBackupRecovered());
  EXPECT_EQ(GetOffset(), BirthYearOffsetState::kUnavailableValue);
}

TEST_F(BirthYearOffsetStateTest, OnNewClientIdCreatedClearsSuppressionWhenSet) {
  SetOffset(BirthYearOffsetState::kUnavailableValue);
  BirthYearOffsetState state(&prefs_, /*enabled=*/true);

  EXPECT_FALSE(state.OnNewClientIdCreated(/*clear_suppression=*/false));
  EXPECT_EQ(GetOffset(), BirthYearOffsetState::kUnavailableValue);

  EXPECT_TRUE(state.OnNewClientIdCreated(/*clear_suppression=*/true));
  const int offset = GetOffset();
  EXPECT_GE(offset, -BirthYearOffsetState::kRange);
  EXPECT_LE(offset, BirthYearOffsetState::kRange);
}

TEST_F(BirthYearOffsetStateTest, OnNewClientIdCreatedPreservesExistingOffset) {
  SetOffset(-2);
  BirthYearOffsetState state(&prefs_, /*enabled=*/true);

  EXPECT_FALSE(state.OnNewClientIdCreated(/*clear_suppression=*/true));
  EXPECT_EQ(GetOffset(), -2);
}

TEST_F(BirthYearOffsetStateTest, OnMetricsIdsResetSuppressesOnlyUnsetWithId) {
  BirthYearOffsetState state(&prefs_, /*enabled=*/true);

  // No prior client ID: leave unset.
  state.OnMetricsIdsReset(/*had_prior_client_id=*/false);
  EXPECT_EQ(GetOffset(), BirthYearOffsetState::kUnsetValue);

  // Prior client ID with unset offset: mark unavailable.
  state.OnMetricsIdsReset(/*had_prior_client_id=*/true);
  EXPECT_EQ(GetOffset(), BirthYearOffsetState::kUnavailableValue);

  // Prior client ID with valid offset: preserve existing offset.
  SetOffset(2);
  state.OnMetricsIdsReset(/*had_prior_client_id=*/true);
  EXPECT_EQ(GetOffset(), 2);
}

}  // namespace
}  // namespace metrics
