// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_provider_latch.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/gemini_enterprise/geic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_latch_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_testing_helper.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/keyed_service/core/keyed_service_base_factory.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_service_impl.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include <set>

#include "chrome/browser/policy/profile_policy_connector.h"
#include "components/policy/core/common/mock_policy_service.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

namespace glic {
namespace {

constexpr char kGuestUrl[] = "https://business.gemini.google/side-panel";

// Creates every kind of profile with GEiC enabled and a guest URL configured
// before the profiles are created.
class GlicProviderLatchTest : public testing::Test {
 public:
  GlicProviderLatchTest() {
    feature_list_.InitAndEnableFeature(features::kGeic);
    // Spelled out rather than using `geic::kGeicGuestURLSwitch`: this target
    // can't include geic_enabling.h (see chrome/browser/glic/DEPS).
    scoped_command_line_.GetProcessCommandLine()->AppendSwitchASCII(
        "geic-guest-url", kGuestUrl);
  }

  void SetUp() override { helper_.SetUp(); }

 protected:
  // Expects `profile` to be latched as Gemini Enterprise with the configured
  // guest URL.
  void ExpectGeminiEnterprise(Profile* profile) {
    ASSERT_TRUE(profile);
    EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
              GlicProvider::kGeminiEnterprise);
    EXPECT_EQ(GetGlicProviderSpec(profile).GetGuestUrl(profile),
              GetLocalizedGuestURL(GURL(kGuestUrl)));
    const GeicSpec* geic_spec = GetGlicProviderSpec(profile).GetGeicSpec();
    ASSERT_NE(geic_spec, nullptr);
    ASSERT_NE(geic_spec->GetGeicGuestUrl(), nullptr);
    EXPECT_EQ(geic_spec->GetGeicGuestUrl()->url(), GURL(kGuestUrl));
  }

  // Expects off-the-record `profile` to use the same provider and spec as its
  // original profile, which is latched as Gemini Enterprise.
  void ExpectSameAsOriginalProfile(Profile* profile) {
    ASSERT_TRUE(profile);
    ASSERT_TRUE(profile->IsOffTheRecord());
    Profile* original_profile = profile->GetOriginalProfile();
    EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
              GlicProviderLatch::GetProviderForTesting(*original_profile));
    EXPECT_EQ(&GetGlicProviderSpec(profile),
              &GetGlicProviderSpec(original_profile));
    ExpectGeminiEnterprise(profile);
  }

  // Expects `profile` to resolve to the default (fallback) Gemini latch
  // because its original profile isn't latched.
  void ExpectDefaultLatch(Profile* profile) {
    ASSERT_TRUE(profile);
    EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
              GlicProvider::kGemini);
    EXPECT_EQ(GetGlicProviderSpec(profile).GetSettingsSectionId(),
              kGeminiSettingsSectionId);
    EXPECT_NE(GetGlicProviderSpec(profile).GetGuestUrl(profile),
              GetLocalizedGuestURL(GURL(kGuestUrl)));
    EXPECT_EQ(GetGlicProviderSpec(profile).GetGeicSpec(), nullptr);
  }

  base::test::ScopedFeatureList feature_list_;
  base::test::ScopedCommandLine scoped_command_line_;
  ProfileTestingHelper helper_;
};

// Only regular profiles get their own latch.
TEST_F(GlicProviderLatchTest, RegularProfileIsGeminiEnterprise) {
  ExpectGeminiEnterprise(helper_.regular_profile());
}

// Off-the-record profiles belong to the same user as their original profile,
// so they use its provider (e.g. an enterprise user's incognito window is still
// Gemini Enterprise).
TEST_F(GlicProviderLatchTest, IncognitoProfileUsesOriginalProfile) {
  ExpectSameAsOriginalProfile(helper_.incognito_profile());
}

TEST_F(GlicProviderLatchTest, IsolatedModeProfileUsesOriginalProfile) {
  ExpectSameAsOriginalProfile(helper_.isolated_mode_profile());
}

// Only regular profiles get their own latch; off-the-record profiles read their
// original profile's latch.
TEST_F(GlicProviderLatchTest, OffTheRecordProfilesHaveNoLatchOfTheirOwn) {
  KeyedServiceBaseFactory* factory = GlicProviderLatchFactory::GetInstance();
  for (Profile* profile :
       {helper_.incognito_profile(), helper_.isolated_mode_profile()}) {
    factory->CreateServiceNowForTesting(profile);
    EXPECT_FALSE(factory->IsServiceCreated(profile));
  }
}

// Guest, system and Ash internal profiles aren't regular profiles, so neither
// they nor their original profile are latched, and they get the default Gemini
// latch. Glic is disabled for them anyway (GlicEnabling::IsProfileEligible()).
TEST_F(GlicProviderLatchTest, GuestProfilesUseDefaultLatch) {
  ExpectDefaultLatch(helper_.guest_profile());
  ExpectDefaultLatch(helper_.guest_profile_otr());
}

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
TEST_F(GlicProviderLatchTest, SystemProfilesUseDefaultLatch) {
  ExpectDefaultLatch(helper_.system_profile());
  ExpectDefaultLatch(helper_.system_profile_otr());
}
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(GlicProviderLatchTest, AshInternalProfilesUseDefaultLatch) {
  ExpectDefaultLatch(helper_.signin_profile());
  ExpectDefaultLatch(helper_.signin_profile_otr());
  ExpectDefaultLatch(helper_.lockscreen_profile());
  ExpectDefaultLatch(helper_.lockscreen_profile_otr());
  ExpectDefaultLatch(helper_.shimless_rma_app_profile());
  ExpectDefaultLatch(helper_.shimless_rma_app_profile_otr());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// The provider is decided once, when the profile is created; later
// configuration changes don't affect it.
TEST_F(GlicProviderLatchTest, LatchDoesNotChangeWithConfiguration) {
  Profile* profile = helper_.regular_profile();
  profile->GetPrefs()->SetString(
      prefs::kGlicGeminiEnterpriseUrl,
      "https://business.gemini.google/home/cid/updated");
  scoped_command_line_.GetProcessCommandLine()->RemoveSwitch("geic-guest-url");

  ExpectGeminiEnterprise(profile);
}

// A latch set for testing before keyed services are created wins over the
// configured provider.
class GlicProviderLatchSetForTestingTest : public GlicProviderLatchTest {
 public:
  void SetUp() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  GlicProviderLatchFactory::SetProviderForTesting(
                      context, GlicProvider::kGemini, /*options=*/{});
                }));
    GlicProviderLatchTest::SetUp();
  }

 private:
  base::CallbackListSubscription create_services_subscription_;
};

TEST_F(GlicProviderLatchSetForTestingTest, OverridesResolvedLatch) {
  // GEiC is configured, so the factory would latch Gemini Enterprise.
  ExpectDefaultLatch(helper_.regular_profile());
}

// Without GEiC configuration, regular profiles are latched as Gemini.
TEST(GlicProviderLatchDefaultTest, ProfileIsLatchedAsGemini) {
  ProfileTestingHelper helper;
  helper.SetUp();
  Profile* profile = helper.regular_profile();

  EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGemini);
  EXPECT_NE(GetGlicProviderSpec(profile).GetGuestUrl(profile),
            GetLocalizedGuestURL(GURL(kGuestUrl)));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
struct AssistantSelectionLatchTestCase {
  const char* test_name;
  bool has_enterprise_url;
  prefs::AssistantSelection assistant_selection;
  GlicProvider expected_provider;
};

class GlicProviderLatchAssistantSelectionTest
    : public GlicProviderLatchTest,
      public testing::WithParamInterface<AssistantSelectionLatchTestCase> {};

TEST_P(GlicProviderLatchAssistantSelectionTest, ResolvesExpectedProvider) {
  const AssistantSelectionLatchTestCase& param = GetParam();
  scoped_command_line_.GetProcessCommandLine()->RemoveSwitch("geic-guest-url");

  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider;
  policy_provider.SetDefaultReturns(
      /*is_initialization_complete_return=*/true,
      /*is_first_policy_load_complete_return=*/true);

  auto prefs = std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  RegisterUserProfilePrefs(prefs->registry());
  if (param.has_enterprise_url) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kGeminiEnterpriseUrl,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(kGuestUrl), nullptr);
    policy_provider.UpdateChromePolicy(policies);
    prefs->SetManagedPref(prefs::kGlicGeminiEnterpriseUrl,
                          base::Value(kGuestUrl));
  }
  prefs->SetInteger(prefs::kGlicAssistantSelection,
                    static_cast<int>(param.assistant_selection));

  policy::PolicyServiceImpl::Providers providers = {&policy_provider};
  TestingProfile::Builder builder;
  builder.SetPolicyService(
      std::make_unique<policy::PolicyServiceImpl>(std::move(providers)));
  builder.SetPrefService(std::move(prefs));
  std::unique_ptr<TestingProfile> profile = builder.Build();

  if (param.expected_provider == GlicProvider::kGeminiEnterprise) {
    ExpectGeminiEnterprise(profile.get());
  } else {
    ExpectDefaultLatch(profile.get());
  }
  EXPECT_EQ(
      GetGlicProviderSpec(profile.get()).CanSwitchBetweenGeminiProviders(),
      param.has_enterprise_url);

  profile.reset();
  policy_provider.Shutdown();
}

INSTANTIATE_TEST_SUITE_P(
    All,
    GlicProviderLatchAssistantSelectionTest,
    testing::Values(
        // Unset enterprise URL always latches consumer Gemini regardless of
        // assistant selection.
        AssistantSelectionLatchTestCase{"Unset_Auto", false,
                                        prefs::AssistantSelection::kAuto,
                                        GlicProvider::kGemini},
        AssistantSelectionLatchTestCase{"Unset_Consumer", false,
                                        prefs::AssistantSelection::kConsumer,
                                        GlicProvider::kGemini},
        AssistantSelectionLatchTestCase{"Unset_Enterprise", false,
                                        prefs::AssistantSelection::kEnterprise,
                                        GlicProvider::kGemini},
        // Configured enterprise URL latches Gemini Enterprise for kAuto and
        // kEnterprise, and consumer Gemini for kConsumer.
        AssistantSelectionLatchTestCase{"Configured_Auto", true,
                                        prefs::AssistantSelection::kAuto,
                                        GlicProvider::kGeminiEnterprise},
        AssistantSelectionLatchTestCase{"Configured_Consumer", true,
                                        prefs::AssistantSelection::kConsumer,
                                        GlicProvider::kGemini},
        AssistantSelectionLatchTestCase{"Configured_Enterprise", true,
                                        prefs::AssistantSelection::kEnterprise,
                                        GlicProvider::kGeminiEnterprise}),
    [](const testing::TestParamInfo<AssistantSelectionLatchTestCase>& info) {
      return info.param.test_name;
    });

// Tests the assistant selection reset by `GlicProviderLatchFactory`, with a
// mock policy service so that tests control when the first policy load ends.
class GlicAssistantSelectionResetTest : public testing::Test {
 protected:
  using Observers = std::set<policy::PolicyService::Observer*>;

  GlicAssistantSelectionResetTest() {
    feature_list_.InitWithFeatures(
        {features::kGeic,
         features::kGeicResetAssistantSelectionOnPolicyRemoval},
        {});
  }

  // Unsets the policy if `scope` is `std::nullopt`.
  void SetGeminiEnterpriseUrlPolicy(
      std::optional<policy::PolicyScope> scope,
      std::string_view url = kGuestUrl,
      policy::PolicyLevel level = policy::POLICY_LEVEL_MANDATORY) {
    policies_.Clear();
    if (scope) {
      policies_.Set(policy::key::kGeminiEnterpriseUrl, level, *scope,
                    policy::POLICY_SOURCE_PLATFORM, base::Value(url), nullptr);
    }
  }

  // `observers` tracks the observers of Chrome policy, like the real service.
  std::unique_ptr<TestingProfile> BuildProfile(
      std::optional<prefs::AssistantSelection> selection,
      bool policy_loaded = true,
      Observers* observers = nullptr) {
    auto policy_service =
        std::make_unique<testing::NiceMock<policy::MockPolicyService>>();
    ON_CALL(*policy_service, GetPolicies(testing::_))
        .WillByDefault(testing::ReturnRef(policies_));
    ON_CALL(*policy_service, IsInitializationComplete(testing::_))
        .WillByDefault(testing::Return(true));
    ON_CALL(*policy_service, IsFirstPolicyLoadComplete(testing::_))
        .WillByDefault(testing::Return(policy_loaded));
    if (observers) {
      ON_CALL(*policy_service,
              AddObserver(policy::POLICY_DOMAIN_CHROME, testing::_))
          .WillByDefault(
              [observers](policy::PolicyDomain,
                          policy::PolicyService::Observer* observer) {
                observers->insert(observer);
              });
      ON_CALL(*policy_service,
              RemoveObserver(policy::POLICY_DOMAIN_CHROME, testing::_))
          .WillByDefault(
              [observers](policy::PolicyDomain,
                          policy::PolicyService::Observer* observer) {
                observers->erase(observer);
              });
    }

    auto prefs =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
    RegisterUserProfilePrefs(prefs->registry());
    if (selection) {
      prefs->SetInteger(prefs::kGlicAssistantSelection,
                        std::to_underlying(*selection));
    }
    TestingProfile::Builder builder;
    builder.SetPolicyService(std::move(policy_service));
    builder.SetPrefService(std::move(prefs));
    return builder.Build();
  }

  // Simulates the end of the first policy load.
  static void FinishFirstPolicyLoad(Profile& profile,
                                    const Observers& observers) {
    ON_CALL(*static_cast<policy::MockPolicyService*>(
                profile.GetProfilePolicyConnector()->policy_service()),
            IsFirstPolicyLoadComplete(testing::_))
        .WillByDefault(testing::Return(true));
    for (policy::PolicyService::Observer* observer : Observers(observers)) {
      observer->OnFirstPoliciesLoaded(policy::POLICY_DOMAIN_CHROME);
    }
  }

  static void ExpectReset(const Profile& profile) {
    EXPECT_FALSE(profile.GetPrefs()
                     ->FindPreference(prefs::kGlicAssistantSelection)
                     ->HasUserSetting());
  }

  static void ExpectNotReset(const Profile& profile,
                             prefs::AssistantSelection selection) {
    EXPECT_EQ(profile.GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
              std::to_underlying(selection));
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  policy::PolicyMap policies_;
};

TEST_F(GlicAssistantSelectionResetTest, ResetsWhenPolicyUnset) {
  for (prefs::AssistantSelection selection :
       {prefs::AssistantSelection::kConsumer,
        prefs::AssistantSelection::kEnterprise}) {
    SCOPED_TRACE(std::to_underlying(selection));
    ExpectReset(*BuildProfile(selection));
  }
}

// With the choice prompt, a reset profile isn't migrated to `kEnterprise` when
// the policy returns, even if the migration didn't mark itself done because the
// policy hadn't loaded yet.
TEST_F(GlicAssistantSelectionResetTest, ResetMarksMigrationDoneWithChoice) {
  base::test::ScopedFeatureList choice_features;
  choice_features.InitWithFeatures({features::kGeicSidePanelAssistantChoice,
                                    features::kGeicProviderChangePrompt},
                                   {});
  Observers observers;
  std::unique_ptr<TestingProfile> profile =
      BuildProfile(prefs::AssistantSelection::kConsumer,
                   /*policy_loaded=*/false, &observers);
  ASSERT_FALSE(profile->GetPrefs()->GetBoolean(
      prefs::kGlicAssistantSelectionAutoMigrated));

  FinishFirstPolicyLoad(*profile, observers);

  ExpectReset(*profile);
  EXPECT_TRUE(profile->GetPrefs()->GetBoolean(
      prefs::kGlicAssistantSelectionAutoMigrated));
}

TEST_F(GlicAssistantSelectionResetTest,
       ResetDoesNotMarkMigrationWithoutChoice) {
  base::test::ScopedFeatureList choice_feature;
  choice_feature.InitAndDisableFeature(features::kGeicSidePanelAssistantChoice);
  std::unique_ptr<TestingProfile> profile =
      BuildProfile(prefs::AssistantSelection::kEnterprise);

  ExpectReset(*profile);
  EXPECT_FALSE(profile->GetPrefs()->GetBoolean(
      prefs::kGlicAssistantSelectionAutoMigrated));
}

TEST_F(GlicAssistantSelectionResetTest, KeepsSelectionWhenMachinePolicySet) {
  SetGeminiEnterpriseUrlPolicy(policy::POLICY_SCOPE_MACHINE);
  ExpectNotReset(*BuildProfile(prefs::AssistantSelection::kConsumer),
                 prefs::AssistantSelection::kConsumer);
}

TEST_F(GlicAssistantSelectionResetTest, ResetsWhenOnlyUserPolicySet) {
  SetGeminiEnterpriseUrlPolicy(policy::POLICY_SCOPE_USER);
  ExpectReset(*BuildProfile(prefs::AssistantSelection::kConsumer));
}

TEST_F(GlicAssistantSelectionResetTest, KeepsSelectionWithoutFeature) {
  base::test::ScopedFeatureList disable_feature;
  disable_feature.InitAndDisableFeature(
      features::kGeicResetAssistantSelectionOnPolicyRemoval);
  ExpectNotReset(*BuildProfile(prefs::AssistantSelection::kConsumer),
                 prefs::AssistantSelection::kConsumer);
}

TEST_F(GlicAssistantSelectionResetTest, KeepsSelectionWithoutGeic) {
  base::test::ScopedFeatureList disable_feature;
  disable_feature.InitAndDisableFeature(features::kGeic);
  ExpectNotReset(*BuildProfile(prefs::AssistantSelection::kConsumer),
                 prefs::AssistantSelection::kConsumer);
}

// Any value counts as set, even one that GEiC rejects.
TEST_F(GlicAssistantSelectionResetTest,
       KeepsSelectionWhenMachinePolicyInvalid) {
  SetGeminiEnterpriseUrlPolicy(policy::POLICY_SCOPE_MACHINE,
                               "https://example.com/");
  ExpectNotReset(*BuildProfile(prefs::AssistantSelection::kConsumer),
                 prefs::AssistantSelection::kConsumer);
}

// Some management tools clear the policy by setting it to "".
TEST_F(GlicAssistantSelectionResetTest, ResetsWhenMachinePolicyEmpty) {
  SetGeminiEnterpriseUrlPolicy(policy::POLICY_SCOPE_MACHINE, "");
  ExpectReset(*BuildProfile(prefs::AssistantSelection::kConsumer));
}

// The policy is mandatory-only, so a recommended value isn't applied.
TEST_F(GlicAssistantSelectionResetTest, ResetsWhenMachinePolicyRecommended) {
  SetGeminiEnterpriseUrlPolicy(policy::POLICY_SCOPE_MACHINE, kGuestUrl,
                               policy::POLICY_LEVEL_RECOMMENDED);
  ExpectReset(*BuildProfile(prefs::AssistantSelection::kConsumer));
}

TEST_F(GlicAssistantSelectionResetTest, ResetsWithGuestUrlSwitch) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      "geic-guest-url", kGuestUrl);
  ExpectReset(*BuildProfile(prefs::AssistantSelection::kConsumer));
}

TEST_F(GlicAssistantSelectionResetTest,
       KeepsSelectionWithAllowAssistantSwitchAndFinchUrl) {
  base::test::ScopedFeatureList allow_switch;
  allow_switch.InitWithFeaturesAndParameters(
      {{features::kGeic, {{"enabled", "true"}, {"geic-guest-url", kGuestUrl}}},
       {features::kGeicAllowAssistantSwitch, {}}},
      {});
  ExpectNotReset(*BuildProfile(prefs::AssistantSelection::kConsumer),
                 prefs::AssistantSelection::kConsumer);
}

TEST_F(GlicAssistantSelectionResetTest,
       KeepsSelectionWithAllowAssistantSwitchAndUserPolicy) {
  base::test::ScopedFeatureList allow_switch;
  allow_switch.InitAndEnableFeature(features::kGeicAllowAssistantSwitch);
  Observers observers;
  std::unique_ptr<TestingProfile> profile =
      BuildProfile(prefs::AssistantSelection::kConsumer,
                   /*policy_loaded=*/false, &observers);
  profile->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
  SetGeminiEnterpriseUrlPolicy(policy::POLICY_SCOPE_USER);
  static_cast<sync_preferences::TestingPrefServiceSyncable*>(
      profile->GetPrefs())
      ->SetManagedPref(prefs::kGlicGeminiEnterpriseUrl, base::Value(kGuestUrl));

  FinishFirstPolicyLoad(*profile, observers);
  ExpectNotReset(*profile, prefs::AssistantSelection::kConsumer);
}

TEST_F(GlicAssistantSelectionResetTest,
       ResetsWithAllowAssistantSwitchWithoutGuestUrl) {
  base::test::ScopedFeatureList allow_switch;
  allow_switch.InitAndEnableFeature(features::kGeicAllowAssistantSwitch);
  ExpectReset(*BuildProfile(prefs::AssistantSelection::kConsumer));
}

// Only checked at startup: the resetter stops observing after the first load.
TEST_F(GlicAssistantSelectionResetTest, DoesNotResetWhenPolicyRemovedLater) {
  SetGeminiEnterpriseUrlPolicy(policy::POLICY_SCOPE_MACHINE);
  Observers observers;
  std::unique_ptr<TestingProfile> profile =
      BuildProfile(prefs::AssistantSelection::kConsumer,
                   /*policy_loaded=*/false, &observers);
  FinishFirstPolicyLoad(*profile, observers);
  ExpectNotReset(*profile, prefs::AssistantSelection::kConsumer);

  policy::PolicyMap previous = policies_.Clone();
  SetGeminiEnterpriseUrlPolicy(std::nullopt);
  const policy::PolicyNamespace chrome_namespace(policy::POLICY_DOMAIN_CHROME,
                                                 std::string());
  for (policy::PolicyService::Observer* observer : Observers(observers)) {
    observer->OnPolicyUpdated(chrome_namespace, previous, policies_);
    observer->OnFirstPoliciesLoaded(policy::POLICY_DOMAIN_CHROME);
  }
  ExpectNotReset(*profile, prefs::AssistantSelection::kConsumer);
}

// Waits for the first policy load (cached or fetched), so a policy that hasn't
// loaded yet doesn't count as removed.
TEST_F(GlicAssistantSelectionResetTest, WaitsForFirstPolicyLoad) {
  Observers observers;
  std::unique_ptr<TestingProfile> profile =
      BuildProfile(prefs::AssistantSelection::kConsumer,
                   /*policy_loaded=*/false, &observers);
  ExpectNotReset(*profile, prefs::AssistantSelection::kConsumer);

  SetGeminiEnterpriseUrlPolicy(policy::POLICY_SCOPE_MACHINE);
  FinishFirstPolicyLoad(*profile, observers);
  ExpectNotReset(*profile, prefs::AssistantSelection::kConsumer);
}

TEST_F(GlicAssistantSelectionResetTest, ResetsOncePolicyLoadsUnset) {
  Observers observers;
  std::unique_ptr<TestingProfile> profile =
      BuildProfile(prefs::AssistantSelection::kConsumer,
                   /*policy_loaded=*/false, &observers);
  ExpectNotReset(*profile, prefs::AssistantSelection::kConsumer);

  FinishFirstPolicyLoad(*profile, observers);
  ExpectReset(*profile);
}

TEST_F(GlicAssistantSelectionResetTest,
       DoesNotObservePolicyWhenSelectionUnset) {
  Observers observers;
  std::unique_ptr<TestingProfile> profile =
      BuildProfile(/*selection=*/std::nullopt,
                   /*policy_loaded=*/false, &observers);
  profile->GetPrefs()->SetInteger(
      prefs::kGlicAssistantSelection,
      std::to_underlying(prefs::AssistantSelection::kConsumer));

  FinishFirstPolicyLoad(*profile, observers);
  ExpectNotReset(*profile, prefs::AssistantSelection::kConsumer);
}

// Destroying the profile while waiting for policy stops observing it.
TEST_F(GlicAssistantSelectionResetTest, StopsObservingWhenProfileDestroyed) {
  Observers observers;
  std::unique_ptr<TestingProfile> profile =
      BuildProfile(prefs::AssistantSelection::kConsumer,
                   /*policy_loaded=*/false, &observers);
  ASSERT_FALSE(observers.empty());

  profile.reset();
  EXPECT_TRUE(observers.empty());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

// The GE guest URL key is the latched guest URL without `hl` or `idp`.
TEST_F(GlicProviderLatchTest, GeminiEnterpriseGuestUrlKey) {
  Profile* profile = helper_.regular_profile();
  EXPECT_EQ(GetGlicProviderSpec(profile).GetGuestUrlKey(), kGuestUrl);
}

geic::GeicGuestUrl MakeTestGeicGuestUrl(std::string_view spec) {
  base::expected<geic::GeicGuestUrl, geic::GuestUrlError> guest_url =
      geic::GeicGuestUrl::FromSwitch(spec, /*allow_any_http_url=*/true);
  CHECK(guest_url.has_value());
  return *std::move(guest_url);
}

std::string GetGeminiEnterpriseGuestUrlKey(std::string_view guest_url) {
  return CreateGlicProviderSpec(
             GlicProvider::kGeminiEnterprise,
             {.geic_guest_url = MakeTestGeicGuestUrl(guest_url)})
      ->GetGuestUrlKey();
}

TEST(GlicProviderSpecTest, GeminiEnterpriseGuestUrlKeyDropsLocale) {
  EXPECT_EQ(GetGeminiEnterpriseGuestUrlKey(
                "https://business.gemini.google/side-panel?configId=abc&hl=en"),
            "https://business.gemini.google/side-panel?configId=abc");
  EXPECT_EQ(GetGeminiEnterpriseGuestUrlKey(
                "https://business.gemini.google/side-panel?hl=en&configId=abc"),
            "https://business.gemini.google/side-panel?configId=abc");
  EXPECT_EQ(GetGeminiEnterpriseGuestUrlKey(
                "https://business.gemini.google/side-panel?"
                "configId=abc&idp=locations%2Fglobal%2FworkforcePools%2Fp%2F"
                "providers%2Fokta&hl=en"),
            "https://business.gemini.google/side-panel?configId=abc");
}

TEST(GlicProviderSpecTest, GeminiEnterpriseGuestUrlKeyDropsEmptyQuery) {
  EXPECT_EQ(GetGeminiEnterpriseGuestUrlKey(
                "https://business.gemini.google/side-panel?hl=en"),
            "https://business.gemini.google/side-panel");
  EXPECT_EQ(
      GetGeminiEnterpriseGuestUrlKey(
          "https://business.gemini.google/side-panel?"
          "idp=locations%2Fglobal%2FworkforcePools%2Fp%2Fproviders%2Fokta"),
      "https://business.gemini.google/side-panel");
}

TEST(GlicProviderSpecTest, GeminiEnterpriseGuestUrlKeyKeepsOtherParams) {
  EXPECT_EQ(GetGeminiEnterpriseGuestUrlKey(
                "https://business.gemini.google/side-panel?configId=abc&cid=1"),
            "https://business.gemini.google/side-panel?configId=abc&cid=1");
  EXPECT_EQ(GetGeminiEnterpriseGuestUrlKey(
                "https://business.gemini.google/side-panel"),
            "https://business.gemini.google/side-panel");
}

// GE profiles are only latched with a valid guest URL.
TEST(GlicProviderSpecTest, GeminiEnterpriseWithoutGuestUrlCrashes) {
  EXPECT_CHECK_DEATH(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                         ->GetGuestUrlKey());
}

TEST(GlicProviderSpecTest, GetGeicSpec) {
  geic::GeicGuestUrl guest_url = MakeTestGeicGuestUrl(kGuestUrl);
  EXPECT_EQ(CreateGlicProviderSpec(GlicProvider::kGemini, {})->GetGeicSpec(),
            nullptr);
  EXPECT_EQ(CreateGlicProviderSpec(GlicProvider::kGemini,
                                   {.geic_guest_url = guest_url})
                ->GetGeicSpec(),
            nullptr);

  std::unique_ptr<const GlicProviderSpec> unset_geic_spec =
      CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});
  ASSERT_NE(unset_geic_spec->GetGeicSpec(), nullptr);
  EXPECT_EQ(unset_geic_spec->GetGeicSpec()->GetGeicGuestUrl(), nullptr);
  EXPECT_EQ(unset_geic_spec->GetGuestUrl(nullptr), GURL());

  std::unique_ptr<const GlicProviderSpec> geic_spec = CreateGlicProviderSpec(
      GlicProvider::kGeminiEnterprise, {.geic_guest_url = guest_url});
  ASSERT_NE(geic_spec->GetGeicSpec(), nullptr);
  ASSERT_NE(geic_spec->GetGeicSpec()->GetGeicGuestUrl(), nullptr);
  EXPECT_EQ(*geic_spec->GetGeicSpec()->GetGeicGuestUrl(), guest_url);
}

// The consumer guest URL key, for profiles and the fallback spec, is the guest
// URL host.
TEST(GlicProviderLatchDefaultTest, GeminiGuestUrlKeyIsHost) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kGlicGuestURL,
      "https://autopush.gemini.google.com/glic?foo=bar");
  ProfileTestingHelper helper;
  helper.SetUp();
  EXPECT_EQ(GetGlicProviderSpec(helper.regular_profile()).GetGuestUrlKey(),
            "autopush.gemini.google.com");
  EXPECT_EQ(GetGlicProviderSpec(nullptr).GetGuestUrlKey(),
            "autopush.gemini.google.com");
}

// A Gemini guest URL without a host falls back to the prod Gemini key.
TEST(GlicProviderLatchDefaultTest, GeminiGuestUrlWithoutHostUsesFallbackKey) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kGlicGuestURL, "file:///foo");
  EXPECT_EQ(GetGlicProviderSpec(nullptr).GetGuestUrlKey(), kGeminiGuestUrlKey);
}

// Consumer profiles latch their selected guest URL preset once at startup;
// mid-session pref or local_state edits do not mutate the active guest URL or
// key, and `--glic-guest-url` takes precedence over saved presets.
TEST(GlicProviderLatchDefaultTest,
     ConsumerGuestUrlPresetLatchesAtStartupAndYieldsToCommandLine) {
  content::BrowserTaskEnvironment task_environment;
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_TRUE(local_state);
  base::ScopedClosureRunner reset_local_state(base::BindOnce(
      [](PrefService* prefs) {
        prefs->ClearPref(prefs::kGlicGuestUrlPresetAutopush);
        prefs->ClearPref(prefs::kGlicGuestUrlPresetStaging);
      },
      base::Unretained(local_state)));

  local_state->SetString(prefs::kGlicGuestUrlPresetAutopush,
                         "https://autopush.example.com/glic");
  local_state->SetString(prefs::kGlicGuestUrlPresetStaging,
                         "https://staging.example.com/glic");

  auto build_profile_with_preset = [](prefs::GuestUrlPreset preset) {
    auto prefs =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
    RegisterUserProfilePrefs(prefs->registry());
    prefs->SetInteger(prefs::kGlicGuestUrlPresetType,
                      std::to_underlying(preset));
    TestingProfile::Builder builder;
    builder.SetPrefService(std::move(prefs));
    builder.AddTestingFactory(
        GlicKeyedServiceFactory::GetInstance(),
        BrowserContextKeyedServiceFactory::TestingFactory());
    return builder.Build();
  };

  std::unique_ptr<TestingProfile> autopush_profile =
      build_profile_with_preset(prefs::GuestUrlPreset::kAutopush);
  std::unique_ptr<TestingProfile> default_profile =
      build_profile_with_preset(prefs::GuestUrlPreset::kDefault);

  // Per-profile latching: `autopush_profile` uses Autopush while
  // `default_profile` uses the default guest URL.
  EXPECT_EQ(GetGlicProviderSpec(autopush_profile.get()).GetGuestUrlKey(),
            "autopush.example.com");
  EXPECT_EQ(GetGlicProviderSpec(autopush_profile.get())
                .GetUnlocalizedGuestUrl(/*profile=*/nullptr),
            GURL("https://autopush.example.com/glic"));
  EXPECT_NE(GetGlicProviderSpec(default_profile.get()).GetGuestUrlKey(),
            "autopush.example.com");

  // Mutating profile prefs or local_state after startup does not alter the
  // latched guest URL or key.
  autopush_profile->GetPrefs()->SetInteger(
      prefs::kGlicGuestUrlPresetType,
      std::to_underlying(prefs::GuestUrlPreset::kStaging));
  local_state->SetString(prefs::kGlicGuestUrlPresetAutopush,
                         "https://mutated.example.com/glic");
  EXPECT_EQ(GetGlicProviderSpec(autopush_profile.get()).GetGuestUrlKey(),
            "autopush.example.com");
  EXPECT_EQ(GetGlicProviderSpec(autopush_profile.get())
                .GetUnlocalizedGuestUrl(/*profile=*/nullptr),
            GURL("https://autopush.example.com/glic"));

  // `--glic-guest-url` overrides any latched preset URL.
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kGlicGuestURL, "https://cli.example.com/glic");
  EXPECT_EQ(GetGlicProviderSpec(autopush_profile.get()).GetGuestUrlKey(),
            "cli.example.com");
  EXPECT_EQ(GetGlicProviderSpec(autopush_profile.get())
                .GetUnlocalizedGuestUrl(/*profile=*/nullptr),
            GURL("https://cli.example.com/glic"));
}

// Only the consumer web client ever ran in the webview.
TEST(GlicProviderSpecTest, MigratesWebviewLocalStorage) {
  EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                  ->MigratesWebviewLocalStorage());
  EXPECT_FALSE(CreateGlicProviderSpec(
                   GlicProvider::kGeminiEnterprise,
                   {.geic_guest_url = MakeTestGeicGuestUrl(kGuestUrl)})
                   ->MigratesWebviewLocalStorage());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// With `features::kGeicSidePanelAssistantChoice`, a personal profile with a
// machine-scoped `GeminiEnterpriseUrl` policy that hasn't chosen a provider
// is asked in the side panel, unless it already onboarded to that Gemini
// Enterprise instance, which migrates it to `kEnterprise` once.
class GlicProviderLatchAutoMigrationTest : public GlicProviderLatchTest {
 public:
  GlicProviderLatchAutoMigrationTest() {
    choice_prompt_feature_.InitWithFeatures(
        {features::kGeicSidePanelAssistantChoice,
         features::kGeicProviderChangePrompt},
        {});
    scoped_command_line_.GetProcessCommandLine()->RemoveSwitch(
        "geic-guest-url");
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
  }

  ~GlicProviderLatchAutoMigrationTest() override {
    profile_.reset();
    policy_provider_.Shutdown();
  }

 protected:
  struct ProfileOptions {
    // The `GeminiEnterpriseUrl` policy, or nullptr for none.
    const char* policy_url = kGuestUrl;
    policy::PolicyScope policy_scope = policy::POLICY_SCOPE_MACHINE;
    prefs::AssistantSelection selection = prefs::AssistantSelection::kAuto;
    // The guest URL key whose GEiC FRE is completed, if any.
    std::optional<std::string> completed_fre_key;
    bool migrated = false;
    // Whether the first policy load is complete when the profile latches.
    bool policy_loaded = true;
  };

  // Builds a profile, which latches with `options`.
  Profile* BuildProfile(const ProfileOptions& options) {
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/options.policy_loaded);
    auto prefs =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
    RegisterUserProfilePrefs(prefs->registry());
    if (options.policy_url) {
      policy::PolicyMap policies;
      policies.Set(policy::key::kGeminiEnterpriseUrl,
                   policy::POLICY_LEVEL_MANDATORY, options.policy_scope,
                   policy::POLICY_SOURCE_CLOUD, base::Value(options.policy_url),
                   nullptr);
      policy_provider_.UpdateChromePolicy(policies);
      prefs->SetManagedPref(prefs::kGlicGeminiEnterpriseUrl,
                            base::Value(options.policy_url));
    }
    prefs->SetInteger(prefs::kGlicAssistantSelection,
                      std::to_underlying(options.selection));
    if (options.completed_fre_key) {
      base::DictValue completed_fre;
      completed_fre.Set(
          *options.completed_fre_key,
          base::DictValue().Set(
              "status",
              std::to_underlying(geic::prefs::GeicFreStatus::kCompleted)));
      prefs->SetDict(geic::prefs::kGeicCompletedFre, std::move(completed_fre));
    }
    prefs->SetBoolean(prefs::kGlicAssistantSelectionAutoMigrated,
                      options.migrated);

    policy::PolicyServiceImpl::Providers providers = {&policy_provider_};
    TestingProfile::Builder builder;
    builder.SetPolicyService(
        std::make_unique<policy::PolicyServiceImpl>(std::move(providers)));
    builder.SetPrefService(std::move(prefs));
    // The profile is eligible for Glic where `features::kGlic` is enabled by
    // default, and `GlicKeyedService` needs a `GlicProfileManager`, which this
    // test doesn't have.
    builder.AddTestingFactory(
        GlicKeyedServiceFactory::GetInstance(),
        BrowserContextKeyedServiceFactory::TestingFactory());
    profile_ = builder.Build();
    return profile_.get();
  }

  static int Selection(Profile* profile) {
    return profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection);
  }

  static bool Migrated(Profile* profile) {
    return profile->GetPrefs()->GetBoolean(
        prefs::kGlicAssistantSelectionAutoMigrated);
  }

 private:
  base::test::ScopedFeatureList choice_prompt_feature_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(GlicProviderLatchAutoMigrationTest, NotOnboardedIsNotMigrated) {
  Profile* profile = BuildProfile({});

  EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGeminiEnterprise);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_TRUE(Migrated(profile));
}

TEST_F(GlicProviderLatchAutoMigrationTest, OnboardedMigratesToEnterprise) {
  Profile* profile = BuildProfile(
      {.completed_fre_key = GetGeminiEnterpriseGuestUrlKey(kGuestUrl)});

  ExpectGeminiEnterprise(profile);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_TRUE(Migrated(profile));
}

// The FRE is looked up by the key of the latched spec, which drops `hl`.
TEST_F(GlicProviderLatchAutoMigrationTest, MatchesCanonicalGuestUrlKey) {
  constexpr char kPolicyUrlWithLocale[] =
      "https://business.gemini.google/side-panel?configId=abc&hl=en";
  Profile* profile = BuildProfile(
      {.policy_url = kPolicyUrlWithLocale,
       .completed_fre_key =
           "https://business.gemini.google/side-panel?configId=abc"});

  EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGeminiEnterprise);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_TRUE(Migrated(profile));
}

// Consent doesn't carry across Gemini Enterprise instances.
TEST_F(GlicProviderLatchAutoMigrationTest,
       OnboardedToOtherInstanceIsNotMigrated) {
  Profile* profile =
      BuildProfile({.completed_fre_key = GetGeminiEnterpriseGuestUrlKey(
                        "https://business.gemini.google/home/cid/other")});

  EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGeminiEnterprise);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_TRUE(Migrated(profile));
}

// `--geic-always-skip-fre` counts as onboarded.
TEST_F(GlicProviderLatchAutoMigrationTest, SkipFreSwitchMigrates) {
  scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
      ::switches::kGeicAlwaysSkipFre);
  Profile* profile = BuildProfile({});

  EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGeminiEnterprise);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_TRUE(Migrated(profile));
}

// Simulates a later startup: the first one marked the migration done, so an
// onboarded `kAuto` profile, e.g. one whose selection was reset since, isn't
// migrated again.
TEST_F(GlicProviderLatchAutoMigrationTest, SkipsWhenAlreadyMigrated) {
  Profile* profile = BuildProfile(
      {.completed_fre_key = GetGeminiEnterpriseGuestUrlKey(kGuestUrl),
       .migrated = true});

  EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGeminiEnterprise);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
}

TEST_F(GlicProviderLatchAutoMigrationTest, ExplicitSelectionIsKept) {
  Profile* profile = BuildProfile(
      {.selection = prefs::AssistantSelection::kConsumer,
       .completed_fre_key = GetGeminiEnterpriseGuestUrlKey(kGuestUrl)});

  EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGemini);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_TRUE(Migrated(profile));
}

// Without the policy, the profile isn't migrated but is marked done, so if it
// gets the policy later, it goes through the choice prompt.
TEST_F(GlicProviderLatchAutoMigrationTest, NoPolicyIsMarkedWithoutMigrating) {
  Profile* profile = BuildProfile(
      {.policy_url = nullptr,
       .completed_fre_key = GetGeminiEnterpriseGuestUrlKey(kGuestUrl)});

  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_TRUE(Migrated(profile));
}

// Before the first policy load, a missing policy may just not have loaded yet,
// so the migration isn't marked done and is checked again on a later startup.
TEST_F(GlicProviderLatchAutoMigrationTest, NoPolicyBeforeLoadIsNotMarked) {
  Profile* profile = BuildProfile(
      {.policy_url = nullptr,
       .completed_fre_key = GetGeminiEnterpriseGuestUrlKey(kGuestUrl),
       .policy_loaded = false});

  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_FALSE(Migrated(profile));
}

// A profile that can't switch providers (user-scoped policy) isn't migrated but
// is marked done, so if the policy moves to machine scope later, it goes
// through the choice prompt.
TEST_F(GlicProviderLatchAutoMigrationTest,
       NotSwitcherEligibleIsMarkedWithoutMigrating) {
  Profile* profile = BuildProfile(
      {.policy_scope = policy::POLICY_SCOPE_USER,
       .completed_fre_key = GetGeminiEnterpriseGuestUrlKey(kGuestUrl)});

  ExpectGeminiEnterprise(profile);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_TRUE(Migrated(profile));
}

// Without the choice flag, nothing is migrated or marked.
TEST_F(GlicProviderLatchAutoMigrationTest, NoMigrationWithoutFlag) {
  base::test::ScopedFeatureList choice_feature;
  choice_feature.InitAndDisableFeature(features::kGeicSidePanelAssistantChoice);
  Profile* profile = BuildProfile(
      {.completed_fre_key = GetGeminiEnterpriseGuestUrlKey(kGuestUrl)});

  ExpectGeminiEnterprise(profile);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_FALSE(Migrated(profile));
}

// With GEiC disabled (e.g. by a kill switch), there's no guest URL, so nothing
// is migrated or marked, and onboarded users can still migrate once it's back.
TEST_F(GlicProviderLatchAutoMigrationTest, NoMigrationWithoutGeic) {
  base::test::ScopedFeatureList geic_feature;
  geic_feature.InitAndDisableFeature(features::kGeic);
  Profile* profile = BuildProfile(
      {.completed_fre_key = GetGeminiEnterpriseGuestUrlKey(kGuestUrl)});

  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_FALSE(Migrated(profile));
}

// Without `kGeicProviderChangePrompt`, the assistant choice prompt is
// inactive, so nothing is migrated or marked.
TEST_F(GlicProviderLatchAutoMigrationTest,
       NoMigrationWithoutProviderChangePrompt) {
  base::test::ScopedFeatureList prompt_feature;
  prompt_feature.InitAndDisableFeature(features::kGeicProviderChangePrompt);
  Profile* profile = BuildProfile(
      {.completed_fre_key = GetGeminiEnterpriseGuestUrlKey(kGuestUrl)});

  ExpectGeminiEnterprise(profile);
  EXPECT_EQ(Selection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  EXPECT_FALSE(Migrated(profile));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace glic
