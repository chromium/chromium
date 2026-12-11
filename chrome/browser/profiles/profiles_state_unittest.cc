// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profiles_state.h"

#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync_preferences/pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/shared_preferences/shared_preferences_manager.h"
#include "base/json/values_util.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/preferences/android/chrome_shared_preferences.h"
#include "chrome/browser/startup_data.h"
#else
#include "chrome/browser/signin/signin_util.h"
#endif

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
#include "base/not_fatal_until.h"
#include "base/test/gtest_util.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#endif

namespace {

constexpr char kProfile1[] = "Profile 1";
#if BUILDFLAG(IS_ANDROID)
constexpr char kExistingProfile[] = "Profile 2";
#endif

#if !BUILDFLAG(IS_ANDROID)
// Params for the parameterized test IsGuestModeRequestedTest.
struct IsGuestModeRequestedTestParams {
  bool has_switch;
  bool pref_enforced;
  bool pref_enabled;
  bool expected_guest_mode_requested;
};

// clang-format off
const IsGuestModeRequestedTestParams kIsGuestModeRequestedParams[] {
  // has_switch | pref_enforced | pref_enabled | expected_guest_mode_requested
  {  true,        true,           true,          true},
  {  true,        true,           false,         false},
  {  true,        false,          true,          true},
  {  true,        false,          false,         false},
  {  false,       true,           true,          true},
  {  false,       true,           false,         false},
  {  false,       false,          true,          false},
  {  false,       false,          false,         false},
};
// clang-format on
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

#if !BUILDFLAG(IS_ANDROID)
class IsGuestModeRequestedTest
    : public testing::TestWithParam<IsGuestModeRequestedTestParams> {};

TEST_P(IsGuestModeRequestedTest, Requested) {
  TestingPrefServiceSimple local_state;
  local_state.registry()->RegisterBooleanPref(prefs::kBrowserGuestModeEnforced,
                                              false);
  local_state.registry()->RegisterBooleanPref(prefs::kBrowserGuestModeEnabled,
                                              false);
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  // Set parameters.
  IsGuestModeRequestedTestParams params = GetParam();
  local_state.SetBoolean(prefs::kBrowserGuestModeEnforced,
                         params.pref_enforced);
  local_state.SetBoolean(prefs::kBrowserGuestModeEnabled, params.pref_enabled);
  if (params.has_switch)
    command_line.AppendSwitch("guest");
  // Check expectation.
  EXPECT_EQ(params.expected_guest_mode_requested,
            profiles::IsGuestModeRequested(command_line, &local_state,
                                           /*show_warning=*/false));
}

INSTANTIATE_TEST_SUITE_P(ProfilesState,
                         IsGuestModeRequestedTest,
                         testing::ValuesIn(kIsGuestModeRequestedParams));

class IsGuestModeEnabledTest : public testing::TestWithParam<bool> {
 public:
  IsGuestModeEnabledTest()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {
    TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
        prefs::kBrowserGuestModeEnabled, BrowserGuestModePrefValue());
  }

  void SetUp() override { ASSERT_TRUE(profile_manager_.SetUp()); }

  void TearDown() override { profile_manager_.DeleteAllTestingProfiles(); }

  bool BrowserGuestModePrefValue() { return GetParam(); }

  bool HideGuestModeForSupervisedUsersFeatureEnabled() {
    return BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN);
  }

  Profile* CreateNormalProfile() {
    return CreateProfile(/*is_subject_to_parental_controls=*/false);
  }

  Profile* CreateSupervisedProfile() {
    return CreateProfile(/*is_subject_to_parental_controls=*/true);
  }

 private:
  Profile* CreateProfile(bool is_subject_to_parental_controls) {
    const std::string profile_name = base::StringPrintf(
        "Profile %zu",
        profile_manager_.profile_manager()->GetNumberOfProfiles());

    Profile* profile = profile_manager_.CreateTestingProfile(
        profile_name, std::unique_ptr<sync_preferences::PrefServiceSyncable>(),
        base::UTF8ToUTF16(profile_name),
        /*avatar_id=*/0, /*testing_factories=*/{},
        /*is_supervised_profile=*/is_subject_to_parental_controls,
        /*is_new_profile=*/std::nullopt,
        /*policy_service=*/std::nullopt,
        /*shared_url_loader_factory=*/nullptr);

    return profile;
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
};

TEST_P(IsGuestModeEnabledTest, NoProfiles) {
  EXPECT_EQ(profiles::IsGuestModeEnabled(), BrowserGuestModePrefValue());
}

TEST_P(IsGuestModeEnabledTest, OneNormalProfile) {
  Profile* profile = CreateNormalProfile();

  EXPECT_EQ(profiles::IsGuestModeEnabled(), BrowserGuestModePrefValue());
  EXPECT_EQ(profiles::IsGuestModeEnabled(*profile),
            BrowserGuestModePrefValue());
}

TEST_P(IsGuestModeEnabledTest, OneSupervisedProfile) {
  Profile* profile = CreateSupervisedProfile();

  EXPECT_EQ(profiles::IsGuestModeEnabled(),
            BrowserGuestModePrefValue() &&
                !HideGuestModeForSupervisedUsersFeatureEnabled());
  EXPECT_EQ(profiles::IsGuestModeEnabled(*profile),
            BrowserGuestModePrefValue() &&
                !HideGuestModeForSupervisedUsersFeatureEnabled());
}

TEST_P(IsGuestModeEnabledTest, MixedProfiles) {
  Profile* normal_profile = CreateNormalProfile();
  Profile* supervised_profile = CreateSupervisedProfile();

  EXPECT_EQ(profiles::IsGuestModeEnabled(),
            BrowserGuestModePrefValue() &&
                !HideGuestModeForSupervisedUsersFeatureEnabled());
  EXPECT_EQ(profiles::IsGuestModeEnabled(*normal_profile),
            BrowserGuestModePrefValue());
  EXPECT_EQ(profiles::IsGuestModeEnabled(*supervised_profile),
            BrowserGuestModePrefValue() &&
                !HideGuestModeForSupervisedUsersFeatureEnabled());
}

INSTANTIATE_TEST_SUITE_P(ProfilesState,
                         IsGuestModeEnabledTest,
                         testing::Bool());

TEST(IsProfileLockedTest, NullBrowserProcess) {
  TestingBrowserProcess::DeleteInstance();
  ASSERT_EQ(nullptr, g_browser_process);
  EXPECT_FALSE(profiles::IsProfileLocked(base::FilePath::FromASCII(kProfile1)));
  TestingBrowserProcess::CreateInstance();
}

TEST(IsProfileLockedTest, NullProfileManager) {
  ASSERT_EQ(nullptr, TestingBrowserProcess::GetGlobal()->profile_manager());
  EXPECT_FALSE(profiles::IsProfileLocked(base::FilePath::FromASCII(kProfile1)));
}

TEST(IsProfileLockedTest, LockedAndUnlockedProfile) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  EXPECT_FALSE(profiles::IsProfileLocked(
      profile_manager.profiles_dir().AppendASCII("UnknownProfile")));

  Profile* profile = profile_manager.CreateTestingProfile(kProfile1);
  ASSERT_TRUE(profile);
  EXPECT_FALSE(profiles::IsProfileLocked(profile->GetPath()));

  signin_util::ScopedForceSigninSetterForTesting force_signin_setter(true);
  EXPECT_FALSE(profiles::IsProfileLocked(
      profile_manager.profiles_dir().AppendASCII("UnknownProfile")));
  EXPECT_FALSE(
      profiles::IsProfileLocked(ProfileManager::GetGuestProfilePath()));

  ProfileAttributesEntry* entry =
      profile_manager.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_NE(nullptr, entry);

  entry->LockForceSigninProfile(true);
  EXPECT_TRUE(profiles::IsProfileLocked(profile->GetPath()));

  entry->LockForceSigninProfile(false);
  EXPECT_FALSE(profiles::IsProfileLocked(profile->GetPath()));

  // A new unsigned-in profile created while ForceSignin is enabled starts
  // locked.
  Profile* new_profile = profile_manager.CreateTestingProfile("Profile 2");
  ASSERT_TRUE(new_profile);
  EXPECT_TRUE(profiles::IsProfileLocked(new_profile->GetPath()));
}

#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// On Android, multiple profiles are only enabled with kAndroidMultiprofile.
TEST(ProfilesStateTest, MultipleProfilesFollowAndroidMultiprofileFeature) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(chrome::android::kAndroidMultiprofile);
    EXPECT_TRUE(profiles::IsMultipleProfilesEnabled());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(chrome::android::kAndroidMultiprofile);
    EXPECT_FALSE(profiles::IsMultipleProfilesEnabled());
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

class GetLastUsedProfileBaseNameTest : public testing::Test {
 public:
  GetLastUsedProfileBaseNameTest() {
    local_state_.registry()->RegisterStringPref(prefs::kProfileLastUsed,
                                                std::string());
    local_state_.registry()->RegisterDictionaryPref(prefs::kProfileAttributes);
    local_state_.registry()->RegisterListPref(prefs::kProfilesDeleted);
#if BUILDFLAG(IS_ANDROID)
    feature_list_.InitAndEnableFeature(chrome::android::kAndroidMultiprofile);
#endif
  }

 protected:
  void SetLastUsedProfile(const std::string& base_name) {
    local_state_.SetString(prefs::kProfileLastUsed, base_name);
  }

  void AddKnownProfile(const std::string& base_name,
                       bool is_ephemeral = false) {
    base::DictValue entry;
    entry.Set(ProfileAttributesEntry::kProfileIsEphemeral, is_ephemeral);
    ScopedDictPrefUpdate(&local_state_, prefs::kProfileAttributes)
        ->Set(base_name, std::move(entry));
  }

  base::FilePath GetLastUsedProfileBaseName() {
    return profiles::GetLastUsedProfileBaseName(local_state_);
  }

#if BUILDFLAG(IS_ANDROID)
  void MarkProfileDeleted(const std::string& base_name) {
    ScopedListPrefUpdate(&local_state_, prefs::kProfilesDeleted)
        ->Append(base::FilePathToValue(base::FilePath::FromASCII(base_name)));
  }

  void TestProfileBaseNameForStartupImpl(
      bool multiprofile_enabled,
      const std::string& command_line_profile,
      const std::string& expected_profile);
#endif

  TestingPrefServiceSimple local_state_;
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list_;
#endif
};

TEST_F(GetLastUsedProfileBaseNameTest, ReturnsInitialProfileWhenUnset) {
  EXPECT_EQ(base::FilePath::FromASCII(chrome::kInitialProfile),
            GetLastUsedProfileBaseName());
}

TEST_F(GetLastUsedProfileBaseNameTest, IgnoresSystemProfile) {
  const std::string system_profile =
      base::FilePath(chrome::kSystemProfileDir).AsUTF8Unsafe();
  SetLastUsedProfile(system_profile);
  AddKnownProfile(system_profile);

  EXPECT_EQ(base::FilePath::FromASCII(chrome::kInitialProfile),
            GetLastUsedProfileBaseName());
}

TEST_F(GetLastUsedProfileBaseNameTest, ReturnsKnownLastUsedProfile) {
  SetLastUsedProfile(kProfile1);
  AddKnownProfile(kProfile1);

  EXPECT_EQ(base::FilePath::FromASCII(kProfile1), GetLastUsedProfileBaseName());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(GetLastUsedProfileBaseNameTest, AndroidForStartupIgnoresUnknownProfile) {
  SetLastUsedProfile(kProfile1);
  EXPECT_EQ(base::FilePath::FromASCII(chrome::kInitialProfile),
            profiles::GetLastUsedProfileBaseNameForStartup(local_state_));

  SetLastUsedProfile("..");
  EXPECT_EQ(base::FilePath::FromASCII(chrome::kInitialProfile),
            profiles::GetLastUsedProfileBaseNameForStartup(local_state_));
}

TEST_F(GetLastUsedProfileBaseNameTest,
       AndroidForStartupReturnsInitialProfileWhenDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(chrome::android::kAndroidMultiprofile);
  SetLastUsedProfile(kProfile1);
  AddKnownProfile(kProfile1);

  EXPECT_EQ(base::FilePath::FromASCII(chrome::kInitialProfile),
            profiles::GetLastUsedProfileBaseNameForStartup(local_state_));
}

TEST_F(GetLastUsedProfileBaseNameTest, IsProfileDirectoryEphemeralOrDeleted) {
  AddKnownProfile(kProfile1, /*is_ephemeral=*/false);
  AddKnownProfile("EphemeralProfile", /*is_ephemeral=*/true);
  // Dotted directory names must be looked up literally, not as dotted paths.
  AddKnownProfile("Profile.1", /*is_ephemeral=*/true);
  ScopedDictPrefUpdate(&local_state_, prefs::kProfileAttributes)
      ->Set("EmptyEntryProfile", base::DictValue());
  base::DictValue non_bool_entry;
  non_bool_entry.Set(ProfileAttributesEntry::kProfileIsEphemeral, "true");
  ScopedDictPrefUpdate(&local_state_, prefs::kProfileAttributes)
      ->Set("NonBoolEntryProfile", std::move(non_bool_entry));
  MarkProfileDeleted("DeletedProfile");

  auto is_ephemeral_or_deleted = [&](const char* base_name) {
    return profiles::IsProfileDirectoryEphemeralOrDeleted(
        local_state_, base::FilePath::FromASCII(base_name));
  };

  EXPECT_FALSE(is_ephemeral_or_deleted(kProfile1));
  EXPECT_FALSE(is_ephemeral_or_deleted("EmptyEntryProfile"));
  EXPECT_FALSE(is_ephemeral_or_deleted("NonBoolEntryProfile"));
  EXPECT_FALSE(is_ephemeral_or_deleted("UnknownProfile"));
  EXPECT_TRUE(is_ephemeral_or_deleted("EphemeralProfile"));
  EXPECT_TRUE(is_ephemeral_or_deleted("Profile.1"));
  EXPECT_TRUE(is_ephemeral_or_deleted("DeletedProfile"));

  // The initial ('Default') profile is never treated as ephemeral or deleted.
  AddKnownProfile(chrome::kInitialProfile, /*is_ephemeral=*/true);
  MarkProfileDeleted(chrome::kInitialProfile);
  EXPECT_FALSE(is_ephemeral_or_deleted(chrome::kInitialProfile));
}

// Ephemeral secondary profiles are deleted at startup, so they can't be used
// as the startup profile.
TEST_F(GetLastUsedProfileBaseNameTest,
       AndroidForStartupIgnoresEphemeralProfile) {
  SetLastUsedProfile(kProfile1);
  AddKnownProfile(kProfile1, /*is_ephemeral=*/true);

  EXPECT_EQ(base::FilePath::FromASCII(chrome::kInitialProfile),
            profiles::GetLastUsedProfileBaseNameForStartup(local_state_));
}

// Profiles pending deletion are deleted at startup, so they can't be used as
// the startup profile.
TEST_F(GetLastUsedProfileBaseNameTest, AndroidForStartupIgnoresDeletedProfile) {
  SetLastUsedProfile(kProfile1);
  AddKnownProfile(kProfile1);
  MarkProfileDeleted(kProfile1);

  EXPECT_EQ(base::FilePath::FromASCII(chrome::kInitialProfile),
            profiles::GetLastUsedProfileBaseNameForStartup(local_state_));
}

TEST_F(GetLastUsedProfileBaseNameTest, AndroidStartsWithLastUsedProfile) {
  TestProfileBaseNameForStartupImpl(/*multiprofile_enabled=*/true,
                                    /*command_line_profile=*/std::string(),
                                    /*expected_profile=*/kProfile1);
}

TEST_F(GetLastUsedProfileBaseNameTest,
       AndroidStartsWithInitialProfileWhenDisabled) {
  TestProfileBaseNameForStartupImpl(
      /*multiprofile_enabled=*/false,
      /*command_line_profile=*/kExistingProfile,
      /*expected_profile=*/chrome::kInitialProfile);
}

TEST_F(GetLastUsedProfileBaseNameTest, AndroidStartsWithCommandLineProfile) {
  TestProfileBaseNameForStartupImpl(/*multiprofile_enabled=*/true,
                                    /*command_line_profile=*/kExistingProfile,
                                    /*expected_profile=*/kExistingProfile);
}

TEST_F(GetLastUsedProfileBaseNameTest, AndroidStartsWithNewCommandLineProfile) {
  TestProfileBaseNameForStartupImpl(/*multiprofile_enabled=*/true,
                                    /*command_line_profile=*/"Profile 3",
                                    /*expected_profile=*/"Profile 3");
}

TEST_F(GetLastUsedProfileBaseNameTest,
       AndroidIgnoresInvalidCommandLineProfile) {
  const std::string invalid_profiles[] = {
      "/abs/path",
      "..",
      base::FilePath(chrome::kSystemProfileDir).AsUTF8Unsafe(),
      base::FilePath(chrome::kGuestProfileDir).AsUTF8Unsafe(),
  };
  for (const std::string& profile : invalid_profiles) {
    SCOPED_TRACE(profile);
    TestProfileBaseNameForStartupImpl(/*multiprofile_enabled=*/true,
                                      /*command_line_profile=*/profile,
                                      /*expected_profile=*/kProfile1);
  }
}

TEST_F(GetLastUsedProfileBaseNameTest,
       AndroidIgnoresEphemeralAndDeletedCommandLineProfiles) {
  SetLastUsedProfile(kProfile1);
  AddKnownProfile(kProfile1);
  AddKnownProfile("EphemeralProfile", /*is_ephemeral=*/true);
  MarkProfileDeleted("DeletedProfile");

  auto startup_profile_for_switch = [&](const std::string& switch_value) {
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    command_line.AppendSwitchASCII(switches::kProfileDirectory, switch_value);
    return StartupData::GetProfileBaseNameForStartup(local_state_, command_line,
                                                     base::FilePath());
  };

  // Ephemeral and deleted secondary profiles (even if already removed from
  // `kProfileAttributes`) fall through to the last used profile.
  EXPECT_EQ(base::FilePath::FromASCII(kProfile1),
            startup_profile_for_switch("EphemeralProfile"));
  EXPECT_EQ(base::FilePath::FromASCII(kProfile1),
            startup_profile_for_switch("DeletedProfile"));

  // The initial ('Default') profile is always allowed on Android.
  AddKnownProfile(chrome::kInitialProfile, /*is_ephemeral=*/true);
  MarkProfileDeleted(chrome::kInitialProfile);
  EXPECT_EQ(base::FilePath::FromASCII(chrome::kInitialProfile),
            startup_profile_for_switch(chrome::kInitialProfile));

  // If both the command-line profile and the last used profile are ephemeral or
  // pending deletion, startup falls back to the initial ('Default') profile.
  AddKnownProfile(kProfile1, /*is_ephemeral=*/true);
  EXPECT_EQ(base::FilePath::FromASCII(chrome::kInitialProfile),
            startup_profile_for_switch("DeletedProfile"));
}

void GetLastUsedProfileBaseNameTest::TestProfileBaseNameForStartupImpl(
    bool multiprofile_enabled,
    const std::string& command_line_profile,
    const std::string& expected_profile) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureState(chrome::android::kAndroidMultiprofile,
                                    multiprofile_enabled);
  SetLastUsedProfile(kProfile1);
  AddKnownProfile(kProfile1);
  AddKnownProfile(kExistingProfile);
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  if (!command_line_profile.empty()) {
    command_line.AppendSwitchASCII(switches::kProfileDirectory,
                                   command_line_profile);
  }

  EXPECT_EQ(base::FilePath::FromASCII(expected_profile),
            StartupData::GetProfileBaseNameForStartup(
                local_state_, command_line, base::FilePath()));
}

class LastUsedProfileBaseNameTest : public testing::Test {
 protected:
  void SetUp() override {
    GetSharedPrefs().RemoveKey(
        profiles::kLastUsedProfileBaseNameSharedPreferenceKey);
    PrefService* local_state =
        TestingBrowserProcess::GetGlobal()->local_state();
    local_state->ClearPref(prefs::kProfileLastUsed);
    local_state->ClearPref(prefs::kProfileAttributes);
    local_state->ClearPref(prefs::kProfilesDeleted);
  }

  void TearDown() override {
    GetSharedPrefs().RemoveKey(
        profiles::kLastUsedProfileBaseNameSharedPreferenceKey);
    PrefService* local_state =
        TestingBrowserProcess::GetGlobal()->local_state();
    local_state->ClearPref(prefs::kProfileLastUsed);
    local_state->ClearPref(prefs::kProfileAttributes);
    local_state->ClearPref(prefs::kProfilesDeleted);
  }

  // Returns a new instance each time, since it holds a local JNI reference.
  base::android::SharedPreferencesManager GetSharedPrefs() {
    return android::shared_preferences::GetChromeSharedPreferences();
  }

  void TestSetLastUsedProfileWritesBaseNameImpl(bool profile_exists);
};

TEST_F(LastUsedProfileBaseNameTest, OverwritesStaleBaseName) {
  GetSharedPrefs().WriteString(
      profiles::kLastUsedProfileBaseNameSharedPreferenceKey, "Profile 2");

  profiles::WriteLastUsedProfileBaseName(base::FilePath::FromASCII(kProfile1));

  EXPECT_EQ(kProfile1,
            GetSharedPrefs().ReadString(
                profiles::kLastUsedProfileBaseNameSharedPreferenceKey,
                std::string()));
}

TEST_F(LastUsedProfileBaseNameTest, SetLastUsedProfileWritesBaseName) {
  TestSetLastUsedProfileWritesBaseNameImpl(/*profile_exists=*/true);
}

TEST_F(LastUsedProfileBaseNameTest,
       SetLastUsedProfileWritesInitialProfileForUnknownProfile) {
  TestSetLastUsedProfileWritesBaseNameImpl(/*profile_exists=*/false);
}

TEST_F(LastUsedProfileBaseNameTest,
       SetLastUsedProfileWritesInitialProfileForEphemeralOrDeletedProfile) {
  base::test::ScopedFeatureList feature_list(
      chrome::android::kAndroidMultiprofile);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();

  // Ephemeral secondary profile falls back to initial profile in SharedPrefs.
  ScopedDictPrefUpdate(local_state, prefs::kProfileAttributes)
      ->Set(kProfile1, base::DictValue().Set(
                           ProfileAttributesEntry::kProfileIsEphemeral, true));
  profiles::SetLastUsedProfile(base::FilePath::FromASCII(kProfile1));
  EXPECT_EQ(chrome::kInitialProfile,
            GetSharedPrefs().ReadString(
                profiles::kLastUsedProfileBaseNameSharedPreferenceKey,
                std::string()));

  // Non-ephemeral secondary profile listed in `kProfilesDeleted` also falls
  // back to initial profile in SharedPrefs.
  ScopedDictPrefUpdate(local_state, prefs::kProfileAttributes)
      ->Set(kProfile1, base::DictValue());
  ScopedListPrefUpdate(local_state, prefs::kProfilesDeleted)
      ->Append(base::FilePathToValue(base::FilePath::FromASCII(kProfile1)));
  profiles::SetLastUsedProfile(base::FilePath::FromASCII(kProfile1));
  EXPECT_EQ(chrome::kInitialProfile,
            GetSharedPrefs().ReadString(
                profiles::kLastUsedProfileBaseNameSharedPreferenceKey,
                std::string()));
}

void LastUsedProfileBaseNameTest::TestSetLastUsedProfileWritesBaseNameImpl(
    bool profile_exists) {
  base::test::ScopedFeatureList feature_list(
      chrome::android::kAndroidMultiprofile);
  if (profile_exists) {
    ScopedDictPrefUpdate(TestingBrowserProcess::GetGlobal()->local_state(),
                         prefs::kProfileAttributes)
        ->Set(kProfile1, base::DictValue());
  }

  profiles::SetLastUsedProfile(base::FilePath::FromASCII(kProfile1));

  EXPECT_EQ(profile_exists ? kProfile1 : chrome::kInitialProfile,
            GetSharedPrefs().ReadString(
                profiles::kLastUsedProfileBaseNameSharedPreferenceKey,
                std::string()));
}

TEST_F(LastUsedProfileBaseNameTest,
       ReconcileAndroidStartupAcceptsMatchingCommandLineProfile) {
  base::test::ScopedFeatureList feature_list(
      chrome::android::kAndroidMultiprofile);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ScopedDictPrefUpdate(local_state, prefs::kProfileAttributes)
      ->Set(kProfile1, base::DictValue());
  const base::FilePath profile1 = base::FilePath::FromASCII(kProfile1);

  EXPECT_TRUE(
      profiles::ReconcileLastUsedProfileForAndroidStartup(profile1, profile1));
  EXPECT_EQ(kProfile1, local_state->GetString(prefs::kProfileLastUsed));
  EXPECT_EQ(kProfile1,
            GetSharedPrefs().ReadString(
                profiles::kLastUsedProfileBaseNameSharedPreferenceKey,
                std::string()));
}

TEST_F(LastUsedProfileBaseNameTest,
       ReconcileAndroidStartupRejectsMismatchedCommandLineProfile) {
  base::test::ScopedFeatureList feature_list(
      chrome::android::kAndroidMultiprofile);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetString(prefs::kProfileLastUsed, "DeletedProfile");
  const base::FilePath initial =
      base::FilePath::FromASCII(chrome::kInitialProfile);

  EXPECT_FALSE(profiles::ReconcileLastUsedProfileForAndroidStartup(
      initial, base::FilePath::FromASCII(kProfile1)));
  EXPECT_EQ(chrome::kInitialProfile,
            local_state->GetString(prefs::kProfileLastUsed));
  EXPECT_EQ(chrome::kInitialProfile,
            GetSharedPrefs().ReadString(
                profiles::kLastUsedProfileBaseNameSharedPreferenceKey,
                std::string()));
}

TEST_F(LastUsedProfileBaseNameTest,
       ReconcileAndroidStartupRepairsStaleLastUsedProfile) {
  base::test::ScopedFeatureList feature_list(
      chrome::android::kAndroidMultiprofile);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetString(prefs::kProfileLastUsed, kProfile1);
  const base::FilePath initial =
      base::FilePath::FromASCII(chrome::kInitialProfile);

  EXPECT_FALSE(profiles::ReconcileLastUsedProfileForAndroidStartup(
      initial, base::FilePath()));
  EXPECT_EQ(chrome::kInitialProfile,
            local_state->GetString(prefs::kProfileLastUsed));
  EXPECT_EQ(chrome::kInitialProfile,
            GetSharedPrefs().ReadString(
                profiles::kLastUsedProfileBaseNameSharedPreferenceKey,
                std::string()));
}

TEST_F(LastUsedProfileBaseNameTest,
       ReconcileAndroidStartupRepairsStaleLastUsedProfileWhenDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(chrome::android::kAndroidMultiprofile);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetString(prefs::kProfileLastUsed, kProfile1);
  const base::FilePath initial =
      base::FilePath::FromASCII(chrome::kInitialProfile);

  EXPECT_FALSE(profiles::ReconcileLastUsedProfileForAndroidStartup(
      initial, base::FilePath()));
  EXPECT_EQ(chrome::kInitialProfile,
            local_state->GetString(prefs::kProfileLastUsed));
}

TEST_F(LastUsedProfileBaseNameTest,
       ReconcileAndroidStartupLeavesMatchingLastUsedProfileUntouched) {
  base::test::ScopedFeatureList feature_list(
      chrome::android::kAndroidMultiprofile);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetString(prefs::kProfileLastUsed, kProfile1);

  EXPECT_FALSE(profiles::ReconcileLastUsedProfileForAndroidStartup(
      base::FilePath::FromASCII(kProfile1), base::FilePath()));
  EXPECT_EQ(kProfile1, local_state->GetString(prefs::kProfileLastUsed));
  EXPECT_FALSE(GetSharedPrefs().ContainsKey(
      profiles::kLastUsedProfileBaseNameSharedPreferenceKey));
}
#endif  // BUILDFLAG(IS_ANDROID)

class GetProfileDirFromCommandLineTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(user_data_dir_.CreateUniqueTempDir()); }

  base::FilePath GetProfileDir() {
    return profiles::GetProfileDirFromCommandLine(command_line_,
                                                  user_data_dir_.GetPath());
  }

  void TestIgnoreIfNotExistsImpl(bool directory_exists);

  base::ScopedTempDir user_data_dir_;
  base::CommandLine command_line_{base::CommandLine::NO_PROGRAM};
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list_{
      chrome::android::kAndroidMultiprofile};
#endif
};

TEST_F(GetProfileDirFromCommandLineTest, ReturnsEmptyPathWithoutSwitch) {
  EXPECT_TRUE(GetProfileDir().empty());
}

TEST_F(GetProfileDirFromCommandLineTest, ReturnsProfileDirectory) {
  command_line_.AppendSwitchASCII(switches::kProfileDirectory, kProfile1);

  EXPECT_EQ(base::FilePath::FromASCII(kProfile1), GetProfileDir());
}

TEST_F(GetProfileDirFromCommandLineTest,
       ReturnsExistingDirectoryWithIgnoreIfNotExists) {
  TestIgnoreIfNotExistsImpl(/*directory_exists=*/true);
}

TEST_F(GetProfileDirFromCommandLineTest,
       IgnoresMissingDirectoryWithIgnoreIfNotExists) {
  TestIgnoreIfNotExistsImpl(/*directory_exists=*/false);
}

TEST_F(GetProfileDirFromCommandLineTest, RejectsInvalidProfileDirectories) {
  const base::FilePath invalid_dirs[] = {
      base::FilePath(),
      user_data_dir_.GetPath(),
      base::FilePath(base::FilePath::kCurrentDirectory),
      base::FilePath(base::FilePath::kParentDirectory),
      base::FilePath(base::FilePath::kParentDirectory).AppendASCII("escape"),
      base::FilePath::FromASCII("a").AppendASCII("b"),
      base::FilePath::FromASCII(kProfile1).AsEndingWithSeparator(),
      base::FilePath(
          base::FilePath::StringType(1, base::FilePath::kSeparators[0])),
      base::FilePath(chrome::kSystemProfileDir),
      base::FilePath(chrome::kGuestProfileDir),
  };

  for (const base::FilePath& invalid_dir : invalid_dirs) {
    SCOPED_TRACE(invalid_dir.AsUTF8Unsafe());
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    command_line.AppendSwitchPath(switches::kProfileDirectory, invalid_dir);
    EXPECT_TRUE(profiles::GetProfileDirFromCommandLine(command_line,
                                                       user_data_dir_.GetPath())
                    .empty());
    command_line.AppendSwitch(switches::kIgnoreProfileDirectoryIfNotExists);
    EXPECT_TRUE(profiles::GetProfileDirFromCommandLine(command_line,
                                                       user_data_dir_.GetPath())
                    .empty());
  }
}

TEST(IsValidProfileDirectoryNameTest, AcceptsValidAndRejectsInvalidNames) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  EXPECT_TRUE(profiles::IsValidProfileDirectoryName(
      base::FilePath::FromASCII(kProfile1)));
  EXPECT_TRUE(profiles::IsValidProfileDirectoryName(
      base::FilePath::FromASCII(".hidden")));
  EXPECT_TRUE(
      profiles::IsValidProfileDirectoryName(base::FilePath::FromASCII("a..b")));
  EXPECT_TRUE(profiles::IsValidProfileDirectoryName(
      base::FilePath(chrome::kSystemProfileDir)));
  EXPECT_TRUE(profiles::IsValidProfileDirectoryName(
      base::FilePath(chrome::kGuestProfileDir)));

  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(base::FilePath()));
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(temp_dir.GetPath()));
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(
      base::FilePath(base::FilePath::kCurrentDirectory)));
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(
      base::FilePath(base::FilePath::kParentDirectory)));
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(
      base::FilePath(base::FilePath::kParentDirectory).AppendASCII("escape")));
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(
      base::FilePath::FromASCII("a").AppendASCII("b")));
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(
      base::FilePath::FromASCII(kProfile1).AsEndingWithSeparator()));
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(base::FilePath(
      base::FilePath::StringType(1, base::FilePath::kSeparators[0]))));
#if BUILDFLAG(IS_POSIX)
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(base::FilePath("\xff")));
#elif BUILDFLAG(IS_WIN)
  EXPECT_FALSE(
      profiles::IsValidProfileDirectoryName(base::FilePath(L"\xD800")));
  EXPECT_FALSE(
      profiles::IsValidProfileDirectoryName(base::FilePath(L"C:Profile 1")));
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(base::FilePath(L"C:")));
  EXPECT_FALSE(
      profiles::IsValidProfileDirectoryName(base::FilePath(L"\\Profile 1")));
  EXPECT_FALSE(profiles::IsValidProfileDirectoryName(
      base::FilePath(L"\\\\server\\share\\Profile")));
#endif
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(GetProfileDirFromCommandLineTest,
       AndroidReturnsEmptyPathWithoutMultipleProfiles) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(chrome::android::kAndroidMultiprofile);
  command_line_.AppendSwitchASCII(switches::kProfileDirectory, kProfile1);

  EXPECT_TRUE(GetProfileDir().empty());
}
#endif  // BUILDFLAG(IS_ANDROID)

void GetProfileDirFromCommandLineTest::TestIgnoreIfNotExistsImpl(
    bool directory_exists) {
  if (directory_exists) {
    ASSERT_TRUE(
        base::CreateDirectory(user_data_dir_.GetPath().AppendASCII(kProfile1)));
  }
  command_line_.AppendSwitchASCII(switches::kProfileDirectory, kProfile1);
  command_line_.AppendSwitch(switches::kIgnoreProfileDirectoryIfNotExists);

  EXPECT_EQ(directory_exists ? base::FilePath::FromASCII(kProfile1)
                             : base::FilePath(),
            GetProfileDir());
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
TEST(GetDefaultNameForNewSignedInProfileTest, ManagedAccountWithoutNameFields) {
  AccountInfo account_info =
      AccountInfo::Builder(GaiaId("gaia_id"), "user@example.com")
          .SetHostedDomain("example.com")
          .Build();
  ASSERT_EQ(account_info.IsManaged(), signin::Tribool::kTrue);
  ASSERT_FALSE(account_info.GetGivenName().has_value());
  ASSERT_FALSE(account_info.GetFullName().has_value());

  EXPECT_EQ(u"example.com",
            profiles::GetDefaultNameForNewSignedInProfile(account_info));
}

TEST(GetDefaultNameForNewSignedInProfileTest,
     ManagedAccountUsesHostedDomainOverNames) {
  AccountInfo account_info =
      AccountInfo::Builder(GaiaId("gaia_id"), "user@example.com")
          .SetFullName("Alice Smith")
          .SetGivenName("Alice")
          .SetHostedDomain("example.com")
          .Build();

  EXPECT_EQ(u"example.com",
            profiles::GetDefaultNameForNewSignedInProfile(account_info));
}

TEST(GetDefaultNameForNewSignedInProfileTest,
     NonManagedAccountPrefersGivenNameOverFullName) {
  AccountInfo account_info =
      AccountInfo::Builder(GaiaId("gaia_id"), "elodie@gmail.com")
          .SetFullName("Élodie Martin")
          .SetGivenName("Élodie")
          .SetHostedDomain(std::string())
          .Build();

  EXPECT_EQ(u"Élodie",
            profiles::GetDefaultNameForNewSignedInProfile(account_info));
}

TEST(GetDefaultNameForNewSignedInProfileTest,
     NonManagedAccountFallsBackToFullName) {
  AccountInfo account_info =
      AccountInfo::Builder(GaiaId("gaia_id"), "ahmed@gmail.com")
          .SetFullName("أحمد علي")
          .SetHostedDomain(std::string())
          .Build();

  EXPECT_EQ(u"أحمد علي",
            profiles::GetDefaultNameForNewSignedInProfile(account_info));
}

TEST(GetDefaultNameForNewSignedInProfileTest,
     NonManagedAccountFallsBackToEmail) {
  AccountInfo account_info =
      AccountInfo::Builder(GaiaId("gaia_id"), "alice@gmail.com")
          .SetHostedDomain(std::string())
          .Build();

  EXPECT_EQ(u"alice@gmail.com",
            profiles::GetDefaultNameForNewSignedInProfile(account_info));
}

TEST(GetDefaultNameForNewSignedInProfileDeathTest,
     CrashesWhenManagedStatusUnknown) {
  AccountInfo account_info =
      AccountInfo::Builder(GaiaId("gaia_id"), "alice@gmail.com")
          .SetGivenName("Alice")
          .Build();

  EXPECT_CHECK_DEATH(
      profiles::GetDefaultNameForNewSignedInProfile(account_info),
      base::NotFatalUntil::M165, UNTIL_THEN({
        EXPECT_EQ(u"Alice",
                  profiles::GetDefaultNameForNewSignedInProfile(account_info));
      }));
}

TEST(GetDefaultNameForNewSignedInProfileDeathTest,
     CrashesWhenNonManagedAccountHasNoNameOrEmail) {
  CoreAccountInfo core_info;
  core_info.gaia = GaiaId("gaia_id");
  core_info.account_id = CoreAccountId::FromGaiaId(core_info.gaia);
  AccountInfo account_info =
      AccountInfo::Builder(core_info).SetHostedDomain(std::string()).Build();

  EXPECT_CHECK_DEATH(
      profiles::GetDefaultNameForNewSignedInProfile(account_info));
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
