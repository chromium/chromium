// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/policy/skyvault/policy_utils.h"

#include <string>
#include <tuple>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/chrome_pref_names.h"
#include "base/files/file_path.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy::local_user_files {

class LocalUserFilesPolicyUtilsTest
    : public testing::Test,
      public testing::WithParamInterface<
          std::tuple</*enable_skyvault=*/bool, /*policy_value=*/bool>> {
 public:
  static std::string ParamToString(
      const testing::TestParamInfo<ParamType>& info) {
    auto [enable_skyvault, policy_value] = info.param;
    std::string name = enable_skyvault ? "SkyVaultEnabled" : "SkyVaultDisabled";
    name += policy_value ? "PolicyTrue" : "PolicyFalse";
    return name;
  }

  LocalUserFilesPolicyUtilsTest() {
    if (EnableSkyvault()) {
      scoped_feature_list_.InitAndEnableFeature(ash::features::kSkyVault);
    } else {
      scoped_feature_list_.InitAndDisableFeature(ash::features::kSkyVault);
    }
    local_state_.registry()->RegisterBooleanPref(
        ash::prefs::kLocalUserFilesAllowed, true);
  }
  ~LocalUserFilesPolicyUtilsTest() override = default;

 protected:
  bool EnableSkyvault() const { return std::get<0>(GetParam()); }
  bool PolicyValue() const { return std::get<1>(GetParam()); }

  void SetPolicyValue(bool local_user_files_allowed) {
    local_state_.SetManagedPref(ash::prefs::kLocalUserFilesAllowed,
                                base::Value(local_user_files_allowed));
  }

  TestingPrefServiceSimple local_state_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(LocalUserFilesPolicyUtilsTest, CheckPolicyValue) {
  // Before setting the policy, local files should always be allowed.
  ASSERT_TRUE(LocalUserFilesAllowed(local_state_));

  bool allowed = PolicyValue();
  SetPolicyValue(allowed);

  if (!EnableSkyvault()) {
    // Policy value doesn't matter.
    ASSERT_TRUE(LocalUserFilesAllowed(local_state_));
  } else {
    ASSERT_EQ(LocalUserFilesAllowed(local_state_), allowed);
  }
}

INSTANTIATE_TEST_SUITE_P(LocalUserFiles,
                         LocalUserFilesPolicyUtilsTest,
                         testing::Combine(
                             /*enable_skyvault=*/testing::Bool(),
                             /*policy_value=*/testing::Bool()),
                         LocalUserFilesPolicyUtilsTest::ParamToString);

class DownloadsDestinationUtilsTest : public testing::Test {
 public:
  DownloadsDestinationUtilsTest() {
    profile_prefs_.registry()->RegisterFilePathPref(
        ash::chrome_prefs::kDownloadDefaultDirectory, base::FilePath());
  }

 protected:
  void SetDownloadsPolicy(const std::string& destination) {
    profile_prefs_.SetManagedPref(ash::chrome_prefs::kDownloadDefaultDirectory,
                                  base::Value(destination));
  }

  TestingPrefServiceSimple profile_prefs_;
};

TEST_F(DownloadsDestinationUtilsTest, DownloadsDestination) {
  EXPECT_EQ(FileSaveDestination::kNotSpecified,
            GetDownloadsDestination(profile_prefs_));

  SetDownloadsPolicy("");
  EXPECT_EQ(FileSaveDestination::kDownloads,
            GetDownloadsDestination(profile_prefs_));

  SetDownloadsPolicy(kGoogleDrivePolicyVariableName);
  EXPECT_EQ(FileSaveDestination::kGoogleDrive,
            GetDownloadsDestination(profile_prefs_));

  SetDownloadsPolicy(kOneDrivePolicyVariableName);
  EXPECT_EQ(FileSaveDestination::kOneDrive,
            GetDownloadsDestination(profile_prefs_));
}

class ScreenCaptureDestinationUtilsTest : public testing::Test {
 public:
  ScreenCaptureDestinationUtilsTest() {
    profile_prefs_.registry()->RegisterStringPref(
        ash::prefs::kCaptureModePolicySavePath, std::string());
  }

 protected:
  void SetScreenCapturePolicy(const std::string& destination) {
    profile_prefs_.SetManagedPref(ash::prefs::kCaptureModePolicySavePath,
                                  base::Value(destination));
  }

  TestingPrefServiceSimple profile_prefs_;
  base::test::ScopedFeatureList scoped_feature_list_{ash::features::kSkyVault};
};

TEST_F(ScreenCaptureDestinationUtilsTest, ScreenCaptureDestination) {
  EXPECT_EQ(FileSaveDestination::kNotSpecified,
            GetScreenCaptureDestination(profile_prefs_));

  SetScreenCapturePolicy("");
  EXPECT_EQ(FileSaveDestination::kDownloads,
            GetScreenCaptureDestination(profile_prefs_));

  SetScreenCapturePolicy(kGoogleDrivePolicyVariableName);
  EXPECT_EQ(FileSaveDestination::kGoogleDrive,
            GetScreenCaptureDestination(profile_prefs_));

  SetScreenCapturePolicy(kOneDrivePolicyVariableName);
  EXPECT_EQ(FileSaveDestination::kOneDrive,
            GetScreenCaptureDestination(profile_prefs_));
}

class DownloadsDestinationUtilsTestWithSkyvault
    : public DownloadsDestinationUtilsTest {
 protected:
  base::test::ScopedFeatureList scoped_feature_list_{ash::features::kSkyVault};
};

TEST_F(DownloadsDestinationUtilsTestWithSkyvault, DownloadToTemp) {
  EXPECT_EQ(false, DownloadToTemp(profile_prefs_));

  SetDownloadsPolicy(kGoogleDrivePolicyVariableName);
  EXPECT_EQ(false, DownloadToTemp(profile_prefs_));

  SetDownloadsPolicy(kOneDrivePolicyVariableName);
  EXPECT_EQ(true, DownloadToTemp(profile_prefs_));
}

}  // namespace policy::local_user_files
