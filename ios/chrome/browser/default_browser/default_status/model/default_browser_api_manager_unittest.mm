// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_manager.h"

#import <memory>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "base/time/time_override.h"
#import "base/types/expected.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_status_types.h"
#import "ios/chrome/browser/default_browser/default_status/model/fake_default_browser_system_call.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/shared/model/utils/first_run_test_util.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Local State preference names registered by `DefaultBrowserAPIManager`.
constexpr char kDefaultStatusAPICohortPref[] = "DefaultStatusAPICohort";
constexpr char kDefaultStatusAPINextRetryPref[] = "DefaultStatusAPINextRetry";
constexpr char kDefaultStatusAPILastSuccessfulCallPref[] =
    "DefaultStatusAPILastSuccessfulCall";
constexpr char kDefaultStatusAPIResultPref[] = "DefaultStatusAPIResult";

// Test fixture for `DefaultBrowserAPIManager`.
class DefaultBrowserAPIManagerTest : public PlatformTest {
 public:
  DefaultBrowserAPIManagerTest() {
    now_override_ = base::Time();
    ClearDefaultBrowserPromoData();
    scoped_feature_list_.InitAndEnableFeature(kRunDefaultStatusCheck);
    DefaultBrowserAPIManager::RegisterLocalStatePrefs(pref_service_.registry());
    ForceFirstRunRecency(100);
  }

  ~DefaultBrowserAPIManagerTest() override {
    ResetFirstRunSentinel();
    ClearDefaultBrowserPromoData();
    now_override_ = base::Time();
  }

  static base::Time NowOverride() { return now_override_; }

  static void SetNowFromUTCString(const char* utc_string) {
    base::Time parsed_time;
    ASSERT_TRUE(base::Time::FromUTCString(utc_string, &parsed_time));
    now_override_ = parsed_time;
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  TestingPrefServiceSimple pref_service_;
  static base::Time now_override_;
};

base::Time DefaultBrowserAPIManagerTest::now_override_;

// Tests that `RegisterLocalStatePrefs()` registers every Local State preference
// used by the manager's components.
TEST_F(DefaultBrowserAPIManagerTest,
       RegisterLocalStatePrefsRegistersAllComponentPrefs) {
  EXPECT_NE(nullptr, pref_service_.FindPreference(kDefaultStatusAPICohortPref));
  EXPECT_NE(nullptr,
            pref_service_.FindPreference(kDefaultStatusAPINextRetryPref));
  EXPECT_NE(nullptr, pref_service_.FindPreference(
                         kDefaultStatusAPILastSuccessfulCallPref));
  EXPECT_NE(nullptr, pref_service_.FindPreference(kDefaultStatusAPIResultPref));
}

// Tests that `RunCohortCheckIfDue()` queries the system once across a 4-month
// cycle.
TEST_F(DefaultBrowserAPIManagerTest, RunCohortCheckIfDueQueriesOncePerCycle) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIManagerTest::NowOverride, nullptr, nullptr);

  FakeDefaultBrowserSystemCall fake_system_call;
  fake_system_call.SetNextResult(base::ok(true));
  std::unique_ptr<DefaultBrowserAPIManager> manager =
      DefaultBrowserAPIManager::CreateForTesting(pref_service_,
                                                 fake_system_call.AsCallback());

  base::HistogramTester histogram_tester;
  static constexpr const char* kCycleDates[] = {"2025-01-15", "2025-02-15",
                                                "2025-03-15", "2025-04-15"};
  for (const char* date_str : kCycleDates) {
    SetNowFromUTCString(date_str);
    manager->RunCohortCheckIfDue();
  }

  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.StrictCohorts", true, 1);
}

// Tests that `RunCohortCheckIfDue()` neither writes any default status pref nor
// records metrics where the system API is unavailable, even though the client
// is otherwise eligible for the check.
TEST_F(DefaultBrowserAPIManagerTest,
       RunCohortCheckIfDueDoesNothingWhenSystemAPIUnavailable) {
  std::unique_ptr<DefaultBrowserAPIManager> manager =
      DefaultBrowserAPIManager::CreateUnavailableForTesting(pref_service_);

  base::HistogramTester histogram_tester;
  manager->RunCohortCheckIfDue();

  for (const char* pref_name : {
           kDefaultStatusAPICohortPref,
           kDefaultStatusAPINextRetryPref,
           kDefaultStatusAPILastSuccessfulCallPref,
           kDefaultStatusAPIResultPref,
       }) {
    SCOPED_TRACE(pref_name);
    const PrefService::Preference* pref =
        pref_service_.FindPreference(pref_name);
    ASSERT_NE(nullptr, pref);
    EXPECT_TRUE(pref->IsDefaultValue());
  }
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.IsDefaultBrowser", 0);
}

}  // namespace
