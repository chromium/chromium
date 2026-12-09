// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profile_activity_metrics_recorder.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/global_features_test_support.h"
#include "chrome/browser/metrics/desktop_session_duration/desktop_session_duration_tracker.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/test/fake_global_browser_collection.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

constexpr base::TimeDelta kInactivityTimeout = base::Minutes(5);
constexpr base::TimeDelta kLongTimeOfInactivity = base::Minutes(30);

}  // namespace

class GlobalFeaturesFake : public GlobalFeatures {
 public:
  GlobalFeaturesFake() = default;

 protected:
  std::unique_ptr<GlobalBrowserCollection> CreateGlobalBrowserCollection()
      override {
    return std::make_unique<FakeGlobalBrowserCollection>();
  }
};

std::unique_ptr<GlobalFeatures> CreateGlobalFeatures() {
  return std::make_unique<GlobalFeaturesFake>();
}

class ProfileActivityMetricsRecorderTest : public testing::Test {
 public:
  ProfileActivityMetricsRecorderTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        profile_manager_(TestingBrowserProcess::GetGlobal()),
        scoped_features_override_(base::BindRepeating(&CreateGlobalFeatures)) {
    base::CommandLine::ForCurrentProcess()->AppendSwitch(switches::kNoFirstRun);
    base::SetRecordActionTaskRunner(
        task_environment_.GetMainThreadTaskRunner());
  }

  FakeGlobalBrowserCollection* GetFakeCollection() {
    return static_cast<FakeGlobalBrowserCollection*>(
        g_browser_process->GetFeatures()->global_browser_collection());
  }

  ProfileActivityMetricsRecorderTest(
      const ProfileActivityMetricsRecorderTest&) = delete;
  ProfileActivityMetricsRecorderTest& operator=(
      const ProfileActivityMetricsRecorderTest&) = delete;

  void SetUp() override {
    TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
        /*profile_manager=*/false);
    Test::SetUp();
    ASSERT_TRUE(profile_manager_.SetUp());

    metrics::DesktopSessionDurationTracker::Initialize();
    metrics::DesktopSessionDurationTracker::Get()
        ->SetInactivityTimeoutForTesting(kInactivityTimeout);
    ProfileActivityMetricsRecorder::Initialize();
    ProfileActivityMetricsRecorder::ObserveProfileManager(
        profile_manager_.profile_manager());
  }

  void TearDown() override {
    // Clean up mock browsers from the global collection before they are
    // destroyed
    for (auto& browser : mock_browsers_) {
      GetFakeCollection()->SimulateBrowserClosed(browser.get());
    }
    mock_browsers_.clear();
    mock_tab_strip_models_.clear();
    mock_tab_strip_delegates_.clear();

    // Clean up the global state, so it can be correctly initialized for the
    // next test case.
    ProfileActivityMetricsRecorder::CleanupForTesting();
    metrics::DesktopSessionDurationTracker::CleanupForTesting();
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
  }

  void ActivateBrowser(Profile* profile) {
    auto mock_browser =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*mock_browser, GetProfile())
        .WillByDefault(testing::Return(profile));

    // Create a dummy TabStripModel and configure the mock to return it.
    auto tab_strip_delegate = std::make_unique<TestTabStripModelDelegate>();
    auto tab_strip_model =
        std::make_unique<TabStripModel>(tab_strip_delegate.get(), profile);
    ON_CALL(*mock_browser, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model.get()));

    // Register the mock browser creation before activating it
    GetFakeCollection()->SimulateBrowserCreated(mock_browser.get());

    // Trigger the recorder by notifying the global collection's observer
    // interface
    GetFakeCollection()->SimulateBrowserActivated(mock_browser.get());

    // Keep the delegates and models alive for the lifetime of the mock browser.
    mock_tab_strip_delegates_.push_back(std::move(tab_strip_delegate));
    mock_tab_strip_models_.push_back(std::move(tab_strip_model));
    mock_browsers_.push_back(std::move(mock_browser));

    task_environment_.RunUntilIdle();
  }

  void ActivateIncognitoBrowser(Profile* profile) {
    ActivateBrowser(profile->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  }

  void ActivateGuestBrowser(Profile* profile) {
    ActivateBrowser(profile->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  }

  void SimulateUserEvent() {
    metrics::DesktopSessionDurationTracker::Get()->OnUserEvent(std::nullopt);
  }

  // Method to test the recording of the Profile.UserAction.PerProfile and
  // Profile.UserAction{ProfileIndex} histograms.
  void SimulateUserActionAndExpectRecording(
      int bucket,
      std::string_view profile_suffix = "") {
    // A new |base::HistogramTester| has to be created, because other methods
    // could've already triggered user actions.
    base::HistogramTester histograms;
    base::RecordAction(base::UserMetricsAction("Test_Action"));
    histograms.ExpectBucketCount("Profile.UserAction.PerProfile", bucket,
                                 /*count=*/1);
    histograms.ExpectUniqueSample("Profile.UserAction", true,
                                  /*expected_bucket_count=*/1);
    if (!profile_suffix.empty()) {
      histograms.ExpectUniqueSample(
          base::StrCat({"Profile.UserAction", profile_suffix}), true,
          /*expected_bucket_count=*/1);
    } else {
      EXPECT_EQ(histograms.GetTotalCountsForPrefix("Profile.UserAction.Profile")
                    .size(),
                0u);
    }
  }

  TestingProfileManager* profile_manager() { return &profile_manager_; }
  base::HistogramTester* histograms() { return &histogram_tester_; }
  content::BrowserTaskEnvironment* task_environment() {
    return &task_environment_;
  }

 private:
  content::BrowserTaskEnvironment task_environment_;

  TestingProfileManager profile_manager_;
  base::HistogramTester histogram_tester_;
  test::ScopedGlobalFeaturesOverride scoped_features_override_;

  std::vector<std::unique_ptr<TestTabStripModelDelegate>>
      mock_tab_strip_delegates_;
  std::vector<std::unique_ptr<TabStripModel>> mock_tab_strip_models_;
  std::vector<std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>>>
      mock_browsers_;
};

TEST_F(ProfileActivityMetricsRecorderTest, GuestProfile) {
  Profile* regular_profile =
      profile_manager()->CreateTestingProfile("Profile 1");
  Profile* guest_profile = profile_manager()->CreateGuestProfile();
  histograms()->ExpectTotalCount("Profile.BrowserActive.PerProfile", 0);
  histograms()->ExpectTotalCount("Profile.BrowserActive", 0);

  // Check whether the regular profile is counted in bucket 1. (Bucket 0 is
  // reserved for the guest profile.)
  ActivateBrowser(regular_profile);
  histograms()->ExpectBucketCount("Profile.BrowserActive.PerProfile",
                                  /*bucket=*/1, /*count=*/1);
  histograms()->ExpectUniqueSample("Profile.BrowserActive", true, 1);
  histograms()->ExpectUniqueSample("Profile.BrowserActive.Profile1", true, 1);
  SimulateUserActionAndExpectRecording(/*bucket=*/1, ".Profile1");
  histograms()->ExpectTotalCount("Profile.NumberOfProfilesAtProfileSwitch",
                                 /*count=*/0);

  ActivateGuestBrowser(guest_profile);
  histograms()->ExpectBucketCount("Profile.BrowserActive.PerProfile",
                                  /*bucket=*/0, /*count=*/1);
  histograms()->ExpectUniqueSample("Profile.BrowserActive", true, 2);
  histograms()->ExpectUniqueSample("Profile.BrowserActive.Profile1", true, 1);
  SimulateUserActionAndExpectRecording(/*bucket=*/0);
  histograms()->ExpectUniqueSample("Profile.NumberOfProfilesAtProfileSwitch",
                                   /*bucket=*/1, /*count=*/1);

  histograms()->ExpectTotalCount("Profile.BrowserActive.PerProfile", 2);
}

TEST_F(ProfileActivityMetricsRecorderTest, IncognitoProfile) {
  Profile* regular_profile =
      profile_manager()->CreateTestingProfile("Profile 1");
  histograms()->ExpectTotalCount("Profile.BrowserActive.PerProfile", 0);
  histograms()->ExpectTotalCount("Profile.BrowserActive", 0);

  ActivateBrowser(regular_profile);
  histograms()->ExpectBucketCount("Profile.BrowserActive.PerProfile",
                                  /*bucket=*/1, /*count=*/1);
  histograms()->ExpectUniqueSample("Profile.BrowserActive", true, 1);
  histograms()->ExpectUniqueSample("Profile.BrowserActive.Profile1", true, 1);

  ActivateIncognitoBrowser(regular_profile);
  histograms()->ExpectBucketCount("Profile.BrowserActive.PerProfile",
                                  /*bucket=*/1, /*count=*/2);
  histograms()->ExpectUniqueSample("Profile.BrowserActive", true, 2);
  histograms()->ExpectUniqueSample("Profile.BrowserActive.Profile1", true, 2);

  histograms()->ExpectTotalCount("Profile.BrowserActive.PerProfile", 2);
  histograms()->ExpectTotalCount("Profile.NumberOfProfilesAtProfileSwitch",
                                 /*count=*/0);
}

TEST_F(ProfileActivityMetricsRecorderTest, MultipleProfiles) {
  // Profile 1: Profile is created. This does not affect the histogram.
  Profile* profile1 = profile_manager()->CreateTestingProfile("Profile 1");
  // Profile 2: Profile is created. This does not affect the histogram.
  Profile* profile2 = profile_manager()->CreateTestingProfile("Profile 2");
  histograms()->ExpectTotalCount("Profile.BrowserActive.PerProfile", 0);
  histograms()->ExpectTotalCount("Profile.BrowserActive", 0);

  // Profile 1: Browser is activated for the first time. The profile is assigned
  // bucket 1.
  ActivateBrowser(profile1);
  histograms()->ExpectBucketCount("Profile.BrowserActive.PerProfile",
                                  /*bucket=*/1, /*count=*/1);
  histograms()->ExpectUniqueSample("Profile.BrowserActive", true, 1);
  histograms()->ExpectUniqueSample("Profile.BrowserActive.Profile1", true, 1);
  SimulateUserActionAndExpectRecording(/*bucket=*/1, ".Profile1");

  // Profile 3: Profile is created. This does not affect the histogram.
  Profile* profile3 = profile_manager()->CreateTestingProfile("Profile 3");
  histograms()->ExpectTotalCount("Profile.BrowserActive.PerProfile", 1);
  histograms()->ExpectTotalCount("Profile.BrowserActive", 1);

  // Profile 1: Another browser is activated.
  ActivateBrowser(profile1);
  histograms()->ExpectBucketCount("Profile.BrowserActive.PerProfile",
                                  /*bucket=*/1, /*count=*/2);
  histograms()->ExpectUniqueSample("Profile.BrowserActive", true, 2);
  histograms()->ExpectUniqueSample("Profile.BrowserActive.Profile1", true, 2);
  SimulateUserActionAndExpectRecording(/*bucket=*/1, ".Profile1");
  // No profile switch, so far.
  histograms()->ExpectTotalCount("Profile.NumberOfProfilesAtProfileSwitch",
                                 /*count=*/0);

  // Profile 1: Session lasts 2 minutes.
  task_environment()->FastForwardBy(base::Minutes(2));

  // Profile 3: Browser is activated for the first time. The profile is assigned
  // bucket 2.
  ActivateBrowser(profile3);
  histograms()->ExpectBucketCount("Profile.BrowserActive.PerProfile",
                                  /*bucket=*/2, /*count=*/1);
  histograms()->ExpectUniqueSample("Profile.BrowserActive", true, 3);
  histograms()->ExpectUniqueSample("Profile.BrowserActive.Profile3", true, 1);
  SimulateUserActionAndExpectRecording(/*bucket=*/2, ".Profile3");
  histograms()->ExpectUniqueSample("Profile.NumberOfProfilesAtProfileSwitch",
                                   /*bucket=*/3, /*count=*/1);

  // Profile 1: Session ended. The duration(2 minutes) is recorded.
  histograms()->ExpectBucketCount("Profile.SessionDuration.PerProfile",
                                  /*bucket=*/1, /*count=*/2);
  histograms()->ExpectTimeBucketCount("Profile.SessionDuration",
                                      base::Minutes(2), /*count=*/1);
  histograms()->ExpectTimeBucketCount("Profile.SessionDuration.Profile1",
                                      base::Minutes(2), /*count=*/1);

  // Profile 3: Session lasts 2 minutes.
  task_environment()->FastForwardBy(base::Minutes(2));

  // Profile 2: Browser is activated for the first time. The profile is assigned
  // bucket 3.
  ActivateBrowser(profile2);
  histograms()->ExpectBucketCount("Profile.BrowserActive.PerProfile",
                                  /*bucket=*/3, /*count=*/1);
  histograms()->ExpectUniqueSample("Profile.BrowserActive", true, 4);
  histograms()->ExpectUniqueSample("Profile.BrowserActive.Profile2", true, 1);
  SimulateUserActionAndExpectRecording(/*bucket=*/3, ".Profile2");
  histograms()->ExpectUniqueSample("Profile.NumberOfProfilesAtProfileSwitch",
                                   /*bucket=*/3, /*count=*/2);

  // Profile 3: Session ended. The duration(2 minutes) is recorded.
  histograms()->ExpectBucketCount("Profile.SessionDuration.PerProfile",
                                  /*bucket=*/2, /*count=*/2);
  histograms()->ExpectTimeBucketCount("Profile.SessionDuration",
                                      base::Minutes(2), /*count=*/2);
  histograms()->ExpectTimeBucketCount("Profile.SessionDuration.Profile3",
                                      base::Minutes(2), /*count=*/1);

  histograms()->ExpectTotalCount("Profile.BrowserActive.PerProfile", 4);
}

TEST_F(ProfileActivityMetricsRecorderTest, SessionInactivityNotRecorded) {
  Profile* profile = profile_manager()->CreateTestingProfile("Profile 1");

  ActivateBrowser(profile);
  histograms()->ExpectBucketCount("Profile.BrowserActive.PerProfile",
                                  /*bucket=*/1, /*count=*/1);

  // Wait 2 minutes before doing another user interaction.
  task_environment()->FastForwardBy(base::Minutes(2));
  SimulateUserEvent();

  // Stay inactive so the session ends.
  task_environment()->FastForwardBy(kInactivityTimeout * 2);

  // The inactive time is not recorded.
  histograms()->ExpectBucketCount("Profile.SessionDuration.PerProfile",
                                  /*bucket=*/1, /*count=*/2);
  histograms()->ExpectTimeBucketCount("Profile.SessionDuration",
                                      base::Minutes(2), /*count=*/1);
  histograms()->ExpectTimeBucketCount("Profile.SessionDuration.Profile1",
                                      base::Minutes(2), /*count=*/1);
}

TEST_F(ProfileActivityMetricsRecorderTest, AccountSwitchingTag) {
  TestingProfile* profile = profile_manager()->CreateTestingProfile(
      "Profile 1", IdentityTestEnvironmentProfileAdaptor::
                       GetIdentityTestEnvironmentFactories());
  IdentityTestEnvironmentProfileAdaptor adaptor(profile);
  GaiaId gaia_id = adaptor.identity_test_env()
                       ->MakePrimaryAccountAvailable(
                           "target@gmail.com", signin::ConsentLevel::kSignin)
                       .GetGaiaId();
  SigninPrefs(*profile->GetPrefs())
      .SetAccountSwitchingTag(gaia_id,
                              SigninPrefs::AccountSwitchingTag::kSwitchedTo,
                              base::Time::Now());

  ActivateBrowser(profile);
  histograms()->ExpectUniqueSample(
      "Signin.AccountSwitching.DaysSinceSwitch.SwitchedTo", 0, 1);

  // End the session after 2 minutes of activity.
  task_environment()->FastForwardBy(base::Minutes(2));
  SimulateUserEvent();
  task_environment()->FastForwardBy(kInactivityTimeout * 2);
  histograms()->ExpectUniqueTimeSample(
      "Profile.SessionDuration.AccountSwitching.SwitchedTo", base::Minutes(2),
      1);
}

TEST_F(ProfileActivityMetricsRecorderTest, AccountSwitchingTagDeleted) {
  auto create_profile =
      [&](const std::string& name, const std::string& email,
          std::optional<SigninPrefs::AccountSwitchingTag> tag) {
        TestingProfile* profile = profile_manager()->CreateTestingProfile(
            name, IdentityTestEnvironmentProfileAdaptor::
                      GetIdentityTestEnvironmentFactories());
        IdentityTestEnvironmentProfileAdaptor adaptor(profile);
        const GaiaId gaia_id = adaptor.identity_test_env()
                                   ->MakePrimaryAccountAvailable(
                                       email, signin::ConsentLevel::kSignin)
                                   .GetGaiaId();
        if (tag) {
          SigninPrefs(*profile->GetPrefs())
              .SetAccountSwitchingTag(gaia_id, *tag, base::Time::Now());
        }
        return profile;
      };

  TestingProfile* untagged_profile =
      create_profile("Untagged", "untagged@gmail.com", std::nullopt);
  TestingProfile* switched_from_profile =
      create_profile("SwitchedFrom", "original@gmail.com",
                     SigninPrefs::AccountSwitchingTag::kSwitchedFrom);
  TestingProfile* switched_to_profile =
      create_profile("SwitchedTo", "target@gmail.com",
                     SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  ProfileManager* pm = profile_manager()->profile_manager();
  pm->NotifyOnProfileMarkedForPermanentDeletion(untagged_profile);
  histograms()->ExpectTotalCount("Signin.AccountSwitching.ProfileDeleted", 0);

  pm->NotifyOnProfileMarkedForPermanentDeletion(switched_from_profile);
  pm->NotifyOnProfileMarkedForPermanentDeletion(switched_to_profile);
  histograms()->ExpectBucketCount(
      "Signin.AccountSwitching.ProfileDeleted",
      SigninPrefs::AccountSwitchingTag::kSwitchedFrom, 1);
  histograms()->ExpectBucketCount("Signin.AccountSwitching.ProfileDeleted",
                                  SigninPrefs::AccountSwitchingTag::kSwitchedTo,
                                  1);
  histograms()->ExpectTotalCount("Signin.AccountSwitching.ProfileDeleted", 2);
}

TEST_F(ProfileActivityMetricsRecorderTest, ProfileState) {
  Profile* regular_profile = profile_manager()->CreateTestingProfile("p1");
  Profile* guest_profile = profile_manager()->CreateGuestProfile();
  histograms()->ExpectTotalCount("Profile.State.LastUsed_All", 0);

  ActivateBrowser(regular_profile);
  histograms()->ExpectTotalCount("Profile.State.LastUsed_All", 1);
  // This is somehow important for the session to end later in the test.
  SimulateUserEvent();

  // Repeating the same thing immediately has no impact.
  ActivateBrowser(regular_profile);
  histograms()->ExpectTotalCount("Profile.State.LastUsed_All", 1);

  // Repeating the same thing immediately has no impact (neither for any other
  // profile).
  ActivateGuestBrowser(guest_profile);
  histograms()->ExpectTotalCount("Profile.State.LastUsed_All", 1);

  // Stay inactive so the session ends and stay inactive long after that.
  task_environment()->FastForwardBy(kInactivityTimeout * 2 +
                                    kLongTimeOfInactivity);

  // Now we get another record (no matter which profile triggers that).
  ActivateBrowser(regular_profile);
  histograms()->ExpectTotalCount("Profile.State.LastUsed_All", 2);

  // Repeating the same thing immediately has no impact.
  ActivateBrowser(regular_profile);
  histograms()->ExpectTotalCount("Profile.State.LastUsed_All", 2);
}
