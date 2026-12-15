// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_metrics_provider.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/service/glic_onboarding_status.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/scoped_metrics_service_for_synthetic_trials.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/variations/active_field_trials.h"
#include "components/variations/synthetic_trial_registry.h"
#include "components/variations/variations_test_utils.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include <array>

#include "base/android/android_info.h"
#include "base/auto_reset.h"
#include "chrome/browser/glic/android/glic_helper_android.h"
#else
#include "chrome/browser/glic/public/glic_fre_store.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/chromeos_features.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/fake_user_manager_delegate.h"
#include "components/user_manager/scoped_user_manager.h"
#include "components/user_manager/test_helper.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_manager_impl.h"
#include "google_apis/gaia/gaia_id.h"
#endif

namespace glic {

namespace {

#if BUILDFLAG(IS_CHROMEOS)
// On ChromeOS, `chrome::kInitialProfile` ("Default") is the sign-in screen
// profile (`ash::kSigninBrowserContextBaseName`), not a user profile, and
// `ProfileManager::GetInitialProfileDir()` returns the active logged-in user's
// profile directory.
constexpr char kInitialProfileName[] = "initial@test";
constexpr char kProfile1Name[] = "profile1@test";
constexpr char kProfile2Name[] = "profile2@test";
constexpr char kEnterpriseProfileName[] = "enterprise@test";
#else
constexpr const char* kInitialProfileName = chrome::kInitialProfile;
constexpr char kProfile1Name[] = "profile1";
constexpr char kProfile2Name[] = "profile2";
constexpr char kEnterpriseProfileName[] = "enterprise";
#endif

std::vector<base::test::FeatureRef> DefaultEnabledFeatures() {
  std::vector<base::test::FeatureRef> enabled_features = {
      features::kGlic, features::kGlicRollout, features::kGlicShowForSignedOut};
#if BUILDFLAG(IS_CHROMEOS)
  enabled_features.push_back(chromeos::features::kFeatureManagementGlic);
#endif
  return enabled_features;
}

std::vector<base::test::FeatureRef> DefaultDisabledFeatures() {
  return {features::kGlicCountryFiltering, features::kGlicLocaleFiltering};
}

}  // namespace

class GlicMetricsProviderTest : public testing::Test {
 public:
  GlicMetricsProviderTest()
      : GlicMetricsProviderTest(DefaultEnabledFeatures(),
                                DefaultDisabledFeatures()) {}

  void SetUp() override {
#if BUILDFLAG(IS_ANDROID)
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_S) {
      GTEST_SKIP() << "Glic requires Android S+";
    }
    android_entry_point_override_.emplace(
        SetAndroidEntryPointForTesting(AndroidEntryPoint::kThreeDotOnly));
#endif
    GlicEnabling::SetSystemRequirementMetForTesting(true);
    reset_system_requirement_met_.ReplaceClosure(base::BindOnce(
        &GlicEnabling::SetSystemRequirementMetForTesting, std::nullopt));

    testing_profile_manager_ =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);
#if BUILDFLAG(IS_CHROMEOS)
    scoped_user_manager_.Reset(std::make_unique<user_manager::UserManagerImpl>(
        std::make_unique<user_manager::FakeUserManagerDelegate>(),
        TestingBrowserProcess::GetGlobal()->local_state()));
    const AccountId initial_account_id = AccountId::FromUserEmailGaiaId(
        kInitialProfileName, GaiaId("1234567890"));
    const AccountId profile1_account_id =
        AccountId::FromUserEmailGaiaId(kProfile1Name, GaiaId("1234567891"));
    const AccountId profile2_account_id =
        AccountId::FromUserEmailGaiaId(kProfile2Name, GaiaId("1234567892"));
    const AccountId enterprise_account_id = AccountId::FromUserEmailGaiaId(
        kEnterpriseProfileName, GaiaId("1234567893"));
    user_manager::TestHelper user_helper(scoped_user_manager_.Get());
    ASSERT_TRUE(user_helper.AddRegularUser(initial_account_id));
    ASSERT_TRUE(user_helper.AddRegularUser(profile1_account_id));
    ASSERT_TRUE(user_helper.AddRegularUser(profile2_account_id));
    ASSERT_TRUE(user_helper.AddRegularUser(enterprise_account_id));
    for (const AccountId& account_id :
         {initial_account_id, profile1_account_id, profile2_account_id,
          enterprise_account_id}) {
      scoped_user_manager_->UserLoggedIn(
          account_id,
          user_manager::TestHelper::GetFakeUsernameHash(account_id));
    }
#endif
    metrics_service_ = std::make_unique<ScopedMetricsServiceForSyntheticTrials>(
        TestingBrowserProcess::GetGlobal());
    profile1_ = profile_manager()->CreateTestingProfile(kProfile1Name);
    profile2_ = profile_manager()->CreateTestingProfile(kProfile2Name);
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
#if BUILDFLAG(IS_ANDROID)
    android_entry_point_override_.reset();
#endif
    profile1_ = nullptr;
    profile2_ = nullptr;
    metrics_service_.reset();
    testing_profile_manager_ = nullptr;
#if BUILDFLAG(IS_CHROMEOS)
    scoped_user_manager_.Reset();
#endif
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
  }

 protected:
  GlicMetricsProviderTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : scoped_feature_list_(enabled_features, disabled_features) {}

  TestingProfileManager* profile_manager() { return testing_profile_manager_; }
  Profile* profile1() { return profile1_; }
  Profile* profile2() { return profile2_; }

  TestingProfile* CreateEnterpriseTestingProfile(
      const std::string& profile_name) {
    auto prefs =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
    RegisterUserProfilePrefs(prefs->registry());
    prefs->SetString(prefs::kGlicGeminiEnterpriseUrl,
                     "https://business.gemini.google/side-panel");

    TestingProfile::Builder builder;
    builder.SetProfileName(profile_name);
    builder.SetPrefService(std::move(prefs));
    return profile_manager()->CreateTestingProfile(std::move(builder), u"", 0);
  }

  std::vector<variations::ActiveGroupId> GetSyntheticFieldTrials() {
    return metrics_service_->Get()
        ->GetSyntheticTrialRegistry()
        ->GetCurrentSyntheticFieldTrialsForTest();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedClosureRunner reset_system_requirement_met_;
  content::BrowserTaskEnvironment task_environment_;
#if BUILDFLAG(IS_ANDROID)
  std::optional<base::AutoReset<std::optional<AndroidEntryPoint>>>
      android_entry_point_override_;
#endif
#if BUILDFLAG(IS_CHROMEOS)
  user_manager::ScopedUserManager scoped_user_manager_;
#endif
  std::unique_ptr<ScopedMetricsServiceForSyntheticTrials> metrics_service_;
  raw_ptr<TestingProfileManager> testing_profile_manager_;
  raw_ptr<Profile> profile1_;
  raw_ptr<Profile> profile2_;
};

class GlicMetricsProviderDisabledGlicTest : public GlicMetricsProviderTest {
 public:
  GlicMetricsProviderDisabledGlicTest()
      : GlicMetricsProviderTest(
            [] {
              std::vector<base::test::FeatureRef> enabled = {
                  features::kGlicRollout, features::kGlicShowForSignedOut};
#if BUILDFLAG(IS_CHROMEOS)
              enabled.push_back(chromeos::features::kFeatureManagementGlic);
#endif
              return enabled;
            }(),
            {features::kGlic, features::kGlicCountryFiltering,
             features::kGlicLocaleFiltering}) {
  }
};

class GlicMetricsProviderAnchoredTest : public GlicMetricsProviderTest {
 public:
  GlicMetricsProviderAnchoredTest()
      : GlicMetricsProviderTest(
            [] {
              std::vector<base::test::FeatureRef> enabled =
                  DefaultEnabledFeatures();
              enabled.push_back(
                  features::kGlicAnchorEntryPointForOnboardedUsers);
              enabled.push_back(features::kGlicLocaleFiltering);
              return enabled;
            }(),
            {features::kGlicCountryFiltering}) {}
};

#if !BUILDFLAG(IS_ANDROID)
class GlicMetricsProviderGeicTest : public GlicMetricsProviderTest {
 public:
  GlicMetricsProviderGeicTest()
      : GlicMetricsProviderTest(
            [] {
              std::vector<base::test::FeatureRef> enabled =
                  DefaultEnabledFeatures();
              enabled.push_back(features::kGeic);
              return enabled;
            }(),
            DefaultDisabledFeatures()) {}
};
#endif

TEST_F(GlicMetricsProviderTest, ProvideCurrentSessionData) {
  GlicMetricsProvider provider;
  base::HistogramTester histograms;

  provider.ProvideCurrentSessionData(nullptr);

  // Should have recorded metrics for both profiles.
  histograms.ExpectTotalCount("Glic.ProfileEnablement.IsEnabled.SteadyState",
                              2);
}

TEST_F(GlicMetricsProviderTest, ProvideCurrentSessionData_ZoomLevel) {
  // Set FRE completion for profile2 only.
  profile2()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  // Set zoom level for profile2.
  profile2()->GetPrefs()->SetInteger(prefs::kGlicZoomLevel, 125);

  GlicMetricsProvider provider;
  base::HistogramTester histograms;

  provider.ProvideCurrentSessionData(nullptr);

  // Should have recorded a single sample, as only profile2 completed FRE.
  histograms.ExpectUniqueSample("Glic.ZoomLevel.SteadyState", 125, 1);

  // Set FRE completion for profile1.
  profile1()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));

  provider.ProvideCurrentSessionData(nullptr);
  histograms.ExpectTotalCount("Glic.ZoomLevel.SteadyState", 3);
}

TEST_F(GlicMetricsProviderTest, ProvideCurrentSessionData_OnboardingStatus) {
  GlicMetricsProvider provider;
  base::HistogramTester histograms;

  provider.ProvideCurrentSessionData(nullptr);

  histograms.ExpectUniqueSample("Glic.Onboarding.Profiles.Status",
                                OnboardingStatus::kNoInteraction, 1);
  histograms.ExpectUniqueSample("Glic.Onboarding.Profiles.Invoked",
                                GlicProfilesAllSomeNone::kNone, 1);
  histograms.ExpectUniqueSample("Glic.Onboarding.Profiles.OptIn",
                                GlicProfilesAllSomeNone::kNone, 1);
  histograms.ExpectUniqueSample("Glic.Onboarding.Profiles.UserSubmit",
                                GlicProfilesAllSomeNone::kNone, 1);
  EXPECT_TRUE(variations::ContainsTrialAndGroupName(
      GetSyntheticFieldTrials(), "GlicOnboardingStatus", "NoInteraction"));

  // Set profile1 to kNotOptedInButInvoked (Invoked=Some, OptIn=None,
  // UserSubmit=None)
  profile1()->GetPrefs()->SetInteger(
      prefs::kGlicOnboardingStatus,
      static_cast<int>(OnboardingStatus::kNotOptedInButInvoked));

  provider.ProvideCurrentSessionData(nullptr);
  histograms.ExpectBucketCount("Glic.Onboarding.Profiles.Status",
                               OnboardingStatus::kNotOptedInButInvoked, 1);
  histograms.ExpectBucketCount("Glic.Onboarding.Profiles.Invoked",
                               GlicProfilesAllSomeNone::kSome, 1);
  EXPECT_TRUE(variations::ContainsTrialAndGroupName(GetSyntheticFieldTrials(),
                                                    "GlicOnboardingStatus",
                                                    "NotOptedInButInvoked"));

  // Set profile2 to kPromptAndOptIn (Invoked=All, OptIn=Some, UserSubmit=Some)
  profile2()->GetPrefs()->SetInteger(
      prefs::kGlicOnboardingStatus,
      static_cast<int>(OnboardingStatus::kPromptAndOptIn));

  provider.ProvideCurrentSessionData(nullptr);
  histograms.ExpectBucketCount("Glic.Onboarding.Profiles.Status",
                               OnboardingStatus::kPromptAndOptIn, 1);
  histograms.ExpectBucketCount("Glic.Onboarding.Profiles.Invoked",
                               GlicProfilesAllSomeNone::kAll, 1);
  histograms.ExpectBucketCount("Glic.Onboarding.Profiles.OptIn",
                               GlicProfilesAllSomeNone::kSome, 1);
  histograms.ExpectBucketCount("Glic.Onboarding.Profiles.UserSubmit",
                               GlicProfilesAllSomeNone::kSome, 1);
  EXPECT_TRUE(variations::ContainsTrialAndGroupName(
      GetSyntheticFieldTrials(), "GlicOnboardingStatus", "PromptAndOptIn"));
}

TEST_F(GlicMetricsProviderTest, ProvideCurrentSessionData_GlicProvider_Gemini) {
  GlicMetricsProvider provider;

  // Without a default profile loaded, GlicProvider is not registered.
  provider.ProvideCurrentSessionData(nullptr);
  EXPECT_FALSE(
      variations::ContainsTrialName(GetSyntheticFieldTrials(), "GlicProvider"));

  profile_manager()->CreateTestingProfile(kInitialProfileName);
  provider.ProvideCurrentSessionData(nullptr);
  EXPECT_TRUE(variations::ContainsTrialAndGroupName(GetSyntheticFieldTrials(),
                                                    "GlicProvider", "Gemini"));
}

TEST_F(GlicMetricsProviderTest,
       ProvideCurrentSessionData_GlicProvider_GeminiEnterprise) {
  base::test::ScopedFeatureList geic_feature_list;
  geic_feature_list.InitAndEnableFeature(features::kGeic);

  CreateEnterpriseTestingProfile(kInitialProfileName);

  GlicMetricsProvider provider;
  provider.ProvideCurrentSessionData(nullptr);
  EXPECT_TRUE(variations::ContainsTrialAndGroupName(
      GetSyntheticFieldTrials(), "GlicProvider", "GeminiEnterprise"));
}

TEST_F(GlicMetricsProviderTest,
       ProvideCurrentSessionData_GlicProvider_WhenGlicDisabled) {
  base::test::ScopedFeatureList disabled_glic_feature_list;
  disabled_glic_feature_list.InitAndDisableFeature(features::kGlic);

  profile_manager()->CreateTestingProfile(kInitialProfileName);

  GlicMetricsProvider provider;
  provider.ProvideCurrentSessionData(nullptr);
  EXPECT_TRUE(variations::ContainsTrialAndGroupName(GetSyntheticFieldTrials(),
                                                    "GlicProvider", "Gemini"));
}

TEST_F(GlicMetricsProviderTest,
       ProvideCurrentSessionData_GlicProvider_MostRecentlyInvokedProfile) {
  base::test::ScopedFeatureList geic_feature_list;
  geic_feature_list.InitAndEnableFeature(features::kGeic);

  Profile* default_profile =
      profile_manager()->CreateTestingProfile(kInitialProfileName);

  // Configure an enterprise profile and invoke Glic there.
  Profile* enterprise_profile =
      CreateEnterpriseTestingProfile(kEnterpriseProfileName);
  const base::Time t1 = base::Time::Now();
  enterprise_profile->GetPrefs()->SetTime(prefs::kGlicLastInvokedTime, t1);

  GlicMetricsProvider provider;
  provider.ProvideCurrentSessionData(nullptr);
  EXPECT_TRUE(variations::ContainsTrialAndGroupName(
      GetSyntheticFieldTrials(), "GlicProvider", "GeminiEnterprise"));

  // Invoke Glic more recently in default_profile (which is Gemini).
  default_profile->GetPrefs()->SetTime(prefs::kGlicLastInvokedTime,
                                       t1 + base::Seconds(10));
  provider.ProvideCurrentSessionData(nullptr);
  EXPECT_TRUE(variations::ContainsTrialAndGroupName(GetSyntheticFieldTrials(),
                                                    "GlicProvider", "Gemini"));
}

TEST_F(GlicMetricsProviderDisabledGlicTest,
       EntryPointStatus2_DisabledWhenGlicFlagOff) {
  GlicMetricsProvider provider;
  base::HistogramTester histograms;
  provider.ProvideCurrentSessionData(nullptr);

  histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 0);
  histograms.ExpectTotalCount("Glic.Consumer.EntryPoint.Status2", 0);
}

TEST_F(GlicMetricsProviderTest, EntryPointStatus2_SkipsNonRegularProfile) {
  profile_manager()->CreateGuestProfile();
#if BUILDFLAG(IS_CHROMEOS)
  // An unregistered profile is a regular profile, but not an eligible ChromeOS
  // user profile (`IsChromeOSProfileEligible` returns false).
  Profile* ineligible_cros_profile =
      profile_manager()->CreateTestingProfile("unregistered@test");
  ASSERT_TRUE(ineligible_cros_profile->IsRegularProfile());
  ASSERT_FALSE(
      GlicEnabling::IsChromeOSProfileEligible(ineligible_cros_profile));
#endif

  GlicMetricsProvider provider;
  base::HistogramTester histograms;
  provider.ProvideCurrentSessionData(nullptr);

  // Only the two regular (and eligible ChromeOS) profiles should emit.
  histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
  histograms.ExpectTotalCount("Glic.Consumer.EntryPoint.Status2", 2);
}

TEST_F(GlicMetricsProviderTest, EntryPointStatus2_OutOfRangeFrePrefFallsBack) {
  profile1()->GetPrefs()->SetInteger(prefs::kGlicCompletedFre, 99);
  profile2()->GetPrefs()->SetInteger(prefs::kGlicCompletedFre, 99);
  profile2()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  GlicMetricsProvider provider;
  base::HistogramTester histograms;
  provider.ProvideCurrentSessionData(nullptr);

  histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
  histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                               EntryPointStatus2::kBeforeFreAndEligible, 1);
  histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                               EntryPointStatus2::kBeforeFreNotEligible, 1);
  histograms.ExpectTotalCount("Glic.Consumer.EntryPoint.Status2", 2);
  histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                               EntryPointStatus2::kBeforeFreAndEligible, 1);
  histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                               EntryPointStatus2::kBeforeFreNotEligible, 1);
}

TEST_F(GlicMetricsProviderTest, EntryPointStatus2_NotEligibleStates) {
  // Disable Glic by enterprise policy for both profiles.
  for (Profile* p : {profile1(), profile2()}) {
    p->GetPrefs()->SetInteger(
        optimization_guide::prefs::kGeminiSettings,
        std::to_underlying(
            optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  }
  profile1()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      static_cast<int>(prefs::FreStatus::kNotStarted));
  profile2()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      static_cast<int>(prefs::FreStatus::kIncomplete));

  GlicMetricsProvider provider;
  {
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kBeforeFreNotEligible, 1);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kIncompleteFreNotEligible,
                                 1);
    histograms.ExpectTotalCount("Glic.Consumer.EntryPoint.Status2", 2);
  }

  profile1()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  {
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreNotEligible, 1);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kIncompleteFreNotEligible,
                                 1);
  }
}

TEST_F(GlicMetricsProviderAnchoredTest,
       EntryPointStatus2_AnchoredButIneligible) {
  class BlockedLocaleDelegate : public GlicEnablingDelegate {
   public:
    std::string GetLocale() const override { return "xx-yy"; }
  };

  TestingBrowserProcess::GetGlobal()
      ->GetFeatures()
      ->glic_global_enabling()
      .UpdateStateForTesting(std::make_unique<BlockedLocaleDelegate>());

  profile1()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  profile2()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      static_cast<int>(prefs::FreStatus::kNotStarted));

  // Failing the locale filter makes global criteria false.
  GlicMetricsProvider provider;
#if !BUILDFLAG(IS_ANDROID)
  // On desktop, onboarded profile1 stays anchored while non-onboarded profile2
  // is not eligible.
  {
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount(
        "Glic.EntryPoint.Status2",
        EntryPointStatus2::kAfterFreAnchoredButIneligible, 1);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kBeforeFreNotEligible, 1);
    histograms.ExpectTotalCount("Glic.Consumer.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount(
        "Glic.Consumer.EntryPoint.Status2",
        EntryPointStatus2::kAfterFreAnchoredButIneligible, 1);
    histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                                 EntryPointStatus2::kBeforeFreNotEligible, 1);
  }

  // If the onboarded profile is also disabled by enterprise policy, anchoring
  // does not show the button (`ShouldShowGlicButton()` is false), so it must
  // emit `kAfterFreNotEligible` instead of `kAfterFreAnchoredButIneligible`.
  profile1()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  const GlicEnabling::ProfileEnablement admin_disabled_enablement =
      GlicEnabling::EnablementForProfile(profile1());
  ASSERT_TRUE(admin_disabled_enablement.anchor_entrypoint_override_active);
  ASSERT_FALSE(admin_disabled_enablement.ShouldShowGlicButton());
  {
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreNotEligible, 1);
    histograms.ExpectBucketCount(
        "Glic.EntryPoint.Status2",
        EntryPointStatus2::kAfterFreAnchoredButIneligible, 0);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kBeforeFreNotEligible, 1);
  }
#else
  // Android does not implement entry-point anchoring, so onboarded ineligible
  // profiles emit `kAfterFreNotEligible`.
  {
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreNotEligible, 1);
    histograms.ExpectBucketCount(
        "Glic.EntryPoint.Status2",
        EntryPointStatus2::kAfterFreAnchoredButIneligible, 0);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kBeforeFreNotEligible, 1);
  }
#endif
}

TEST_F(GlicMetricsProviderTest, EntryPointStatus2_EligiblePreFreStates) {
  profile1()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      static_cast<int>(prefs::FreStatus::kNotStarted));
  profile2()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      static_cast<int>(prefs::FreStatus::kIncomplete));

  GlicMetricsProvider provider;
  base::HistogramTester histograms;
  provider.ProvideCurrentSessionData(nullptr);

  histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
  histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                               EntryPointStatus2::kBeforeFreAndEligible, 1);
  histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                               EntryPointStatus2::kIncompleteFreAndEligible, 1);
  histograms.ExpectTotalCount("Glic.Consumer.EntryPoint.Status2", 2);
  histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                               EntryPointStatus2::kBeforeFreAndEligible, 1);
  histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                               EntryPointStatus2::kIncompleteFreAndEligible, 1);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(GlicMetricsProviderTest, EntryPointStatus2_DesktopPostFreBuckets) {
  profile1()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  profile2()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));

  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  GlicMetricsProvider provider;

  // Launcher disabled: profile1 pinned -> BrowserOnly; profile2 unpinned ->
  // ThreeDotOnly.
  local_state->SetBoolean(prefs::kGlicLauncherEnabled, false);
  profile1()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  profile2()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  {
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreBrowserOnly, 1);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreThreeDotOnly, 1);
    histograms.ExpectTotalCount("Glic.Consumer.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreBrowserOnly, 1);
    histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreThreeDotOnly, 1);
  }

  // Launcher enabled: profile1 pinned -> BrowserAndOs; profile2 unpinned ->
  // OsOnly.
  local_state->SetBoolean(prefs::kGlicLauncherEnabled, true);
  {
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectTotalCount("Glic.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreBrowserAndOs, 1);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreOsOnly, 1);
    histograms.ExpectTotalCount("Glic.Consumer.EntryPoint.Status2", 2);
    histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreBrowserAndOs, 1);
    histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreOsOnly, 1);
  }
}

TEST_F(GlicMetricsProviderGeicTest,
       EntryPointStatus2_EnterpriseNeverEmitsOsBuckets) {
  Profile* enterprise_profile =
      CreateEnterpriseTestingProfile(kEnterpriseProfileName);
  GetGlicProviderSpec(enterprise_profile)
      .GetFreStore()
      .SetStatus(enterprise_profile, prefs::FreStatus::kCompleted);

  // Consumer profile1 also completed FRE and pinned; OS launcher is enabled
  // browser-wide.
  profile1()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  profile1()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      prefs::kGlicLauncherEnabled, true);

  GlicMetricsProvider provider;

  // Enterprise pinned + browser-wide launcher enabled -> BrowserOnly (never
  // BrowserAndOs), while Consumer profile1 emits BrowserAndOs.
  enterprise_profile->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip,
                                             true);
  {
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectUniqueSample("Glic.Enterprise.EntryPoint.Status2",
                                  EntryPointStatus2::kAfterFreBrowserOnly, 1);
    histograms.ExpectBucketCount("Glic.Consumer.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreBrowserAndOs, 1);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreBrowserOnly, 1);
    histograms.ExpectBucketCount("Glic.EntryPoint.Status2",
                                 EntryPointStatus2::kAfterFreBrowserAndOs, 1);
  }

  // Enterprise unpinned + browser-wide launcher enabled -> ThreeDotOnly (never
  // OsOnly).
  enterprise_profile->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip,
                                             false);
  {
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectUniqueSample("Glic.Enterprise.EntryPoint.Status2",
                                  EntryPointStatus2::kAfterFreThreeDotOnly, 1);
  }
}
#else
TEST_F(GlicMetricsProviderTest, EntryPointStatus2_AndroidPostFreBuckets) {
  profile1()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  profile2()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));

  GlicMetricsProvider provider;

  constexpr auto kCases =
      std::to_array<std::pair<AndroidEntryPoint, EntryPointStatus2>>({
          {AndroidEntryPoint::kBottomBar,
           EntryPointStatus2::kAfterFreAndroidBottomBar},
          {AndroidEntryPoint::kTabstrip,
           EntryPointStatus2::kAfterFreAndroidTabstrip},
          {AndroidEntryPoint::kAdaptiveToolbar,
           EntryPointStatus2::kAfterFreAndroidAdaptiveToolbar},
          {AndroidEntryPoint::kThreeDotOnly,
           EntryPointStatus2::kAfterFreThreeDotOnly},
      });

  for (const auto& [entry_point, expected_status] : kCases) {
    SCOPED_TRACE(static_cast<int>(entry_point));
    auto reset = SetAndroidEntryPointForTesting(entry_point);
    base::HistogramTester histograms;
    provider.ProvideCurrentSessionData(nullptr);
    histograms.ExpectUniqueSample("Glic.EntryPoint.Status2", expected_status,
                                  2);
    histograms.ExpectUniqueSample("Glic.Consumer.EntryPoint.Status2",
                                  expected_status, 2);
  }
}
#endif

}  // namespace glic
