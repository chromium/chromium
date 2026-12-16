// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/default_browser_startup_metrics.h"

#include <stdint.h>

#include <algorithm>
#include <string_view>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_reg_util_win.h"
#include "base/time/time.h"
#include "base/win/registry.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/install_static/install_details.h"
#include "chrome/install_static/test/scoped_install_details.h"
#include "chrome/installer/util/beacons.h"
#include "chrome/installer/util/shell_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace default_browser {

namespace {

using shell_integration::IS_DEFAULT;
using shell_integration::NOT_DEFAULT;
using shell_integration::OTHER_MODE_IS_DEFAULT;
using shell_integration::UNKNOWN_DEFAULT;

constexpr char kTransitionHistogram[] = "DefaultBrowser.StartupStateTransition";
constexpr char kDaysSinceChangeHistogram[] =
    "DefaultBrowser.StartupLostDefault.DaysSinceChange2";
constexpr char kDaysSinceLastWasDefaultHistogram[] =
    "DefaultBrowser.StartupLostDefault.DaysSinceLastWasDefault";

// Literal registry paths spelled out independently from `kUserChoiceKeyPaths`
// so typos in the production list are caught by tests.
constexpr std::wstring_view kHttpUserChoicePath =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"p\\UserChoice";
constexpr std::wstring_view kHttpsUserChoicePath =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"ps\\UserChoice";
constexpr std::wstring_view kHttpUserChoiceLatestPath =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"p\\UserChoiceLatest";
constexpr std::wstring_view kHttpsUserChoiceLatestPath =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"ps\\UserChoiceLatest";
constexpr std::wstring_view kHttpUserChoiceLatestProgIdPath =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"p\\UserChoiceLatest\\ProgId";
constexpr std::wstring_view kHttpsUserChoiceLatestProgIdPath =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\htt"
    L"ps\\UserChoiceLatest\\ProgId";

const base::Time kSessionStart =
    base::Time::FromSecondsSinceUnixEpoch(1'800'000'000);

DefaultBrowserBeacons Beacons(base::Time first_not_default,
                              base::Time last_was_default) {
  return {.last_was_default = last_was_default,
          .first_not_default = first_not_default};
}

StartupStateTransition Classify(
    const DefaultBrowserBeacons& beacons,
    shell_integration::DefaultWebClientState current) {
  return ClassifyStartupTransition(beacons, kSessionStart, current);
}

TEST(DefaultBrowserStartupMetricsClassifyTest, NoBeacons) {
  const DefaultBrowserBeacons beacons = Beacons(base::Time(), base::Time());
  EXPECT_EQ(Classify(beacons, IS_DEFAULT),
            StartupStateTransition::kNoPreviousState);
  EXPECT_EQ(Classify(beacons, NOT_DEFAULT),
            StartupStateTransition::kNoPreviousState);
}

TEST(DefaultBrowserStartupMetricsClassifyTest, PreviouslyDefault) {
  const DefaultBrowserBeacons beacons =
      Beacons(base::Time(), kSessionStart - base::Days(1));
  EXPECT_EQ(Classify(beacons, IS_DEFAULT),
            StartupStateTransition::kRemainedDefault);
  EXPECT_EQ(Classify(beacons, NOT_DEFAULT),
            StartupStateTransition::kLostDefault);
}

TEST(DefaultBrowserStartupMetricsClassifyTest, PreviouslyNotDefault) {
  const DefaultBrowserBeacons beacons =
      Beacons(kSessionStart - base::Days(1), kSessionStart - base::Days(2));
  EXPECT_EQ(Classify(beacons, IS_DEFAULT),
            StartupStateTransition::kBecameDefault);
  EXPECT_EQ(Classify(beacons, NOT_DEFAULT),
            StartupStateTransition::kRemainedNotDefault);
}

// A FirstNotDefault beacon written after `session_start` was set after this
// process started and does not describe the previous session.
TEST(DefaultBrowserStartupMetricsClassifyTest, FreshFirstNotDefaultIgnored) {
  const DefaultBrowserBeacons beacons =
      Beacons(kSessionStart + base::Seconds(1), kSessionStart - base::Days(1));
  EXPECT_EQ(Classify(beacons, NOT_DEFAULT),
            StartupStateTransition::kLostDefault);
  EXPECT_EQ(Classify(beacons, IS_DEFAULT),
            StartupStateTransition::kRemainedDefault);

  EXPECT_EQ(Classify(Beacons(kSessionStart + base::Seconds(1), base::Time()),
                     NOT_DEFAULT),
            StartupStateTransition::kNoPreviousState);
}

TEST(DefaultBrowserStartupMetricsClassifyTest, CurrentStateUnknown) {
  EXPECT_EQ(Classify(Beacons(base::Time(), base::Time()), UNKNOWN_DEFAULT),
            StartupStateTransition::kCurrentStateUnknown);
  EXPECT_EQ(Classify(Beacons(base::Time(), kSessionStart - base::Days(1)),
                     UNKNOWN_DEFAULT),
            StartupStateTransition::kCurrentStateUnknown);
}

TEST(DefaultBrowserStartupMetricsClassifyTest, OtherModeIsDefault) {
  EXPECT_EQ(
      Classify(Beacons(base::Time(), base::Time()), OTHER_MODE_IS_DEFAULT),
      StartupStateTransition::kOtherModeIsDefault);
  EXPECT_EQ(Classify(Beacons(kSessionStart - base::Days(1), base::Time()),
                     OTHER_MODE_IS_DEFAULT),
            StartupStateTransition::kOtherModeIsDefault);
}

class DefaultBrowserStartupMetricsRecordTest : public testing::Test {
 protected:
  void Record(StartupStateTransition transition,
              base::Time change_time,
              base::Time last_was_default) {
    RecordStartupStateTransition(transition, change_time, last_was_default,
                                 kSessionStart);
    histogram_tester_.ExpectUniqueSample(kTransitionHistogram, transition, 1);
  }

  base::HistogramTester histogram_tester_;
};

TEST_F(DefaultBrowserStartupMetricsRecordTest, LostDefaultRecordsDays) {
  Record(StartupStateTransition::kLostDefault,
         kSessionStart - base::Days(12) - base::Hours(5),
         kSessionStart - base::Days(15) - base::Hours(3));
  histogram_tester_.ExpectUniqueSample(kDaysSinceChangeHistogram, 12, 1);
  histogram_tester_.ExpectUniqueSample(kDaysSinceLastWasDefaultHistogram, 15,
                                       1);
}

TEST_F(DefaultBrowserStartupMetricsRecordTest,
       LostDefaultFutureTimestampsClampToZero) {
  Record(StartupStateTransition::kLostDefault, kSessionStart + base::Days(1),
         kSessionStart + base::Days(2));
  histogram_tester_.ExpectUniqueSample(kDaysSinceChangeHistogram, 0, 1);
  histogram_tester_.ExpectUniqueSample(kDaysSinceLastWasDefaultHistogram, 0, 1);
}

TEST_F(DefaultBrowserStartupMetricsRecordTest,
       NullChangeTimeStillRecordsDaysSinceLastWasDefault) {
  Record(StartupStateTransition::kLostDefault, base::Time(),
         kSessionStart - base::Days(4));
  histogram_tester_.ExpectTotalCount(kDaysSinceChangeHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kDaysSinceLastWasDefaultHistogram, 4, 1);
}

TEST_F(DefaultBrowserStartupMetricsRecordTest,
       NullLastWasDefaultStillRecordsDaysSinceChange) {
  Record(StartupStateTransition::kLostDefault, kSessionStart - base::Days(2),
         base::Time());
  histogram_tester_.ExpectUniqueSample(kDaysSinceChangeHistogram, 2, 1);
  histogram_tester_.ExpectTotalCount(kDaysSinceLastWasDefaultHistogram, 0);
}

TEST_F(DefaultBrowserStartupMetricsRecordTest,
       DaysNotRecordedForOtherTransitions) {
  Record(StartupStateTransition::kRemainedNotDefault,
         kSessionStart - base::Days(3), kSessionStart - base::Days(5));
  histogram_tester_.ExpectTotalCount(kDaysSinceChangeHistogram, 0);
  histogram_tester_.ExpectTotalCount(kDaysSinceLastWasDefaultHistogram, 0);
}

class DefaultBrowserStartupMetricsRegistryTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_CURRENT_USER));
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    installer_util::ResetInitialDefaultBrowserBeaconsForTesting();
  }

  void TearDown() override {
    installer_util::ResetInitialDefaultBrowserBeaconsForTesting();
  }

  void CreateUserChoiceKey(std::wstring_view path) {
    base::win::RegKey key;
    ASSERT_EQ(key.Create(HKEY_CURRENT_USER, path.data(), KEY_WRITE),
              ERROR_SUCCESS);
  }

  // Writes a per-user beacon in the format used by
  // installer_util::Beacon::Update() so that it can be back-dated.
  void WriteBeaconValue(const wchar_t* value_name, base::Time time) {
    base::win::RegKey key;
    ASSERT_EQ(key.Create(HKEY_CURRENT_USER,
                         install_static::InstallDetails::Get()
                             .GetClientStateKeyPath()
                             .c_str(),
                         KEY_WOW64_32KEY | KEY_SET_VALUE),
              ERROR_SUCCESS);
    const int64_t value = time.ToDeltaSinceWindowsEpoch().InMicroseconds();
    ASSERT_EQ(key.WriteValue(value_name, &value, sizeof(value), REG_QWORD),
              ERROR_SUCCESS);
  }

  void WriteLastWasDefaultBeacon(base::Time time) {
    WriteBeaconValue(L"LastWasDefault", time);
  }

  void WriteFirstNotDefaultBeacon(base::Time time) {
    WriteBeaconValue(L"FirstNotDefault", time);
  }

  base::HistogramTester histogram_tester_;

 private:
  install_static::ScopedInstallDetails scoped_install_details_;
  registry_util::RegistryOverrideManager registry_override_manager_;
};

TEST_F(DefaultBrowserStartupMetricsRegistryTest, ReadBeaconsAbsent) {
  const DefaultBrowserBeacons beacons = GetInitialDefaultBrowserBeacons();
  EXPECT_TRUE(beacons.last_was_default.is_null());
  EXPECT_TRUE(beacons.first_not_default.is_null());
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest, ReadBeaconsAfterUpdate) {
  const base::Time before = base::Time::Now();
  installer_util::MakeLastWasDefaultBeacon()->Update();
  const base::Time after = base::Time::Now();

  DefaultBrowserBeacons beacons = GetInitialDefaultBrowserBeacons();
  EXPECT_GE(beacons.last_was_default, before - base::Minutes(1));
  EXPECT_LE(beacons.last_was_default, after + base::Minutes(1));
  EXPECT_TRUE(beacons.first_not_default.is_null());

  // Subsequent writes do not affect the latched snapshot until reset.
  installer_util::MakeFirstNotDefaultBeacon()->Update();
  EXPECT_TRUE(GetInitialDefaultBrowserBeacons().first_not_default.is_null());

  installer_util::ResetInitialDefaultBrowserBeaconsForTesting();
  beacons = GetInitialDefaultBrowserBeacons();
  EXPECT_FALSE(beacons.first_not_default.is_null());
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest, ChangeTimeNullWithoutKeys) {
  EXPECT_TRUE(GetDefaultBrowserChangeTime().is_null());
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest, ChangeTimeIsLatestKeyWrite) {
  const base::Time before = base::Time::Now();
  ASSERT_NO_FATAL_FAILURE(CreateUserChoiceKey(kHttpsUserChoicePath));
  const base::Time after = base::Time::Now();

  const base::Time https_only = GetDefaultBrowserChangeTime();
  EXPECT_GE(https_only, before - base::Minutes(1));
  EXPECT_LE(https_only, after + base::Minutes(1));

  ASSERT_NO_FATAL_FAILURE(CreateUserChoiceKey(kHttpUserChoicePath));
  EXPECT_GE(GetDefaultBrowserChangeTime(), https_only);
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest,
       ChangeTimeReadsUserChoiceLatestKeys) {
  // `RegKey::Create()` recursively creates `UserChoiceLatest` alongside its
  // `ProgId` subkey at the same timestamp, so assert directly that all four
  // `UserChoiceLatest` paths are monitored without sleeping across a tick.
  EXPECT_TRUE(
      std::ranges::contains(kUserChoiceKeyPaths, kHttpUserChoiceLatestPath));
  EXPECT_TRUE(
      std::ranges::contains(kUserChoiceKeyPaths, kHttpsUserChoiceLatestPath));
  EXPECT_TRUE(std::ranges::contains(kUserChoiceKeyPaths,
                                    kHttpUserChoiceLatestProgIdPath));
  EXPECT_TRUE(std::ranges::contains(kUserChoiceKeyPaths,
                                    kHttpsUserChoiceLatestProgIdPath));

  // Verify `UserChoiceLatest` in isolation (legacy `UserChoice` absent).
  const base::Time before = base::Time::Now();
  ASSERT_NO_FATAL_FAILURE(CreateUserChoiceKey(kHttpsUserChoiceLatestPath));
  const base::Time after = base::Time::Now();

  const base::Time https_latest_time = GetDefaultBrowserChangeTime();
  EXPECT_GE(https_latest_time, before - base::Minutes(1));
  EXPECT_LE(https_latest_time, after + base::Minutes(1));

  ASSERT_NO_FATAL_FAILURE(CreateUserChoiceKey(kHttpUserChoiceLatestProgIdPath));
  EXPECT_GE(GetDefaultBrowserChangeTime(), https_latest_time);
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest,
       RecordWithoutBeaconsIsNoPreviousState) {
  RecordStartupStateTransition(GetInitialDefaultBrowserBeacons(), NOT_DEFAULT);

  histogram_tester_.ExpectUniqueSample(
      kTransitionHistogram, StartupStateTransition::kNoPreviousState, 1);
  histogram_tester_.ExpectTotalCount(kDaysSinceChangeHistogram, 0);
  histogram_tester_.ExpectTotalCount(kDaysSinceLastWasDefaultHistogram, 0);
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest, RecordLostDefaultWithDays) {
  ASSERT_NO_FATAL_FAILURE(WriteLastWasDefaultBeacon(
      base::Time::Now() - base::Days(3) - base::Hours(1)));
  ASSERT_NO_FATAL_FAILURE(CreateUserChoiceKey(kHttpUserChoicePath));

  RecordStartupStateTransition(GetInitialDefaultBrowserBeacons(), NOT_DEFAULT);

  histogram_tester_.ExpectUniqueSample(kTransitionHistogram,
                                       StartupStateTransition::kLostDefault, 1);
  histogram_tester_.ExpectUniqueSample(kDaysSinceChangeHistogram, 0, 1);
  histogram_tester_.ExpectUniqueSample(kDaysSinceLastWasDefaultHistogram, 3, 1);
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest,
       RecordLostDefaultWithUserChoiceLatestKey) {
  ASSERT_NO_FATAL_FAILURE(WriteLastWasDefaultBeacon(
      base::Time::Now() - base::Days(2) - base::Hours(1)));
  ASSERT_NO_FATAL_FAILURE(
      CreateUserChoiceKey(kHttpsUserChoiceLatestProgIdPath));

  RecordStartupStateTransition(GetInitialDefaultBrowserBeacons(), NOT_DEFAULT);

  histogram_tester_.ExpectUniqueSample(kTransitionHistogram,
                                       StartupStateTransition::kLostDefault, 1);
  histogram_tester_.ExpectUniqueSample(kDaysSinceChangeHistogram, 0, 1);
  histogram_tester_.ExpectUniqueSample(kDaysSinceLastWasDefaultHistogram, 2, 1);
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest, RecordLostDefaultWithoutKeys) {
  ASSERT_NO_FATAL_FAILURE(WriteLastWasDefaultBeacon(
      base::Time::Now() - base::Days(4) - base::Hours(1)));

  RecordStartupStateTransition(GetInitialDefaultBrowserBeacons(), NOT_DEFAULT);

  histogram_tester_.ExpectUniqueSample(kTransitionHistogram,
                                       StartupStateTransition::kLostDefault, 1);
  histogram_tester_.ExpectTotalCount(kDaysSinceChangeHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kDaysSinceLastWasDefaultHistogram, 4, 1);
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest,
       RecordBecameDefaultSurvivesEarlierIsDefaultCheck) {
  ASSERT_NO_FATAL_FAILURE(
      WriteLastWasDefaultBeacon(base::Time::Now() - base::Days(5)));
  ASSERT_NO_FATAL_FAILURE(
      WriteFirstNotDefaultBeacon(base::Time::Now() - base::Days(2)));

  // Simulate an earlier startup default-browser check clearing FirstNotDefault
  // before startup metrics run.
  UpdateDefaultBrowserBeaconWithState(ShellUtil::IS_DEFAULT);
  ASSERT_TRUE(installer_util::MakeFirstNotDefaultBeacon()->Get().is_null());

  RecordStartupStateTransition(GetInitialDefaultBrowserBeacons(), IS_DEFAULT);

  histogram_tester_.ExpectUniqueSample(
      kTransitionHistogram, StartupStateTransition::kBecameDefault, 1);
  histogram_tester_.ExpectTotalCount(kDaysSinceChangeHistogram, 0);
  histogram_tester_.ExpectTotalCount(kDaysSinceLastWasDefaultHistogram, 0);
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest,
       RecordNoPreviousStateSurvivesEarlierIsDefaultCheck) {
  // Simulate an earlier startup check populating LastWasDefault on a fresh
  // install before startup metrics run.
  UpdateDefaultBrowserBeaconWithState(ShellUtil::IS_DEFAULT);
  ASSERT_FALSE(installer_util::MakeLastWasDefaultBeacon()->Get().is_null());

  RecordStartupStateTransition(GetInitialDefaultBrowserBeacons(), IS_DEFAULT);

  histogram_tester_.ExpectUniqueSample(
      kTransitionHistogram, StartupStateTransition::kNoPreviousState, 1);
  histogram_tester_.ExpectTotalCount(kDaysSinceChangeHistogram, 0);
  histogram_tester_.ExpectTotalCount(kDaysSinceLastWasDefaultHistogram, 0);
}

TEST_F(DefaultBrowserStartupMetricsRegistryTest,
       RecordLostDefaultSurvivesEarlierNotDefaultCheck) {
  ASSERT_NO_FATAL_FAILURE(WriteLastWasDefaultBeacon(
      base::Time::Now() - base::Days(3) - base::Hours(1)));

  // Simulate an earlier startup check writing FirstNotDefault before startup
  // metrics run.
  UpdateDefaultBrowserBeaconWithState(ShellUtil::NOT_DEFAULT);
  ASSERT_FALSE(installer_util::MakeFirstNotDefaultBeacon()->Get().is_null());

  const DefaultBrowserBeacons beacons = GetInitialDefaultBrowserBeacons();
  EXPECT_TRUE(beacons.first_not_default.is_null());
  RecordStartupStateTransition(beacons, NOT_DEFAULT);

  histogram_tester_.ExpectUniqueSample(kTransitionHistogram,
                                       StartupStateTransition::kLostDefault, 1);
  histogram_tester_.ExpectTotalCount(kDaysSinceChangeHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kDaysSinceLastWasDefaultHistogram, 3, 1);
}

}  // namespace

}  // namespace default_browser
