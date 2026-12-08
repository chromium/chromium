// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profile_metrics.h"

#include <array>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_prefs.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#endif

namespace {

struct ProfileConfig {
  std::u16string gaia_name;
  bool active = true;
  SigninState signin_state = SigninState::kNotSignedIn;
  bool supervised = false;
  bool managed = false;
};

struct ProfileMetricsParam {
  std::vector<ProfileConfig> profiles;
  int expected_managed_profile_count = 0;
  int expected_signed_in_profile_count = 0;
  int expected_active_profile_count = 0;
};

const ProfileMetricsParam profile_metrics_test_params[] = {
    // Single signed out active profile
    {.profiles = {ProfileConfig()}, .expected_active_profile_count = 1},
    // Inactive profile.
    {.profiles = {{.active = false}}},
    // Supervised profile.
    {.profiles = {{.supervised = true}},
     .expected_managed_profile_count = 1,
     .expected_active_profile_count = 1},
    // Signed-in profile without sync consent.
    {.profiles = {{.signin_state =
                       SigninState::kSignedInWithUnconsentedPrimaryAccount}},
     .expected_signed_in_profile_count = 1,
     .expected_active_profile_count = 1},
    // Syncing profile.
    {.profiles = {{.signin_state =
                       SigninState::kSignedInWithConsentedPrimaryAccount}},
     .expected_signed_in_profile_count = 1,
     .expected_active_profile_count = 1},
    // With Gaia name.
    {
        .profiles = {{.gaia_name = u"FirstName"}},
        .expected_active_profile_count = 1,
    },
    // Multiple profiles with various states.
    {
        .profiles = {{.active = false},
                     {.signin_state =
                          SigninState::kSignedInWithConsentedPrimaryAccount,
                      .supervised = true},
                     {.gaia_name = u"Name1", .active = false},
                     {.gaia_name = u"Name2",
                      .signin_state =
                          SigninState::kSignedInWithUnconsentedPrimaryAccount}},
        .expected_managed_profile_count = 1,
        .expected_signed_in_profile_count = 2,
        .expected_active_profile_count = 2,
    },
    // Duplicate Gaia name (non-managed).
    {
        .profiles = {{.gaia_name = u"Name"}, {.gaia_name = u"Name"}},
        .expected_active_profile_count = 2,
    },
    // Duplicate Gaia name (managed).
    {
        .profiles = {{.gaia_name = u"Name"},
                     {.gaia_name = u"Name", .managed = true}},
        .expected_active_profile_count = 2,
    },
    // Duplicate Gaia name: non-managed takes priority over managed.
    {
        .profiles = {{.gaia_name = u"Name"},
                     {.gaia_name = u"Name"},
                     {.gaia_name = u"Name", .managed = true}},
        .expected_active_profile_count = 3,
    },
    // Multiple names with mixed sharing status.
    {
        .profiles = {{ProfileConfig()},
                     {.gaia_name = u"Name1"},
                     {.gaia_name = u"Name1"},
                     {.gaia_name = u"Name2", .managed = true},
                     {.gaia_name = u"Name3"},
                     {.gaia_name = u"Name2", .managed = true},
                     {.gaia_name = u"Name4"},
                     {.gaia_name = u"Name1"}},
        .expected_active_profile_count = 8,
    },
};

}  // namespace

class ProfileMetricsParamsTest
    : public testing::TestWithParam<ProfileMetricsParam> {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
};

TEST_P(ProfileMetricsParamsTest, LogNumberOfProfiles) {
  ProfileAttributesStorage::RegisterPrefs(prefs_.registry());
  const ProfileMetricsParam test_param = GetParam();
  base::FilePath user_data_dir = base::FilePath(FILE_PATH_LITERAL("/Foo"));
  ProfileAttributesStorage storage(&prefs_, user_data_dir);

  int i = 0;
  for (const ProfileConfig& profile_config : test_param.profiles) {
    ProfileAttributesInitParams profile_init_params;
    base::FilePath profile_path = user_data_dir.AppendASCII(base::ToString(i));
    profile_init_params.profile_path = profile_path;
    profile_init_params.profile_name = u"profile name";
    storage.AddProfile(std::move(profile_init_params));
    ProfileAttributesEntry* entry =
        storage.GetProfileAttributesWithPath(profile_path);
    CHECK(entry);
    entry->SetGAIAGivenName(profile_config.gaia_name);
    if (profile_config.active) {
      entry->SetActiveTimeToNow();
    }
    if (profile_config.supervised) {
      entry->SetSupervisedUserId("supervised id");
    }
    switch (profile_config.signin_state) {
      case SigninState::kNotSignedIn:
        break;
      case SigninState::kSignedInWithUnconsentedPrimaryAccount:
        entry->SetAuthInfo(GaiaId("gaia"), u"email",
                           /*is_consented_primary_account=*/false);
        break;
      case SigninState::kSignedInWithConsentedPrimaryAccount:
        entry->SetAuthInfo(GaiaId("gaia"), u"email",
                           /*is_consented_primary_account=*/true);
        break;
    }
    entry->SetUserAcceptedAccountManagement(profile_config.managed);
    ++i;
  }

  base::HistogramTester histogram_tester;
  ProfileMetrics::LogNumberOfProfiles(&storage);

  histogram_tester.ExpectUniqueSample("Profile.NumberOfProfiles",
                                      test_param.profiles.size(), 1);
  histogram_tester.ExpectUniqueSample(
      "Profile.NumberOfSignedInProfiles2",
      test_param.expected_signed_in_profile_count, 1);
  histogram_tester.ExpectUniqueSample(
      "Profile.NumberOfSignedInProfiles2.1Day",
      test_param.expected_signed_in_profile_count, 1);
  histogram_tester.ExpectUniqueSample(
      "Profile.NumberOfSignedInProfiles2.7Days",
      test_param.expected_signed_in_profile_count, 1);
  histogram_tester.ExpectTotalCount("Profile.NumberOfSignedInProfiles", 0);
  histogram_tester.ExpectTotalCount("Profile.NumberOfSignedInProfiles.1Day", 0);
  histogram_tester.ExpectTotalCount("Profile.NumberOfSignedInProfiles.7Days",
                                    0);

  histogram_tester.ExpectUniqueSample("Profile.NumberOfManagedProfiles",
                                      test_param.expected_managed_profile_count,
                                      1);
  histogram_tester.ExpectUniqueSample("Profile.NumberOfManagedProfiles.1Day",
                                      test_param.expected_managed_profile_count,
                                      1);
  histogram_tester.ExpectUniqueSample("Profile.NumberOfManagedProfiles.7Days",
                                      test_param.expected_managed_profile_count,
                                      1);
#if BUILDFLAG(IS_ANDROID)
  // All profiles are considered active on Android.
  histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles",
                                      test_param.profiles.size(), 1);
  histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.1Day",
                                      test_param.profiles.size(), 1);
  histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.7Days",
                                      test_param.profiles.size(), 1);

  histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles", 0, 1);
  histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.1Day", 0,
                                      1);
  histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.7Days", 0,
                                      1);
#else
  histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles",
                                      test_param.expected_active_profile_count,
                                      1);
  histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.1Day",
                                      test_param.expected_active_profile_count,
                                      1);
  histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.7Days",
                                      test_param.expected_active_profile_count,
                                      1);

  histogram_tester.ExpectUniqueSample(
      "Profile.NumberOfUnusedProfiles",
      test_param.profiles.size() - test_param.expected_active_profile_count, 1);
  histogram_tester.ExpectUniqueSample(
      "Profile.NumberOfUnusedProfiles.1Day",
      test_param.profiles.size() - test_param.expected_active_profile_count, 1);
  histogram_tester.ExpectUniqueSample(
      "Profile.NumberOfUnusedProfiles.7Days",
      test_param.profiles.size() - test_param.expected_active_profile_count, 1);
#endif  // BUILDFLAG(IS_ANDROID)
}

INSTANTIATE_TEST_SUITE_P(,
                         ProfileMetricsParamsTest,
                         testing::ValuesIn(profile_metrics_test_params));

#if !BUILDFLAG(IS_ANDROID)
TEST(ProfileMetrics, ThresholdTest) {
  content::BrowserTaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple prefs_;
  ProfileAttributesStorage::RegisterPrefs(prefs_.registry());

  base::FilePath user_data_dir = base::FilePath(FILE_PATH_LITERAL("/Foo"));
  ProfileAttributesStorage storage(&prefs_, user_data_dir);
  // Create 2 profiles.
  base::FilePath profile_path = user_data_dir.AppendASCII("profile");
  {
    ProfileAttributesInitParams profile_init_params;
    profile_init_params.profile_path = profile_path;
    profile_init_params.profile_name = u"profile";
    storage.AddProfile(std::move(profile_init_params));
  }

  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(profile_path);
  CHECK(entry);
  entry->SetActiveTimeToNow();
  entry->SetAuthInfo(GaiaId("gaia"), u"email",
                     /*is_consented_primary_account=*/false);

  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfProfiles", 1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.1Day",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.7Days",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles", 1, 1);

    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.1Day", 1, 1);
    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.7Days", 1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfSignedInProfiles2", 1,
                                        1);

    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.1Day",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.7Days",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles", 0, 1);
  }

  // Total fast forward: 2 Days.
  task_environment.FastForwardBy(base::Days(2));
  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfProfiles", 1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.1Day",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.7Days",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles", 1, 1);

    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.1Day", 0, 1);
    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.7Days", 1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfSignedInProfiles2", 1,
                                        1);

    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.1Day",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.7Days",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles", 0, 1);
  }

  // Total fast forward: 8 Days.
  task_environment.FastForwardBy(base::Days(6));
  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfProfiles", 1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.1Day",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.7Days",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles", 1, 1);

    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.1Day", 0, 1);
    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.7Days", 0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfSignedInProfiles2", 1,
                                        1);

    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.1Day",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.7Days",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles", 0, 1);
  }

  // Total fast forward: 29 Days.
  task_environment.FastForwardBy(base::Days(21));
  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfProfiles", 1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.1Day",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.7Days",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles", 0, 1);

    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.1Day", 0, 1);
    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.7Days", 0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfSignedInProfiles2", 0,
                                        1);

    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.1Day",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.7Days",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles", 1, 1);
  }

  // Make profile active now again, all histograms should record.
  entry->SetActiveTimeToNow();
  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfProfiles", 1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.1Day",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles.7Days",
                                        1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfActiveProfiles", 1, 1);

    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.1Day", 1, 1);
    histogram_tester.ExpectUniqueSample(
        "Profile.NumberOfSignedInProfiles2.7Days", 1, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfSignedInProfiles2", 1,
                                        1);

    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.1Day",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles.7Days",
                                        0, 1);
    histogram_tester.ExpectUniqueSample("Profile.NumberOfUnusedProfiles", 0, 1);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST(ProfileMetricsTest, LogProfileAvatar) {
  base::HistogramTester histogram_tester;

#if BUILDFLAG(IS_ANDROID)
  ProfileMetrics::LogProfileAvatarOnLoad(/*icon_index=*/0);
  histogram_tester.ExpectUniqueSample("Profile.AvatarOnLoad",
                                      ProfileMetrics::AVATAR_GENERIC, 1);
#else
  ProfileMetrics::LogProfileAvatarOnLoad(
      /*icon_index=*/profiles::GetPlaceholderAvatarIndex());
  histogram_tester.ExpectUniqueSample("Profile.AvatarOnLoad",
                                      ProfileMetrics::AVATAR_PLACEHOLDER, 1);
#endif

  ProfileMetrics::LogProfileAvatarOnLoad(/*icon_index=*/SIZE_MAX);
  histogram_tester.ExpectBucketCount("Profile.AvatarOnLoad",
                                     ProfileMetrics::AVATAR_GAIA, 1);
  histogram_tester.ExpectTotalCount("Profile.AvatarOnLoad", 2);

  ProfileMetrics::LogProfileAvatarSelection(/*icon_index=*/27);
  histogram_tester.ExpectUniqueSample("Profile.Avatar",
                                      ProfileMetrics::AVATAR_ORIGAMI_CAT, 1);
}

TEST(ProfileMetricsTest, AccountSwitchingActiveProfilesUntaggedEmitsNothing) {
  content::BrowserTaskEnvironment task_environment;
  TestingPrefServiceSimple prefs;
  ProfileAttributesStorage::RegisterPrefs(prefs.registry());
  const base::FilePath user_data_dir(FILE_PATH_LITERAL("/Foo"));
  ProfileAttributesStorage storage(&prefs, user_data_dir);

  // Empty storage emits nothing.
  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    EXPECT_TRUE(
        histogram_tester
            .GetTotalCountsForPrefix("Profile.ActiveProfiles.AccountSwitching")
            .empty());
  }

  // Active and inactive untagged profiles emit nothing.
  for (int i = 0; i < 2; ++i) {
    ProfileAttributesInitParams params;
    params.profile_path = user_data_dir.AppendASCII(base::ToString(i));
    params.profile_name = u"profile";
    storage.AddProfile(std::move(params));
  }
  storage.GetProfileAttributesWithPath(user_data_dir.AppendASCII("0"))
      ->SetActiveTimeToNow();

  base::HistogramTester histogram_tester;
  ProfileMetrics::LogNumberOfProfiles(&storage);
  EXPECT_TRUE(
      histogram_tester
          .GetTotalCountsForPrefix("Profile.ActiveProfiles.AccountSwitching")
          .empty());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST(ProfileMetricsTest,
     AccountSwitchingActiveProfilesTaggedButInactiveEmitsNothing) {
  content::BrowserTaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple prefs;
  ProfileAttributesStorage::RegisterPrefs(prefs.registry());
  const base::FilePath user_data_dir(FILE_PATH_LITERAL("/Foo"));
  ProfileAttributesStorage storage(&prefs, user_data_dir);

  ProfileAttributesInitParams params;
  const base::FilePath profile_path = user_data_dir.AppendASCII("profile");
  params.profile_path = profile_path;
  params.profile_name = u"profile";
  storage.AddProfile(std::move(params));
  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(profile_path);
  ASSERT_NE(entry, nullptr);
  entry->SetAccountSwitchingTag(SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  base::HistogramTester histogram_tester;
  ProfileMetrics::LogNumberOfProfiles(&storage);
  EXPECT_TRUE(
      histogram_tester
          .GetTotalCountsForPrefix("Profile.ActiveProfiles.AccountSwitching")
          .empty());
}

TEST(ProfileMetricsTest,
     AccountSwitchingActiveProfilesEmitsPerActiveTaggedProfile) {
  using Tag = SigninPrefs::AccountSwitchingTag;

  static constexpr struct {
    std::array<Tag, 4> active_tags;
    int expected_from;
    int expected_to;
    int expected_back;
  } kCases[] = {
      // Single tag.
      {{Tag::kSwitchedFrom, Tag::kNone, Tag::kNone, Tag::kNone}, 1, 0, 0},
      // Two active profiles with the same tag emit two samples for that tag.
      {{Tag::kSwitchedTo, Tag::kSwitchedTo, Tag::kNone, Tag::kNone}, 0, 2, 0},
      // Multiple distinct tags emit one sample per active tagged profile.
      {{Tag::kSwitchedFrom, Tag::kSwitchedTo, Tag::kNone, Tag::kNone}, 1, 1, 0},
      {{Tag::kSwitchedBack, Tag::kSwitchedBack, Tag::kNone, Tag::kNone},
       0,
       0,
       2},
      {{Tag::kSwitchedFrom, Tag::kSwitchedTo, Tag::kSwitchedBack, Tag::kNone},
       1,
       1,
       1},
      // Mix of duplicate and distinct tags.
      {{Tag::kSwitchedFrom, Tag::kSwitchedTo, Tag::kSwitchedTo,
        Tag::kSwitchedBack},
       1,
       2,
       1},
  };

  static constexpr std::array<const char*, 3> kHistograms = {
      "Profile.ActiveProfiles.AccountSwitching.1Day",
      "Profile.ActiveProfiles.AccountSwitching.7Days",
      "Profile.ActiveProfiles.AccountSwitching",
  };

  content::BrowserTaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  const base::FilePath user_data_dir(FILE_PATH_LITERAL("/Foo"));

  for (const auto& test_case : kCases) {
    TestingPrefServiceSimple prefs;
    ProfileAttributesStorage::RegisterPrefs(prefs.registry());
    ProfileAttributesStorage storage(&prefs, user_data_dir);

    for (size_t i = 0; i < test_case.active_tags.size(); ++i) {
      ProfileAttributesInitParams params;
      const base::FilePath path = user_data_dir.AppendASCII(base::ToString(i));
      params.profile_path = path;
      params.profile_name = u"profile";
      storage.AddProfile(std::move(params));
      ProfileAttributesEntry* entry =
          storage.GetProfileAttributesWithPath(path);
      ASSERT_NE(entry, nullptr);
      entry->SetAccountSwitchingTag(test_case.active_tags[i]);
      entry->SetActiveTimeToNow();
    }

    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    const int expected_total = test_case.expected_from + test_case.expected_to +
                               test_case.expected_back;
    for (const char* histogram : kHistograms) {
      histogram_tester.ExpectBucketCount(histogram, Tag::kNone, 0);
      histogram_tester.ExpectBucketCount(histogram, Tag::kSwitchedFrom,
                                         test_case.expected_from);
      histogram_tester.ExpectBucketCount(histogram, Tag::kSwitchedTo,
                                         test_case.expected_to);
      histogram_tester.ExpectBucketCount(histogram, Tag::kSwitchedBack,
                                         test_case.expected_back);
      histogram_tester.ExpectTotalCount(histogram, expected_total);
    }
  }
}

TEST(ProfileMetricsTest, AccountSwitchingActiveProfilesTimeWindows) {
  using Tag = SigninPrefs::AccountSwitchingTag;

  content::BrowserTaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple prefs;
  ProfileAttributesStorage::RegisterPrefs(prefs.registry());
  const base::FilePath user_data_dir(FILE_PATH_LITERAL("/Foo"));
  ProfileAttributesStorage storage(&prefs, user_data_dir);

  auto add_tagged_profile = [&](const std::string& name, Tag tag) {
    ProfileAttributesInitParams params;
    const base::FilePath path = user_data_dir.AppendASCII(name);
    params.profile_path = path;
    params.profile_name = u"profile";
    storage.AddProfile(std::move(params));
    ProfileAttributesEntry* entry = storage.GetProfileAttributesWithPath(path);
    CHECK(entry);
    entry->SetAccountSwitchingTag(tag);
    entry->SetActiveTimeToNow();
  };

  // T=0: SwitchedFrom active.
  add_tagged_profile("from", Tag::kSwitchedFrom);
  // T=2d: SwitchedTo active.
  task_environment.FastForwardBy(base::Days(2));
  add_tagged_profile("to", Tag::kSwitchedTo);
  // T=8d: SwitchedBack active.
  task_environment.FastForwardBy(base::Days(6));
  add_tagged_profile("back", Tag::kSwitchedBack);

  // At T=8d: ages are from=8d, to=6d, back=0d.
  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    histogram_tester.ExpectUniqueSample(
        "Profile.ActiveProfiles.AccountSwitching.1Day", Tag::kSwitchedBack, 1);

    histogram_tester.ExpectBucketCount(
        "Profile.ActiveProfiles.AccountSwitching.7Days", Tag::kSwitchedTo, 1);
    histogram_tester.ExpectBucketCount(
        "Profile.ActiveProfiles.AccountSwitching.7Days", Tag::kSwitchedBack, 1);
    histogram_tester.ExpectTotalCount(
        "Profile.ActiveProfiles.AccountSwitching.7Days", 2);

    histogram_tester.ExpectBucketCount(
        "Profile.ActiveProfiles.AccountSwitching", Tag::kSwitchedFrom, 1);
    histogram_tester.ExpectBucketCount(
        "Profile.ActiveProfiles.AccountSwitching", Tag::kSwitchedTo, 1);
    histogram_tester.ExpectBucketCount(
        "Profile.ActiveProfiles.AccountSwitching", Tag::kSwitchedBack, 1);
    histogram_tester.ExpectTotalCount("Profile.ActiveProfiles.AccountSwitching",
                                      3);
  }

  // At T=10d: ages are from=10d, to=8d, back=2d.
  task_environment.FastForwardBy(base::Days(2));
  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    histogram_tester.ExpectTotalCount(
        "Profile.ActiveProfiles.AccountSwitching.1Day", 0);
    histogram_tester.ExpectUniqueSample(
        "Profile.ActiveProfiles.AccountSwitching.7Days", Tag::kSwitchedBack, 1);
    histogram_tester.ExpectBucketCount(
        "Profile.ActiveProfiles.AccountSwitching", Tag::kSwitchedFrom, 1);
    histogram_tester.ExpectBucketCount(
        "Profile.ActiveProfiles.AccountSwitching", Tag::kSwitchedTo, 1);
    histogram_tester.ExpectBucketCount(
        "Profile.ActiveProfiles.AccountSwitching", Tag::kSwitchedBack, 1);
    histogram_tester.ExpectTotalCount("Profile.ActiveProfiles.AccountSwitching",
                                      3);
  }

  // At T=31d: ages are from=31d, to=29d, back=23d.
  task_environment.FastForwardBy(base::Days(21));
  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    histogram_tester.ExpectTotalCount(
        "Profile.ActiveProfiles.AccountSwitching.1Day", 0);
    histogram_tester.ExpectTotalCount(
        "Profile.ActiveProfiles.AccountSwitching.7Days", 0);
    histogram_tester.ExpectUniqueSample(
        "Profile.ActiveProfiles.AccountSwitching", Tag::kSwitchedBack, 1);
  }

  // At T=37d: ages are from=37d, to=35d, back=29d (all inactive -> no samples).
  task_environment.FastForwardBy(base::Days(6));
  {
    base::HistogramTester histogram_tester;
    ProfileMetrics::LogNumberOfProfiles(&storage);
    EXPECT_TRUE(
        histogram_tester
            .GetTotalCountsForPrefix("Profile.ActiveProfiles.AccountSwitching")
            .empty());
  }
}
#else
TEST(ProfileMetricsTest, AccountSwitchingActiveProfilesNoOpWithoutDice) {
  content::BrowserTaskEnvironment task_environment;
  TestingPrefServiceSimple prefs;
  ProfileAttributesStorage::RegisterPrefs(prefs.registry());
  const base::FilePath user_data_dir(FILE_PATH_LITERAL("/Foo"));
  ProfileAttributesStorage storage(&prefs, user_data_dir);

  ProfileAttributesInitParams params;
  const base::FilePath profile_path = user_data_dir.AppendASCII("profile");
  params.profile_path = profile_path;
  params.profile_name = u"profile";
  storage.AddProfile(std::move(params));
  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(profile_path);
  ASSERT_NE(entry, nullptr);
  entry->SetAccountSwitchingTag(SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  entry->SetActiveTimeToNow();

  base::HistogramTester histogram_tester;
  ProfileMetrics::LogNumberOfProfiles(&storage);
  EXPECT_TRUE(
      histogram_tester
          .GetTotalCountsForPrefix("Profile.ActiveProfiles.AccountSwitching")
          .empty());
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
