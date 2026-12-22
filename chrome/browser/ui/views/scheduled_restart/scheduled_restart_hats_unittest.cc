// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/scheduled_restart/scheduled_restart_hats.h"

#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/json/values_util.h"
#include "base/metrics/field_trial.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/lifetime/scheduled_restart_manager.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace scheduled_restart {
namespace {

base::DictValue MakeValidStringData() {
  base::DictValue string_data;
  for (std::string_view field : kHatsScheduledRestartStringFields) {
    string_data.Set(field, "test_value");
  }
  return string_data;
}

class ScheduledRestartHatsTest : public testing::Test {
 protected:
  ScheduledRestartHatsTest() {
    ScheduledRestartManager::RegisterLocalStatePrefs(local_state_.registry());
  }

  void SetPendingSurvey(base::Time timestamp,
                        base::DictValue string_data = MakeValidStringData()) {
    local_state_.SetDict(prefs::kScheduledRestartHatsPendingSurvey,
                         base::DictValue()
                             .Set(kHatsScheduledRestartPendingTimestampKey,
                                  base::TimeToValue(timestamp))
                             .Set(kHatsScheduledRestartPendingStringDataKey,
                                  std::move(string_data)));
  }

  const base::DictValue& pending_survey() const {
    return local_state_.GetDict(prefs::kScheduledRestartHatsPendingSurvey);
  }

  base::test::ScopedFeatureList feature_list_{
      {features::kScheduledRestart,
       features::kHappinessTrackingSurveysForDesktopScheduledRestart},
      {}};
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple local_state_;
};

TEST_F(ScheduledRestartHatsTest, FeatureDisabledReturnsFalse) {
  SetPendingSurvey(base::Time::Now());

  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(
        features::kHappinessTrackingSurveysForDesktopScheduledRestart);
    EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));
  }

  // ScheduledRestartBubbleController only launches pending surveys when
  // kScheduledRestart is enabled, so rolling back kScheduledRestart must not
  // report an active pending survey.
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(features::kScheduledRestart);
    EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));
  }
}

TEST_F(ScheduledRestartHatsTest, EmptyDictReturnsFalse) {
  EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));
}

TEST_F(ScheduledRestartHatsTest, MissingOrInvalidTimestampReturnsFalse) {
  local_state_.SetDict(
      prefs::kScheduledRestartHatsPendingSurvey,
      base::DictValue().Set(kHatsScheduledRestartPendingIncognitoKey, true));
  EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));

  local_state_.SetDict(
      prefs::kScheduledRestartHatsPendingSurvey,
      base::DictValue().Set(kHatsScheduledRestartPendingTimestampKey,
                            "not-a-timestamp"));
  EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));
}

TEST_F(ScheduledRestartHatsTest, FutureTimestampReturnsFalse) {
  SetPendingSurvey(base::Time::Now() + base::Seconds(1));
  EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));
}

TEST_F(ScheduledRestartHatsTest, ExpiredAfterTenMinutesReturnsFalse) {
  SetPendingSurvey(base::Time::Now());
  const base::DictValue persisted = pending_survey().Clone();
  task_environment_.FastForwardBy(base::Minutes(10) + base::Seconds(1));
  EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));

  // An expired survey is reported as inactive but left in place, unlike
  // MaybeLaunchPendingHatsSurvey(), which clears it.
  EXPECT_EQ(pending_survey(), persisted);
}

TEST_F(ScheduledRestartHatsTest, MissingOrMalformedStringDataReturnsFalse) {
  // Missing string_data dictionary entirely.
  local_state_.SetDict(
      prefs::kScheduledRestartHatsPendingSurvey,
      base::DictValue().Set(kHatsScheduledRestartPendingTimestampKey,
                            base::TimeToValue(base::Time::Now())));
  EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));

  // Missing one required registered PSD field (for example, after a cross-
  // version schema change).
  base::DictValue incomplete = MakeValidStringData();
  incomplete.Remove(kHatsScheduledRestartStringFields.front());
  SetPendingSurvey(base::Time::Now(), std::move(incomplete));
  EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));

  // A required PSD field persisted with a non-string value.
  base::DictValue wrong_type = MakeValidStringData();
  wrong_type.Set(kHatsScheduledRestartStringFields.front(), 123);
  SetPendingSurvey(base::Time::Now(), std::move(wrong_type));
  EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));
}

TEST_F(ScheduledRestartHatsTest, ActiveWithinTenMinutesReturnsTrueReadOnly) {
  SetPendingSurvey(base::Time::Now());
  const base::DictValue persisted = pending_survey().Clone();
  EXPECT_TRUE(HasActivePendingHatsSurvey(local_state_));

  // Boundary at exactly 10 minutes remains active.
  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_TRUE(HasActivePendingHatsSurvey(local_state_));

  // The check leaves the pending survey untouched so
  // MaybeLaunchPendingHatsSurvey() can still consume it after session restore.
  EXPECT_EQ(pending_survey(), persisted);
}

// A startup with no pending survey must not activate the HaTS field trial,
// since that would count clients with nothing to launch toward the experiment.
TEST_F(ScheduledRestartHatsTest, NoPendingSurveyDoesNotActivateHatsFieldTrial) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kHappinessTrackingSurveysForDesktopScheduledRestart,
      {{"probability", "1"}});
  base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
      features::kHappinessTrackingSurveysForDesktopScheduledRestart);
  ASSERT_TRUE(trial);

  EXPECT_FALSE(HasActivePendingHatsSurvey(local_state_));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // A pending survey depends on the feature state, so checking it does
  // activate the trial.
  SetPendingSurvey(base::Time::Now());
  EXPECT_TRUE(HasActivePendingHatsSurvey(local_state_));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

}  // namespace
}  // namespace scheduled_restart
