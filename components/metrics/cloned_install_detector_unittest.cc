// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/cloned_install_detector.h"

#include "base/callback_list.h"
#include "base/test/bind.h"
#include "base/time/time.h"
#include "components/metrics/machine_id_provider.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {

namespace {

const std::string kTestRawId = "test";
// Hashed machine id for |kTestRawId|.
const int kTestHashedId = 2216819;

}  // namespace

// TODO(jwd): Change these test to test the full flow and histogram outputs. It
// should also remove the need to make the test a friend of
// ClonedInstallDetector.
TEST(ClonedInstallDetectorTest, SaveId) {
  TestingPrefServiceSimple prefs;
  ClonedInstallDetector::RegisterPrefs(prefs.registry());

  ClonedInstallDetector detector;
  detector.SaveMachineId(&prefs, base::Time::Now(), kTestRawId);

  EXPECT_EQ(kTestHashedId, prefs.GetInteger(prefs::kMetricsMachineId));
  EXPECT_EQ(
      0, prefs.GetInt64(prefs::kSessionStartTimestampForLastClonedDetection));
}

TEST(ClonedInstallDetectorTest, DetectClone) {
  TestingPrefServiceSimple prefs;
  ClonedInstallDetector::RegisterPrefs(prefs.registry());

  // Save a machine id that will cause a clone to be detected.
  prefs.SetInteger(prefs::kMetricsMachineId, kTestHashedId + 1);

  base::Time check_requested_time = base::Time::Now();
  ClonedInstallDetector detector;
  detector.SaveMachineId(&prefs, check_requested_time, kTestRawId);

  EXPECT_TRUE(prefs.GetBoolean(prefs::kMetricsResetIds));
  EXPECT_TRUE(prefs.GetBoolean(prefs::kMetricsResetUkmClientId));
  // Detection happens mid-session; kMetricsResetIds must not be consumed until
  // the next session.
  EXPECT_FALSE(detector.ShouldResetClientIds(&prefs));
  EXPECT_TRUE(prefs.GetBoolean(prefs::kMetricsResetIds));
  EXPECT_EQ(
      check_requested_time.ToTimeT(),
      prefs.GetInt64(prefs::kSessionStartTimestampForLastClonedDetection));

  // In the next session, a new detector consumes the pref and returns true.
  ClonedInstallDetector next_session_detector;
  EXPECT_TRUE(next_session_detector.ShouldResetClientIds(&prefs));
  EXPECT_FALSE(prefs.GetBoolean(prefs::kMetricsResetIds));
  EXPECT_TRUE(prefs.GetBoolean(prefs::kMetricsResetUkmClientId));
}

TEST(ClonedInstallDetectorTest, ShouldResetClientIds) {
  TestingPrefServiceSimple prefs;
  ClonedInstallDetector::RegisterPrefs(prefs.registry());

  // Session 1: no reset at startup, then clone detected mid-session.
  ClonedInstallDetector detector;
  EXPECT_FALSE(detector.ShouldResetClientIds(&prefs));
  EXPECT_FALSE(detector.ShouldResetUkmClientId(&prefs));

  prefs.SetInteger(prefs::kMetricsMachineId, kTestHashedId + 1);
  detector.SaveMachineId(&prefs, base::Time::Now(), kTestRawId);

  // Calling ShouldResetClientIds() later in Session 1 must not consume
  // kMetricsResetIds.
  EXPECT_FALSE(detector.ShouldResetClientIds(&prefs));
  EXPECT_TRUE(prefs.GetBoolean(prefs::kMetricsResetIds));

  // Calling ShouldResetUkmClientId() mid-session in Session 1 returns true and
  // consumes kMetricsResetUkmClientId without touching kMetricsResetIds.
  EXPECT_TRUE(detector.ShouldResetUkmClientId(&prefs));
  EXPECT_TRUE(detector.ShouldResetUkmClientId(&prefs));
  EXPECT_FALSE(prefs.GetBoolean(prefs::kMetricsResetUkmClientId));
  EXPECT_TRUE(prefs.GetBoolean(prefs::kMetricsResetIds));

  // Session 2: multiple calls to ShouldResetClientIds() /
  // ShouldResetUkmClientId() consistently return true for the whole session.
  ClonedInstallDetector next_session_detector;
  EXPECT_TRUE(next_session_detector.ShouldResetClientIds(&prefs));
  EXPECT_TRUE(next_session_detector.ShouldResetClientIds(&prefs));
  EXPECT_FALSE(prefs.GetBoolean(prefs::kMetricsResetIds));

  EXPECT_TRUE(next_session_detector.ShouldResetUkmClientId(&prefs));
  EXPECT_TRUE(next_session_detector.ShouldResetUkmClientId(&prefs));
  EXPECT_FALSE(prefs.GetBoolean(prefs::kMetricsResetUkmClientId));
}

TEST(ClonedInstallDetectorTest, UkmResetsInLaterSessionWhenInactive) {
  TestingPrefServiceSimple prefs;
  ClonedInstallDetector::RegisterPrefs(prefs.registry());

  // Session 1: clone detected.
  prefs.SetInteger(prefs::kMetricsMachineId, kTestHashedId + 1);
  ClonedInstallDetector session1_detector;
  session1_detector.SaveMachineIdForTesting(&prefs, kTestRawId);
  EXPECT_TRUE(prefs.GetBoolean(prefs::kMetricsResetIds));

  // Session 2: UMA resets, but UKM is inactive and never calls
  // ShouldResetUkmClientId().
  ClonedInstallDetector session2_detector;
  EXPECT_TRUE(session2_detector.ShouldResetClientIds(&prefs));
  EXPECT_FALSE(prefs.GetBoolean(prefs::kMetricsResetIds));
  EXPECT_TRUE(prefs.GetBoolean(prefs::kMetricsResetUkmClientId));

  // Session 3: UMA does not reset again, while UKM activates and resets.
  ClonedInstallDetector session3_detector;
  EXPECT_FALSE(session3_detector.ShouldResetClientIds(&prefs));
  EXPECT_TRUE(session3_detector.ShouldResetUkmClientId(&prefs));
  EXPECT_FALSE(prefs.GetBoolean(prefs::kMetricsResetUkmClientId));

  // Session 4: neither UMA nor UKM resets.
  ClonedInstallDetector session4_detector;
  EXPECT_FALSE(session4_detector.ShouldResetClientIds(&prefs));
  EXPECT_FALSE(session4_detector.ShouldResetUkmClientId(&prefs));
}

TEST(ClonedInstallDetectorTest, ClonedInstallDetectedInCurrentSession) {
  TestingPrefServiceSimple prefs;
  ClonedInstallDetector::RegisterPrefs(prefs.registry());

  ClonedInstallDetector detector;
  EXPECT_FALSE(detector.ShouldResetClientIds(&prefs));
  EXPECT_FALSE(detector.ClonedInstallDetectedInCurrentSession());

  // Save a machine id that will cause a clone to be detected.
  prefs.SetInteger(prefs::kMetricsMachineId, kTestHashedId + 1);
  detector.SaveMachineId(&prefs, base::Time::Now(), kTestRawId);

  // Ensure that the current session call returns true both before and after
  // ShouldResetClientIds() is called, without consuming kMetricsResetIds.
  EXPECT_TRUE(detector.ClonedInstallDetectedInCurrentSession());
  EXPECT_FALSE(detector.ShouldResetClientIds(&prefs));
  EXPECT_TRUE(detector.ClonedInstallDetectedInCurrentSession());
  EXPECT_TRUE(prefs.GetBoolean(prefs::kMetricsResetIds));
}

TEST(ClonedInstallDetectorTest, ClonedInstallDetectedCallback) {
  TestingPrefServiceSimple prefs;
  ClonedInstallDetector::RegisterPrefs(prefs.registry());

  ClonedInstallDetector detector;

  // Set up a callback that will set |callback_called| to true when a cloned
  // install is detected.
  bool callback_called = false;
  base::CallbackListSubscription subscription =
      detector.AddOnClonedInstallDetectedCallback(base::BindLambdaForTesting(
          [&callback_called] { callback_called = true; }));

  // Save a machine id that will not cause a clone to be detected.
  prefs.SetInteger(prefs::kMetricsMachineId, kTestHashedId);
  detector.SaveMachineId(&prefs, base::Time::Now(), kTestRawId);
  EXPECT_FALSE(detector.ClonedInstallDetectedInCurrentSession());
  EXPECT_FALSE(callback_called);

  // Save a machine id that will cause a clone to be detected.
  prefs.SetInteger(prefs::kMetricsMachineId, kTestHashedId + 1);
  detector.SaveMachineId(&prefs, base::Time::Now(), kTestRawId);
  EXPECT_TRUE(detector.ClonedInstallDetectedInCurrentSession());
  EXPECT_TRUE(callback_called);

  // Verify that if a callback is added after the cloned install has been
  // detected, it is called immediately.
  bool callback_called2 = false;
  base::CallbackListSubscription subscription2 =
      detector.AddOnClonedInstallDetectedCallback(base::BindLambdaForTesting(
          [&callback_called2] { callback_called2 = true; }));
  EXPECT_TRUE(callback_called2);
}

}  // namespace metrics
