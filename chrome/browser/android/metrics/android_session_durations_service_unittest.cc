// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/metrics/android_session_durations_service.h"

#include "base/functional/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "chrome/browser/android/metrics/android_session_durations_service_factory.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {
constexpr char kResumeMetricName[] =
    "Profile.Incognito.ResumedAfterReportedDuration";
constexpr char kBackgroundMetricName[] =
    "Profile.Incognito.MovedToBackgroundAfterDuration";
constexpr char kIsolatedResumeMetricName[] =
    "Profile.Isolated.ResumedAfterReportedDuration";
constexpr char kIsolatedBackgroundMetricName[] =
    "Profile.Isolated.MovedToBackgroundAfterDuration";

using OffTheRecordProfileType =
    AndroidSessionDurationsService::OffTheRecordProfileType;

}  // namespace

class AndroidIncognitoSessionDurationsServiceTest
    : public testing::TestWithParam<OffTheRecordProfileType> {
 public:
  AndroidIncognitoSessionDurationsServiceTest() = default;

  AndroidIncognitoSessionDurationsServiceTest(
      const AndroidIncognitoSessionDurationsServiceTest&) = delete;
  AndroidIncognitoSessionDurationsServiceTest& operator=(
      const AndroidIncognitoSessionDurationsServiceTest&) = delete;

  ~AndroidIncognitoSessionDurationsServiceTest() override = default;

  const char* GetResumeMetricName() const {
    return GetParam() == OffTheRecordProfileType::kIsolated
               ? kIsolatedResumeMetricName
               : kResumeMetricName;
  }

  const char* GetBackgroundMetricName() const {
    return GetParam() == OffTheRecordProfileType::kIsolated
               ? kIsolatedBackgroundMetricName
               : kBackgroundMetricName;
  }

  const char* GetOtherResumeMetricName() const {
    return GetParam() == OffTheRecordProfileType::kIsolated
               ? kResumeMetricName
               : kIsolatedResumeMetricName;
  }

  const char* GetOtherBackgroundMetricName() const {
    return GetParam() == OffTheRecordProfileType::kIsolated
               ? kBackgroundMetricName
               : kIsolatedBackgroundMetricName;
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         AndroidIncognitoSessionDurationsServiceTest,
                         testing::Values(OffTheRecordProfileType::kIncognito,
                                         OffTheRecordProfileType::kIsolated));

TEST_P(AndroidIncognitoSessionDurationsServiceTest, RegularIncognitoClose) {
  base::HistogramTester histograms;

  {
    // Start service.
    auto service = std::make_unique<AndroidSessionDurationsService>();
    service->InitializeForIncognitoAndIsolatedProfile(GetParam());

    histograms.ExpectTotalCount(GetResumeMetricName(), 0);
    histograms.ExpectTotalCount(GetBackgroundMetricName(), 0);

    // Close service (happens when Incognito profile is properly closed).
    service->Shutdown();
  }

  // Check after service shutdown and destruction.
  histograms.ExpectTotalCount(GetResumeMetricName(), 0);
  histograms.ExpectBucketCount(GetBackgroundMetricName(), 0, 1);
  histograms.ExpectTotalCount(GetOtherResumeMetricName(), 0);
  histograms.ExpectTotalCount(GetOtherBackgroundMetricName(), 0);
}

TEST_P(AndroidIncognitoSessionDurationsServiceTest, DieInBackground) {
  base::HistogramTester histograms;

  {
    // Start service.
    auto service = std::make_unique<AndroidSessionDurationsService>();
    service->InitializeForIncognitoAndIsolatedProfile(GetParam());

    histograms.ExpectTotalCount(GetResumeMetricName(), 0);
    histograms.ExpectTotalCount(GetBackgroundMetricName(), 0);

    // Go background.
    service->OnAppEnterBackground(base::TimeDelta());
    histograms.ExpectTotalCount(GetResumeMetricName(), 0);
    histograms.ExpectBucketCount(GetBackgroundMetricName(), 0, 1);
  }

  // Check again after service destruction.
  histograms.ExpectTotalCount(GetResumeMetricName(), 0);
  histograms.ExpectTotalCount(GetBackgroundMetricName(), 1);
  histograms.ExpectTotalCount(GetOtherResumeMetricName(), 0);
  histograms.ExpectTotalCount(GetOtherBackgroundMetricName(), 0);
}

TEST_P(AndroidIncognitoSessionDurationsServiceTest, DoubleForeground) {
  base::HistogramTester histograms;

  // Start service and move to foreground and expect no recording.
  auto service = std::make_unique<AndroidSessionDurationsService>();
  service->InitializeForIncognitoAndIsolatedProfile(GetParam());

  service->OnAppEnterForeground(base::TimeTicks());
  histograms.ExpectTotalCount(GetResumeMetricName(), 0);
  histograms.ExpectTotalCount(GetBackgroundMetricName(), 0);
  histograms.ExpectTotalCount(GetOtherResumeMetricName(), 0);
  histograms.ExpectTotalCount(GetOtherBackgroundMetricName(), 0);
}

TEST_P(AndroidIncognitoSessionDurationsServiceTest, MultipleStateChange) {
  base::HistogramTester histograms;

  auto service = std::make_unique<AndroidSessionDurationsService>();
  service->InitializeForIncognitoAndIsolatedProfile(GetParam());

  // Go background.
  service->OnAppEnterBackground(base::TimeDelta());
  histograms.ExpectTotalCount(GetResumeMetricName(), 0);
  histograms.ExpectBucketCount(GetBackgroundMetricName(), 0, 1);

  // Go foreground.
  service->OnAppEnterForeground(base::TimeTicks());
  histograms.ExpectBucketCount(GetResumeMetricName(), 0, 1);

  // Assume session start was 1 hour ago and go background.
  service->SetSessionStartTimeForTesting(base::Time::Now() - base::Hours(1));
  service->OnAppEnterBackground(base::TimeDelta());
  histograms.ExpectBucketCount(GetBackgroundMetricName(), 60, 1);

  // Go foreground.
  service->OnAppEnterForeground(base::TimeTicks());
  histograms.ExpectBucketCount(GetResumeMetricName(), 60, 1);
  histograms.ExpectTotalCount(GetBackgroundMetricName(), 2);

  histograms.ExpectTotalCount(GetOtherResumeMetricName(), 0);
  histograms.ExpectTotalCount(GetOtherBackgroundMetricName(), 0);
}

TEST(AndroidSessionDurationsServiceFactoryTest,
     OnAppEnterBackgroundAndForegroundAllLoadedProfiles) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  auto build_service = base::BindRepeating(
      [](content::BrowserContext* context) -> std::unique_ptr<KeyedService> {
        Profile* profile = Profile::FromBrowserContext(context);
        auto service = std::make_unique<AndroidSessionDurationsService>();
        if (profile->IsPrimaryOTRProfileWithRegularParent()) {
          service->InitializeForIncognitoAndIsolatedProfile(
              OffTheRecordProfileType::kIncognito);
        } else {
          service->InitializeForRegularProfile(
              profile->GetPrefs(), /*sync_service=*/nullptr,
              IdentityManagerFactory::GetForProfile(profile),
              ProfileMetricsServiceFactory::GetForProfile(profile));
        }
        return service;
      });

  TestingProfile* profile1 = profile_manager.CreateTestingProfile("profile1");
  TestingProfile* profile2 = profile_manager.CreateTestingProfile("profile2");
  TestingProfile* profile3 = profile_manager.CreateTestingProfile("profile3");
  TestingProfile* guest_profile = profile_manager.CreateGuestProfile();
  profiles::SetLastUsedProfile(profile1->GetBaseName());

  Profile* otr1 = profile1->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  Profile* otr2 = profile2->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  auto* factory = AndroidSessionDurationsServiceFactory::GetInstance();
  factory->SetTestingFactory(profile1, build_service);
  factory->SetTestingFactory(profile2, build_service);
  factory->SetTestingFactory(otr1, build_service);
  factory->SetTestingFactory(otr2, build_service);
  bool guest_service_created = false;
  factory->SetTestingFactory(
      guest_profile,
      base::BindRepeating(
          [](bool* created,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            *created = true;
            return nullptr;
          },
          &guest_service_created));

  ASSERT_TRUE(AndroidSessionDurationsServiceFactory::GetForProfile(profile1));
  ASSERT_TRUE(AndroidSessionDurationsServiceFactory::GetForProfile(profile2));
  ASSERT_TRUE(AndroidSessionDurationsServiceFactory::GetForProfile(otr1));
  ASSERT_TRUE(AndroidSessionDurationsServiceFactory::GetForProfile(otr2));

  base::HistogramTester histograms;
  AndroidSessionDurationsServiceFactory::OnAppEnterBackground(base::Minutes(5));

  EXPECT_FALSE(guest_service_created);
  histograms.ExpectTotalCount(kBackgroundMetricName, 2);
  histograms.ExpectTotalCount(
      "Session.TotalDuration.NotOptedInToSyncWithoutAccount", 2);
  EXPECT_FALSE(profile3->HasPrimaryOTRProfile());

  AndroidSessionDurationsServiceFactory::OnAppEnterForeground(
      base::TimeTicks::Now());
  histograms.ExpectTotalCount(kResumeMetricName, 2);
  EXPECT_FALSE(profile3->HasPrimaryOTRProfile());

  // End the resumed foreground sessions cleanly before profile teardown.
  AndroidSessionDurationsServiceFactory::OnAppEnterBackground(base::Minutes(1));
  histograms.ExpectTotalCount(kBackgroundMetricName, 4);
  histograms.ExpectTotalCount(
      "Session.TotalDuration.NotOptedInToSyncWithoutAccount", 4);
}
