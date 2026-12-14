// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profile_load_tracker_win.h"

#include <memory>
#include <optional>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/strcat.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/win/windows_types.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

std::optional<base::File> CreateTestFile(const base::FilePath& path) {
  base::File file(path,
                  base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  if (file.IsValid()) {
    return file;
  }
  return std::nullopt;
}

const char kHistogramSuffix[] = "Regular";

}  // namespace

class ProfileLoadTrackerWinTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    feature_list_.InitAndEnableFeature(features::kProfileLoadTracker);
  }

  base::FilePath GetProfilePath() { return temp_dir_.GetPath(); }

  std::unique_ptr<TestingProfile> BuildProfile(
      const base::FilePath& profile_path) {
    TestingProfile::Builder builder;
    builder.SetPath(profile_path);
    builder.EnableProfileLoadTracker();
    return builder.Build();
  }

  base::ScopedTempDir temp_dir_;
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ProfileLoadTrackerWinTest, NoCrash) {
  base::HistogramTester histogram_tester;
  base::FilePath profile_path = GetProfilePath();

  {
    TestingProfile::Builder builder;
    builder.SetPath(profile_path);
    builder.EnableProfileLoadTracker();
    std::unique_ptr<TestingProfile> profile = builder.Build();

    histogram_tester.ExpectUniqueSample(
        base::StrCat(
            {"Profile.Windows.ProfilePreviousExitStatus.", kHistogramSuffix}),
        static_cast<int>(ProfilePreviousExitStatus::kNoCrash), 1);

    EXPECT_TRUE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
    EXPECT_TRUE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kLockFileName)));
  }

  // After destruction
  EXPECT_FALSE(base::PathExists(
      profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
  EXPECT_FALSE(
      base::PathExists(profile_path.Append(ProfileLoadTracker::kLockFileName)));
}

TEST_F(ProfileLoadTrackerWinTest, Dirty) {
  base::FilePath profile_path = GetProfilePath();
  EXPECT_TRUE(
      CreateTestFile(profile_path.Append(ProfileLoadTracker::kDirtyFileName))
          .has_value());

  base::HistogramTester histogram_tester;
  {
    TestingProfile::Builder builder;
    builder.SetPath(profile_path);
    builder.EnableProfileLoadTracker();
    std::unique_ptr<TestingProfile> profile = builder.Build();

    histogram_tester.ExpectUniqueSample(
        base::StrCat(
            {"Profile.Windows.ProfilePreviousExitStatus.", kHistogramSuffix}),
        static_cast<int>(ProfilePreviousExitStatus::kDirty), 1);

    EXPECT_TRUE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kWaitingForCrashAckFileName)));
    EXPECT_TRUE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
  }

  EXPECT_FALSE(base::PathExists(
      profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
  EXPECT_TRUE(base::PathExists(
      profile_path.Append(ProfileLoadTracker::kWaitingForCrashAckFileName)));
}

TEST_F(ProfileLoadTrackerWinTest, DirtyWaitingForAck) {
  base::FilePath profile_path = GetProfilePath();
  EXPECT_TRUE(
      CreateTestFile(profile_path.Append(ProfileLoadTracker::kDirtyFileName))
          .has_value());
  EXPECT_TRUE(
      CreateTestFile(
          profile_path.Append(ProfileLoadTracker::kWaitingForCrashAckFileName))
          .has_value());

  base::HistogramTester histogram_tester;
  {
    TestingProfile::Builder builder;
    builder.SetPath(profile_path);
    builder.EnableProfileLoadTracker();
    std::unique_ptr<TestingProfile> profile = builder.Build();

    histogram_tester.ExpectUniqueSample(
        base::StrCat(
            {"Profile.Windows.ProfilePreviousExitStatus.", kHistogramSuffix}),
        static_cast<int>(ProfilePreviousExitStatus::kDirtyDidNotAck), 1);
  }
  EXPECT_FALSE(base::PathExists(
      profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
  EXPECT_TRUE(base::PathExists(
      profile_path.Append(ProfileLoadTracker::kWaitingForCrashAckFileName)));
}

TEST_F(ProfileLoadTrackerWinTest, LoadedFineWaitingForAck) {
  base::FilePath profile_path = GetProfilePath();
  EXPECT_TRUE(
      CreateTestFile(
          profile_path.Append(ProfileLoadTracker::kWaitingForCrashAckFileName))
          .has_value());

  base::HistogramTester histogram_tester;
  {
    TestingProfile::Builder builder;
    builder.SetPath(profile_path);
    builder.EnableProfileLoadTracker();
    std::unique_ptr<TestingProfile> profile = builder.Build();

    histogram_tester.ExpectUniqueSample(
        base::StrCat(
            {"Profile.Windows.ProfilePreviousExitStatus.", kHistogramSuffix}),
        static_cast<int>(ProfilePreviousExitStatus::kNoCrashDidNotAck), 1);

    EXPECT_TRUE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
  }
  EXPECT_FALSE(base::PathExists(
      profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
  EXPECT_TRUE(base::PathExists(
      profile_path.Append(ProfileLoadTracker::kWaitingForCrashAckFileName)));
}

TEST_F(ProfileLoadTrackerWinTest,
       EndSessionClearsDirtyAndPreventsDoubleDelete) {
  base::FilePath profile_path = GetProfilePath();
  base::HistogramTester histogram_tester;

  {
    std::unique_ptr<TestingProfile> profile = BuildProfile(profile_path);

    EXPECT_TRUE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
    EXPECT_TRUE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kLockFileName)));

    // Simulate WM_ENDSESSION flushing before process termination.
    chrome::NotifySessionEndingCallbacksForTesting();

    EXPECT_FALSE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
    EXPECT_FALSE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kLockFileName)));
    histogram_tester.ExpectUniqueSample(
        base::StrCat({"Profile.Windows.DeleteDirtyResult.", kHistogramSuffix}),
        ERROR_SUCCESS, 1);
  }

  // Destructor must not double-delete or emit a second DeleteDirtyResult.
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Profile.Windows.DeleteDirtyResult.", kHistogramSuffix}),
      ERROR_SUCCESS, 1);

  // Subsequent launch after WM_ENDSESSION sees a clean exit and does not create
  // Profile.waiting_for_crash_ack.
  base::HistogramTester relaunch_histograms;
  {
    std::unique_ptr<TestingProfile> profile = BuildProfile(profile_path);

    relaunch_histograms.ExpectUniqueSample(
        base::StrCat(
            {"Profile.Windows.ProfilePreviousExitStatus.", kHistogramSuffix}),
        static_cast<int>(ProfilePreviousExitStatus::kNoCrash), 1);
    EXPECT_FALSE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kWaitingForCrashAckFileName)));
  }
}

TEST_F(ProfileLoadTrackerWinTest, EndSessionPreservesWaitingForCrashAck) {
  base::FilePath profile_path = GetProfilePath();
  EXPECT_TRUE(
      CreateTestFile(profile_path.Append(ProfileLoadTracker::kDirtyFileName))
          .has_value());

  {
    // Previous session crashed; user does not ack the bubble before
    // WM_ENDSESSION arrives.
    std::unique_ptr<TestingProfile> profile = BuildProfile(profile_path);
    EXPECT_TRUE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kWaitingForCrashAckFileName)));

    chrome::NotifySessionEndingCallbacksForTesting();

    EXPECT_FALSE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
    EXPECT_TRUE(base::PathExists(
        profile_path.Append(ProfileLoadTracker::kWaitingForCrashAckFileName)));
  }

  // Next launch should accurately record kNoCrashDidNotAck.
  base::HistogramTester relaunch_histograms;
  {
    std::unique_ptr<TestingProfile> profile = BuildProfile(profile_path);
    relaunch_histograms.ExpectUniqueSample(
        base::StrCat(
            {"Profile.Windows.ProfilePreviousExitStatus.", kHistogramSuffix}),
        static_cast<int>(ProfilePreviousExitStatus::kNoCrashDidNotAck), 1);
  }
}

TEST_F(ProfileLoadTrackerWinTest, EndSessionNoOpWhenLockFailed) {
  base::FilePath profile_path = GetProfilePath();
  std::optional<base::File> lock_file =
      CreateTestFile(profile_path.Append(ProfileLoadTracker::kLockFileName));
  ASSERT_TRUE(lock_file.has_value());
  base::FilePath dirty_path =
      profile_path.Append(ProfileLoadTracker::kDirtyFileName);
  EXPECT_TRUE(CreateTestFile(dirty_path).has_value());

  base::HistogramTester histogram_tester;
  {
    std::unique_ptr<TestingProfile> profile = BuildProfile(profile_path);

    chrome::NotifySessionEndingCallbacksForTesting();

    // Without Profile.lock, another process's Profile.dirty must be untouched.
    EXPECT_TRUE(base::PathExists(dirty_path));
    histogram_tester.ExpectTotalCount(
        base::StrCat({"Profile.Windows.DeleteDirtyResult.", kHistogramSuffix}),
        0);
  }
}

TEST_F(ProfileLoadTrackerWinTest,
       EndSessionCleansAllLiveTrackersAndSkipsDestroyed) {
  base::ScopedTempDir dir_live_1;
  base::ScopedTempDir dir_live_2;
  base::ScopedTempDir dir_destroyed;
  ASSERT_TRUE(dir_live_1.CreateUniqueTempDir());
  ASSERT_TRUE(dir_live_2.CreateUniqueTempDir());
  ASSERT_TRUE(dir_destroyed.CreateUniqueTempDir());

  base::HistogramTester histogram_tester;
  std::unique_ptr<TestingProfile> live_1 = BuildProfile(dir_live_1.GetPath());
  std::unique_ptr<TestingProfile> live_2 = BuildProfile(dir_live_2.GetPath());
  {
    std::unique_ptr<TestingProfile> destroyed =
        BuildProfile(dir_destroyed.GetPath());
  }
  // Destroyed profile already cleaned up its own dirty file once.
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Profile.Windows.DeleteDirtyResult.", kHistogramSuffix}),
      ERROR_SUCCESS, 1);

  // SessionEnding must clean up both remaining live trackers without touching
  // the already-destroyed subscription.
  chrome::NotifySessionEndingCallbacksForTesting();

  EXPECT_FALSE(base::PathExists(
      dir_live_1.GetPath().Append(ProfileLoadTracker::kDirtyFileName)));
  EXPECT_FALSE(base::PathExists(
      dir_live_2.GetPath().Append(ProfileLoadTracker::kDirtyFileName)));
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Profile.Windows.DeleteDirtyResult.", kHistogramSuffix}),
      ERROR_SUCCESS, 3);
}

TEST_F(ProfileLoadTrackerWinTest, Acquired) {
  base::HistogramTester histogram_tester;
  {
    TestingProfile::Builder builder;
    builder.SetPath(GetProfilePath());
    builder.EnableProfileLoadTracker();
    std::unique_ptr<TestingProfile> profile = builder.Build();

    histogram_tester.ExpectUniqueSample(
        base::StrCat({"Profile.Windows.ProfileLockStatus.", kHistogramSuffix}),
        static_cast<int>(ProfileLockStatus::kAcquired), 1);
  }
}

TEST_F(ProfileLoadTrackerWinTest, AcquiredSystemCrash) {
  base::FilePath profile_path = GetProfilePath();
  CreateTestFile(profile_path.Append(ProfileLoadTracker::kLockFileName));

  base::HistogramTester histogram_tester;
  {
    TestingProfile::Builder builder;
    builder.SetPath(profile_path);
    builder.EnableProfileLoadTracker();
    std::unique_ptr<TestingProfile> profile = builder.Build();

    histogram_tester.ExpectUniqueSample(
        base::StrCat({"Profile.Windows.ProfileLockStatus.", kHistogramSuffix}),
        static_cast<int>(ProfileLockStatus::kAcquiredSystemCrash), 1);
  }
}

TEST_F(ProfileLoadTrackerWinTest, FailedInUse) {
  base::FilePath profile_path = GetProfilePath();
  std::optional<base::File> lock_file =
      CreateTestFile(profile_path.Append(ProfileLoadTracker::kLockFileName));
  EXPECT_TRUE(lock_file.has_value());

  base::HistogramTester histogram_tester;
  {
    TestingProfile::Builder builder;
    builder.SetPath(profile_path);
    builder.EnableProfileLoadTracker();
    std::unique_ptr<TestingProfile> profile = builder.Build();

    histogram_tester.ExpectUniqueSample(
        base::StrCat({"Profile.Windows.ProfileLockStatus.", kHistogramSuffix}),
        static_cast<int>(ProfileLockStatus::kFailedInUse), 1);
  }
}

TEST_F(ProfileLoadTrackerWinTest, FailedUnknown) {
  base::FilePath profile_path = GetProfilePath();
  ASSERT_TRUE(base::CreateDirectory(
      profile_path.Append(ProfileLoadTracker::kLockFileName)));

  base::HistogramTester histogram_tester;
  {
    TestingProfile::Builder builder;
    builder.SetPath(profile_path);
    builder.EnableProfileLoadTracker();
    std::unique_ptr<TestingProfile> profile = builder.Build();

    histogram_tester.ExpectUniqueSample(
        base::StrCat({"Profile.Windows.ProfileLockStatus.", kHistogramSuffix}),
        static_cast<int>(ProfileLockStatus::kFailedUnknown), 1);
  }
}

TEST(ProfileLoadTrackerTest, FeatureDisable) {
  base::ScopedTempDir temp_dir_;
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list;
  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  feature_list.InitAndDisableFeature(features::kProfileLoadTracker);

  base::FilePath profile_path = temp_dir_.GetPath();
  base::HistogramTester histogram_tester;

  TestingProfile::Builder builder;
  builder.SetPath(profile_path);
  builder.EnableProfileLoadTracker();
  std::unique_ptr<TestingProfile> profile = builder.Build();

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {"Profile.Windows.ProfilePreviousExitStatus.", kHistogramSuffix}),
      static_cast<int>(ProfilePreviousExitStatus::kNoCrash), 0);

  EXPECT_FALSE(base::PathExists(
      profile_path.Append(ProfileLoadTracker::kDirtyFileName)));
  EXPECT_FALSE(
      base::PathExists(profile_path.Append(ProfileLoadTracker::kLockFileName)));
}
