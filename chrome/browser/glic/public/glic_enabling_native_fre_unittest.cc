// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/android/android_info.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/service/glic_invoke_preparation.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

class GlicEnablingNativeFreTest : public testing::Test {
 public:
  GlicEnablingNativeFreTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kGlic, features::kGlicRollout,
         features::kGlicNativeFreAndroid},
        {features::kGlicCountryFiltering, features::kGlicLocaleFiltering});
  }

  void SetUp() override {
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kTestType);

    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_S) {
      GTEST_SKIP() << "Glic requires Android S+";
    }

    GlicEnabling::SetSystemRequirementMetForTesting(true);

    TestingProfileManager* testing_profile_manager =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);

    profile_ = testing_profile_manager->CreateTestingProfile(
        TestingProfile::kDefaultProfileUserName, /*prefs=*/nullptr,
        base::UTF8ToUTF16(TestingProfile::kDefaultProfileUserName),
        /*avatar_id=*/0,
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories());

    testing_profile_manager->profile_manager()
        ->GetProfileAttributesStorage()
        .GetProfileAttributesWithPath(profile_->GetPath())
        ->SetAvatarIconIndex(profiles::GetModernAvatarIconStartIndex());

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_);
  }

  void TearDown() override {
    GlicEnabling::SetSystemRequirementMetForTesting(std::nullopt);
    if (IsSkipped()) {
      testing::Test::TearDown();
      return;
    }
    identity_test_env_adaptor_.reset();
    profile_ = nullptr;
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
    testing::Test::TearDown();
  }

  Profile* profile() { return profile_; }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  void SignInAsAdult() {
    AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
        "adult@example.com", signin::ConsentLevel::kSignin);
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_gemini_in_chrome(true);
    mutator.set_can_use_model_execution_features(true);
    signin::UpdateAccountInfoForAccount(identity_test_env()->identity_manager(),
                                        account_info);
  }

  void SignInAsMinor() {
    AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
        "minor@example.com", signin::ConsentLevel::kSignin);
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_gemini_in_chrome(true);
    mutator.set_can_use_model_execution_features(false);
    signin::UpdateAccountInfoForAccount(identity_test_env()->identity_manager(),
                                        account_info);
  }

  void SignInWithUnknownCapabilities() {
    identity_test_env()->MakePrimaryAccountAvailable(
        "unknown@example.com", signin::ConsentLevel::kSignin);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedCommandLine scoped_command_line_;
  base::test::ScopedFeatureList scoped_feature_list_;

  raw_ptr<Profile> profile_ = nullptr;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

TEST_F(GlicEnablingNativeFreTest, FeatureFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlic, features::kGlicRollout},
      {features::kGlicNativeFreAndroid, features::kGlicLocaleFiltering});

  SignInAsAdult();
  EXPECT_FALSE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));
}

TEST_F(GlicEnablingNativeFreTest, IneligibleProfilesReturnFalse) {
  EXPECT_FALSE(GlicEnabling::IsProfileEligibleForNativeFre(nullptr));
  EXPECT_FALSE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));

  SignInAsAdult();
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_FALSE(GlicEnabling::IsProfileEligibleForNativeFre(otr_profile));
}

TEST_F(GlicEnablingNativeFreTest, AccountCapabilitiesAndEnterprise) {
  SignInWithUnknownCapabilities();
  EXPECT_FALSE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));

  identity_test_env()->ClearPrimaryAccount();
  SignInAsMinor();
  EXPECT_FALSE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));

  identity_test_env()->ClearPrimaryAccount();
  SignInAsAdult();
  EXPECT_TRUE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));

  identity_test_env()->ClearPrimaryAccount();
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "enterprise_user@enterprise.com", signin::ConsentLevel::kSignin);
  identity_test_env()->SimulateSuccessfulFetchOfAccountInfo(
      account_info.GetAccountId(), account_info.GetEmail(),
      account_info.GetGaiaId(), "enterprise.com", "full_name", "given_name",
      "locale", "picture_url");
  account_info =
      identity_test_env()
          ->identity_manager()
          ->FindExtendedAccountInfoByAccountId(account_info.GetAccountId());
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_gemini_in_chrome(true);
  mutator.set_can_use_model_execution_features(true);
  signin::UpdateAccountInfoForAccount(identity_test_env()->identity_manager(),
                                      account_info);
  EXPECT_TRUE(GlicEnabling::IsEnterpriseAccount(profile()));
  EXPECT_TRUE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));
}

TEST_F(GlicEnablingNativeFreTest, FeatureTrialActivatesOnlyWhenEligible) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicNativeFreAndroid, {}}}, {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kGlicNativeFreAndroid);
  ASSERT_TRUE(trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  EXPECT_FALSE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  SignInAsAdult();
  EXPECT_TRUE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(GlicEnablingNativeFreTest, GlicDevBypassesAdultCheck) {
  SignInAsMinor();
  EXPECT_FALSE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      ::switches::kGlicDev);
  EXPECT_TRUE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));
}

TEST_F(GlicEnablingNativeFreTest, SelectionOutcomeSplitsNotReadyReasons) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicNativeFreAndroid, {}}},
      {features::kGlicMessageFirstFre, features::kGlicActionFirstFRE});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kGlicNativeFreAndroid);
  ASSERT_TRUE(trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);

  // Null and OTR profiles stay in kWebIneligibleOrDisabled without activating
  // the trial.
  EXPECT_EQ(GetNativeFreSelectionOutcome(options, nullptr),
            NativeFreSelectionOutcome::kWebIneligibleOrDisabled);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(GetNativeFreSelectionOutcome(options, otr_profile),
            NativeFreSelectionOutcome::kWebIneligibleOrDisabled);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Signed-out profile with kGlicShowForSignedOut enabled by default on
  // Android.
  EXPECT_EQ(GetNativeFreSelectionOutcome(options, profile()),
            NativeFreSelectionOutcome::kWebSignedOut);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Admin-disabled takes precedence over signed-out and maps to
  // kWebNotReadyOther.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_EQ(GetNativeFreSelectionOutcome(options, profile()),
            NativeFreSelectionOutcome::kWebNotReadyOther);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));

  // Signed-in profile with a persistent refresh token error.
  SignInAsAdult();
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_test_env()->identity_manager()->GetPrimaryAccountId(
          signin::ConsentLevel::kSignin),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_EQ(GetNativeFreSelectionOutcome(options, profile()),
            NativeFreSelectionOutcome::kWebSignInError);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Admin-disabled also takes precedence over refresh-token errors.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_EQ(GetNativeFreSelectionOutcome(options, profile()),
            NativeFreSelectionOutcome::kWebNotReadyOther);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));

  // Signed-in profile that is not ready for another reason (ineligible minor
  // account).
  identity_test_env()->ClearPrimaryAccount();
  SignInAsMinor();
  EXPECT_EQ(GetNativeFreSelectionOutcome(options, profile()),
            NativeFreSelectionOutcome::kWebNotReadyOther);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Ready adult profile selects native FRE and activates the trial.
  identity_test_env()->ClearPrimaryAccount();
  SignInAsAdult();
  EXPECT_EQ(GetNativeFreSelectionOutcome(options, profile()),
            NativeFreSelectionOutcome::kNative);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

class GlicEnablingNativeFreGeicTest : public GlicEnablingNativeFreTest {
 public:
  GlicEnablingNativeFreGeicTest() {
    geic_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGeic,
          {{"enabled", "true"},
           {"geic-guest-url", "https://business.gemini.google/home/cid/abc"}}},
         {features::kGeicFre, {}}},
        {});
  }

 private:
  base::test::ScopedFeatureList geic_feature_list_;
};

TEST_F(GlicEnablingNativeFreGeicTest, GeicProfileReturnsFalse) {
  SignInAsAdult();

  EXPECT_FALSE(GlicEnabling::IsProfileEligibleForNativeFre(profile()));
}

}  // namespace
}  // namespace glic
