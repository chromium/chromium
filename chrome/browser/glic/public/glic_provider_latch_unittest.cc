// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_provider_latch.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_latch_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_testing_helper.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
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
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include <optional>
#include <set>

#include "chrome/browser/policy/profile_policy_connector.h"
#include "components/policy/core/common/mock_policy_service.h"
#include "content/public/test/browser_task_environment.h"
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
                      context, GlicProvider::kGemini, /*geic_options=*/{});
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
  return CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise,
                                {.guest_url = MakeTestGeicGuestUrl(guest_url)})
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
  EXPECT_EQ(
      CreateGlicProviderSpec(GlicProvider::kGemini, {.guest_url = guest_url})
          ->GetGeicSpec(),
      nullptr);

  std::unique_ptr<const GlicProviderSpec> unset_geic_spec =
      CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});
  ASSERT_NE(unset_geic_spec->GetGeicSpec(), nullptr);
  EXPECT_EQ(unset_geic_spec->GetGeicSpec()->GetGeicGuestUrl(), nullptr);
  EXPECT_EQ(unset_geic_spec->GetGuestUrl(nullptr), GURL());

  std::unique_ptr<const GlicProviderSpec> geic_spec = CreateGlicProviderSpec(
      GlicProvider::kGeminiEnterprise, {.guest_url = guest_url});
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

// Only the consumer web client ever ran in the webview.
TEST(GlicProviderSpecTest, MigratesWebviewLocalStorage) {
  EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                  ->MigratesWebviewLocalStorage());
  EXPECT_FALSE(
      CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise,
                             {.guest_url = MakeTestGeicGuestUrl(kGuestUrl)})
          ->MigratesWebviewLocalStorage());
}

}  // namespace
}  // namespace glic
