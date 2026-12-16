// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/gemini_enterprise/geic_enabling.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/gemini_enterprise/geic_pref_names.h"
#include "chrome/browser/glic/gemini_enterprise/geic_sign_in_controller.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/metrics/variations/google_groups_manager_factory.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/testing_profile.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_service_impl.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/pref_names.h"
#include "components/variations/service/google_groups_manager.h"
#include "components/variations/service/google_groups_manager_prefs.h"
#include "components/variations/variations_seed_processor.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace geic {
namespace {

class GeicEnablingTest : public testing::Test {
 public:
  void SetUp() override {
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
  }

  void TearDown() override {
    profile_.reset();
    policy_provider_.Shutdown();
  }

 protected:
  TestingProfile* profile() {
    if (!profile_) {
      policy::PolicyServiceImpl::Providers providers = {&policy_provider_};
      TestingProfile::Builder builder;
      builder.SetPolicyService(
          std::make_unique<policy::PolicyServiceImpl>(std::move(providers)));
      profile_ = builder.Build();
    }
    return profile_.get();
  }

  void SetPolicyUrl(const std::string& url) {
    profile()->GetPrefs()->SetString(glic::prefs::kGlicGeminiEnterpriseUrl,
                                     url);
  }

  void SetPolicyWithScope(const std::string& url, policy::PolicyScope scope) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kGeminiEnterpriseUrl,
                 policy::POLICY_LEVEL_MANDATORY, scope,
                 policy::POLICY_SOURCE_CLOUD, base::Value(url), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
    SetPolicyUrl(url);
  }

  void SetSwitchUrl(const std::string& url) {
    scoped_command_line_.GetProcessCommandLine()->AppendSwitchASCII(
        kGeicGuestURLSwitch, url);
  }

  GURL ResolvePolicyUrl(const std::string& url) {
    SetPolicyUrl(url);
    std::optional<GeicGuestUrl> resolved = ResolveGeicGuestUrl(profile());
    return resolved ? resolved->url() : GURL();
  }

  // Sets the command-line switch URL and resolves the guest URL.
  GURL ResolveSwitchUrl(const std::string& url) {
    SetSwitchUrl(url);
    std::optional<GeicGuestUrl> resolved = ResolveGeicGuestUrl(profile());
    return resolved ? resolved->url() : GURL();
  }

  GURL ResolvedGuestUrl(content::BrowserContext* context) {
    std::optional<GeicGuestUrl> resolved = ResolveGeicGuestUrl(context);
    return resolved ? resolved->url() : GURL();
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedCommandLine scoped_command_line_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(GeicEnablingTest, DefaultState) {
#if BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(IsGeicEnabledByFeature());
  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());
  EXPECT_TRUE(
      ResolvePolicyUrl("https://business.gemini.google/side-panel").is_empty());
#else
  EXPECT_TRUE(IsGeicEnabledByFeature());
  // Without a configured guest URL, a profile is not in GEiC mode even though
  // `features::kGeic` is enabled by default.
  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());
  EXPECT_EQ(ResolvePolicyUrl("https://business.gemini.google/side-panel"),
            GURL("https://business.gemini.google/side-panel"));
#endif
}

TEST_F(GeicEnablingTest, FinchEnabledWithDefaults) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeic);

  EXPECT_TRUE(IsGeicEnabledByFeature());
  // Without a resolved guest URL, a profile is not in GEiC mode.
  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());
}

TEST_F(GeicEnablingTest, FinchEnabledWithExplicitDisabledParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "false"},
         {"geic-guest-url", "https://business.gemini.google/side-panel"}}}},
      {});

  EXPECT_FALSE(IsGeicEnabledByFeature());
  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());
}

TEST_F(GeicEnablingTest, FinchEnabledWithCustomGuestUrlParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", "https://business.gemini.google/side-panel"}}}},
      {});

  EXPECT_TRUE(IsGeicEnabledByFeature());
  std::optional<GeicGuestUrl> resolved = ResolveGeicGuestUrl(profile());
  ASSERT_TRUE(resolved.has_value());
  EXPECT_EQ(resolved->url(), GURL("https://business.gemini.google/side-panel"));
  EXPECT_EQ(resolved->source(), GuestUrlSource::kFinch);
}

TEST_F(GeicEnablingTest, FlagExplicitlyDisabledOverridesFinch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {},
      {{features::kGeic}});  // Explicitly disabled (e.g. via chrome://flags)
  SetSwitchUrl("https://business.gemini.google/cli-panel");

  EXPECT_FALSE(IsGeicEnabledByFeature());
  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());
}

TEST_F(GeicEnablingTest, FlagExplicitlyEnabledBypassesChecks) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeic);

  EXPECT_TRUE(IsGeicEnabledByFeature());
}

TEST_F(GeicEnablingTest, CommandLineSwitchOverridesGuestUrl) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeic);
  SetSwitchUrl("https://business.gemini.google/cli-panel");

  std::optional<GeicGuestUrl> resolved = ResolveGeicGuestUrl(profile());
  ASSERT_TRUE(resolved.has_value());
  EXPECT_EQ(resolved->url(), GURL("https://business.gemini.google/cli-panel"));
  EXPECT_EQ(resolved->source(), GuestUrlSource::kSwitch);
}

TEST_F(GeicEnablingTest, SwitchAcceptsAnyHttpOrHttpsUrlWithAllowAnyGuestUrl) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeic);

  // `--glic-dev` does not relax `--geic-guest-url` validation; only
  // `--geic-allow-any-guest-url` does.
  scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
      ::switches::kGlicDev);
  EXPECT_TRUE(
      ResolveSwitchUrl("https://custom-dev-host.internal:8443/side-panel")
          .is_empty());

  scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
      kGeicAllowAnyGuestURLSwitch);

  EXPECT_FALSE(
      ResolveSwitchUrl("https://business.gemini.google/side-panel").is_empty());
  EXPECT_FALSE(ResolveSwitchUrl("http://localhost:8080/side-panel").is_empty());
  EXPECT_FALSE(ResolveSwitchUrl("http://127.0.0.1:8080/side-panel").is_empty());
  EXPECT_FALSE(ResolveSwitchUrl("http://[::1]:8080/side-panel").is_empty());
  EXPECT_FALSE(
      ResolveSwitchUrl("https://localhost:8443/side-panel").is_empty());
  EXPECT_FALSE(
      ResolveSwitchUrl("https://localhost.corp.google.com:10443/side-panel")
          .is_empty());
  EXPECT_FALSE(
      ResolveSwitchUrl("http://custom-dev-host.internal:8080/side-panel")
          .is_empty());

  EXPECT_TRUE(ResolveSwitchUrl("ftp://localhost/side-panel").is_empty());
  EXPECT_TRUE(ResolveSwitchUrl("http://user:pass@localhost:8080/side-panel")
                  .is_empty());
  EXPECT_TRUE(ResolveSwitchUrl(
                  "https://user:pass@custom-dev-host.internal:8443/side-panel")
                  .is_empty());
}

TEST_F(GeicEnablingTest, PolicyAndFinchRejectNonAllowlistedHosts) {
  // `--glic-dev` and `--geic-allow-any-guest-url` must not relax policy or
  // Finch URL validation.
  scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
      ::switches::kGlicDev);
  scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
      kGeicAllowAnyGuestURLSwitch);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGeic,
      {{"geic-guest-url",
        "https://localhost.corp.google.com:10443/side-panel"}});
  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());
  EXPECT_TRUE(ResolvePolicyUrl("http://localhost:8080/side-panel").is_empty());
}

TEST_F(GeicEnablingTest, ResolveGeicGuestUrlPrecedence) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", "https://business.gemini.google/home/cid/finch"}}}},
      {});

  // Without policy or switch, Finch URL is validated and canonicalized.
  std::optional<GeicGuestUrl> resolved = ResolveGeicGuestUrl(profile());
  ASSERT_TRUE(resolved.has_value());
  EXPECT_EQ(resolved->url(),
            GURL("https://business.gemini.google/side-panel?configId=finch"));
  EXPECT_EQ(resolved->source(), GuestUrlSource::kFinch);

  // Policy outranks Finch.
  SetPolicyUrl("https://business.gemini.google/home/cid/policy");
  resolved = ResolveGeicGuestUrl(profile());
  ASSERT_TRUE(resolved.has_value());
  EXPECT_EQ(resolved->url(),
            GURL("https://business.gemini.google/side-panel?configId=policy"));
  EXPECT_EQ(resolved->source(), GuestUrlSource::kPolicy);

  // Switch outranks policy.
  SetSwitchUrl("https://business.gemini.google/home/cid/switch");
  resolved = ResolveGeicGuestUrl(profile());
  ASSERT_TRUE(resolved.has_value());
  EXPECT_EQ(resolved->url(),
            GURL("https://business.gemini.google/side-panel?configId=switch"));
  EXPECT_EQ(resolved->source(), GuestUrlSource::kSwitch);
}

TEST_F(GeicEnablingTest, DisallowedCandidateDoesNotFallThrough) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", "https://evil.com/side-panel"}}}},
      {});

  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());

  SetPolicyUrl("https://business.gemini.google/side-panel");
  SetSwitchUrl("https://evil.com/switch");
  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());

  // An unparsable switch value doesn't fall through either.
  SetSwitchUrl("not a url");
  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());

  // A disallowed policy URL does not fall through to a valid Finch URL.
  scoped_command_line_.GetProcessCommandLine()->RemoveSwitch(
      kGeicGuestURLSwitch);
  base::test::ScopedFeatureList valid_finch;
  valid_finch.InitAndEnableFeatureWithParameters(
      features::kGeic, {{"geic-guest-url",
                         "https://business-staging.gemini.google/side-panel"}});
  SetPolicyUrl("https://business-staging.gemini.google/side-panel");
  EXPECT_FALSE(ResolveGeicGuestUrl(profile()).has_value());
}

TEST_F(GeicEnablingTest, GoogleGroupsFilterEnablesOnlyMatchingProfile) {
  constexpr char kTeamfoodGroupId[] = "657956975164";
  constexpr char kGuestUrl[] =
      "https://ucs-app-autopush.corp.google.com/side-panel";

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", kGuestUrl},
         {variations::internal::kGoogleGroupFeatureParamName,
          kTeamfoodGroupId}}}},
      {});

  TestingPrefServiceSimple local_state;
  local_state.registry()->RegisterDictionaryPref(
      variations::prefs::kVariationsGoogleGroups);

  auto create_profile_with_groups =
      [&local_state](const std::vector<std::string>& groups) {
        TestingProfile::Builder builder;
        builder.AddTestingFactory(
            GoogleGroupsManagerFactory::GetInstance(),
            base::BindLambdaForTesting(
                [&local_state](content::BrowserContext* context)
                    -> std::unique_ptr<KeyedService> {
                  Profile* p = Profile::FromBrowserContext(context);
                  return std::make_unique<GoogleGroupsManager>(
                      local_state, p->GetPath().BaseName().AsUTF8Unsafe(),
                      *p->GetPrefs());
                }));
        std::unique_ptr<TestingProfile> profile = builder.Build();
        base::ListValue pref_groups_list;
        for (const std::string& group : groups) {
          base::DictValue group_dict;
          group_dict.Set(variations::kDogfoodGroupsSyncPrefGaiaIdKey, group);
          pref_groups_list.Append(std::move(group_dict));
        }
        profile->GetPrefs()->SetList(
#if BUILDFLAG(IS_CHROMEOS)
            variations::kOsDogfoodGroupsSyncPrefName,
#else
            variations::kDogfoodGroupsSyncPrefName,
#endif
            std::move(pref_groups_list));
        // Ensure GoogleGroupsManager is instantiated so it observes the pref.
        GoogleGroupsManagerFactory::GetForBrowserContext(profile.get());
        return profile;
      };

  // Profile in the required Google Group gets GEiC enabled with the Finch URL.
  std::unique_ptr<TestingProfile> corp_profile =
      create_profile_with_groups({kTeamfoodGroupId});
  std::optional<GeicGuestUrl> corp_resolved =
      ResolveGeicGuestUrl(corp_profile.get());
  ASSERT_TRUE(corp_resolved.has_value());
  EXPECT_EQ(corp_resolved->url(), GURL(kGuestUrl));

  // Personal profile not in the Google Group has GEiC disabled and falls back
  // to empty URL (so consumer GiC is used instead of the corp autopush URL).
  std::unique_ptr<TestingProfile> personal_profile =
      create_profile_with_groups({"111111111"});
  EXPECT_FALSE(ResolveGeicGuestUrl(personal_profile.get()).has_value());

  // Off-the-record and Guest profiles have no GoogleGroupsManager and must fail
  // closed rather than bypassing the Google Groups filter.
  EXPECT_FALSE(ResolveGeicGuestUrl(corp_profile->GetPrimaryOTRProfile(
                                       /*create_if_needed=*/true))
                   .has_value());
  EXPECT_FALSE(ResolveGeicGuestUrl(personal_profile->GetPrimaryOTRProfile(
                                       /*create_if_needed=*/true))
                   .has_value());
  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();
  EXPECT_FALSE(ResolveGeicGuestUrl(guest_profile.get()).has_value());
  EXPECT_FALSE(ResolveGeicGuestUrl(guest_profile->GetPrimaryOTRProfile(
                                       /*create_if_needed=*/true))
                   .has_value());

  // Unsynced profile with no groups also has the Finch guest URL ignored.
  std::unique_ptr<TestingProfile> unsynced_profile =
      create_profile_with_groups({});
  EXPECT_FALSE(ResolveGeicGuestUrl(unsynced_profile.get()).has_value());

  // A profile not in the Google Group (or unsynced) that has the
  // GeminiEnterpriseUrl admin policy configured still gets GEiC enabled via
  // the policy URL.
  std::unique_ptr<TestingProfile> policy_profile =
      create_profile_with_groups({});
  policy_profile->GetPrefs()->SetString(
      glic::prefs::kGlicGeminiEnterpriseUrl,
      "https://enterprise.gemini.cloud.google/side-panel");
  std::optional<GeicGuestUrl> policy_resolved =
      ResolveGeicGuestUrl(policy_profile.get());
  ASSERT_TRUE(policy_resolved.has_value());
  EXPECT_EQ(policy_resolved->url(),
            GURL("https://enterprise.gemini.cloud.google/side-panel"));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
TEST_F(GeicEnablingTest, ShouldLatchToGeminiEnterprise) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", "https://business.gemini.google/side-panel"}}}},
      {});

  TestingProfile* p = profile();
  base::expected<GeicGuestUrl, GuestUrlError> valid_guest_url =
      GeicGuestUrl::FromPolicy("https://business.gemini.google/side-panel");
  ASSERT_TRUE(valid_guest_url.has_value());
  const GeicGuestUrl* const kValidGuestUrl = &*valid_guest_url;

  SetPolicyWithScope("https://business.gemini.google/home/cid/device",
                     policy::POLICY_SCOPE_MACHINE);

  // Default pref (kAuto) on fresh profile with a valid guest URL -> Enterprise.
  EXPECT_TRUE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));

  // Explicit kAuto with a valid guest URL -> Enterprise.
  p->GetPrefs()->SetInteger(
      glic::prefs::kGlicAssistantSelection,
      static_cast<int>(glic::prefs::AssistantSelection::kAuto));
  EXPECT_TRUE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));

  // kConsumer with a machine-scoped policy on a personal profile -> Consumer.
  p->GetPrefs()->SetInteger(
      glic::prefs::kGlicAssistantSelection,
      static_cast<int>(glic::prefs::AssistantSelection::kConsumer));
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));

  // kConsumer on a managed profile is ignored -> Enterprise.
  p->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
  EXPECT_TRUE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));
  p->GetProfilePolicyConnector()->OverrideIsManagedForTesting(false);
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));

  // kConsumer with a user-scoped policy is ignored -> Enterprise.
  SetPolicyWithScope("https://business.gemini.google/home/cid/user",
                     policy::POLICY_SCOPE_USER);
  EXPECT_TRUE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));
  SetPolicyWithScope("https://business.gemini.google/home/cid/device",
                     policy::POLICY_SCOPE_MACHINE);
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));

  // kConsumer when consumer Gemini is disabled by policy -> Enterprise.
  p->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_TRUE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));
  p->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));

  // kConsumer is ignored when GEiC is resolved via --geic-guest-url switch ->
  // Enterprise.
  SetSwitchUrl("https://business.gemini.google/cli-panel");
  EXPECT_TRUE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));
  scoped_command_line_.GetProcessCommandLine()->RemoveSwitch(
      kGeicGuestURLSwitch);
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));

  // kConsumer is ignored when GEiC is resolved via Finch (no policy set) ->
  // Enterprise.
  policy_provider_.UpdateChromePolicy(policy::PolicyMap());
  SetPolicyUrl("");
  EXPECT_TRUE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));
  SetPolicyWithScope("https://business.gemini.google/home/cid/device",
                     policy::POLICY_SCOPE_MACHINE);
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));

  // kEnterprise with a valid guest URL -> Enterprise.
  p->GetPrefs()->SetInteger(
      glic::prefs::kGlicAssistantSelection,
      static_cast<int>(glic::prefs::AssistantSelection::kEnterprise));
  EXPECT_TRUE(ShouldLatchToGeminiEnterprise(p, kValidGuestUrl));

  // Empty guest URL -> Consumer regardless of selection.
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(p, nullptr));

  // Null BrowserContext -> Consumer.
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(nullptr, kValidGuestUrl));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

TEST_F(GeicEnablingTest, IsGeminiEnterpriseUrlSetByMachinePolicy) {
  EXPECT_FALSE(IsGeminiEnterpriseUrlSetByMachinePolicy(nullptr));
  EXPECT_FALSE(IsGeminiEnterpriseUrlSetByMachinePolicy(profile()));

  SetPolicyWithScope("https://business.gemini.google/home/cid/user",
                     policy::POLICY_SCOPE_USER);
  EXPECT_FALSE(IsGeminiEnterpriseUrlSetByMachinePolicy(profile()));

  SetPolicyWithScope("", policy::POLICY_SCOPE_MACHINE);
  EXPECT_FALSE(IsGeminiEnterpriseUrlSetByMachinePolicy(profile()));

  SetPolicyWithScope("https://business.gemini.google/home/cid/device",
                     policy::POLICY_SCOPE_MACHINE);
  EXPECT_TRUE(IsGeminiEnterpriseUrlSetByMachinePolicy(profile()));
}

TEST_F(GeicEnablingTest, CanSwitchBetweenGeminiProviders) {
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(nullptr));
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", "https://business.gemini.google/side-panel"}}}},
      {});

  // Finch URL alone does not allow switching by default.
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));

  // User-scoped policy does not allow switching by default.
  SetPolicyWithScope("https://business.gemini.google/home/cid/user",
                     policy::POLICY_SCOPE_USER);
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));

  // Machine-scoped policy with a disallowed URL does not allow switching.
  SetPolicyWithScope("https://evil.com/side-panel",
                     policy::POLICY_SCOPE_MACHINE);
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));

  // Machine-scoped policy with a valid URL allows switching on a personal
  // (unmanaged) profile on desktop, but not on Android.
  SetPolicyWithScope("https://business.gemini.google/home/cid/device",
                     policy::POLICY_SCOPE_MACHINE);
  EXPECT_EQ(CanSwitchBetweenGeminiProviders(profile()), !BUILDFLAG(IS_ANDROID));

  // Off-the-record profiles return false.
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true)));

  // On a managed profile, `CanSwitchBetweenGeminiProviders` returns false by
  // default even when the policy is machine-scoped.
  profile()->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));
  profile()->GetProfilePolicyConnector()->OverrideIsManagedForTesting(false);
  EXPECT_EQ(CanSwitchBetweenGeminiProviders(profile()), !BUILDFLAG(IS_ANDROID));

  // When consumer Gemini is disabled by admin policy (`GeminiSettings`), the
  // switch is not offered.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_EQ(CanSwitchBetweenGeminiProviders(profile()), !BUILDFLAG(IS_ANDROID));

  // Command-line switch takes precedence over the device policy.
  SetSwitchUrl("https://business.gemini.google/cli-panel");
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));
}

TEST_F(GeicEnablingTest, CanSwitchBetweenGeminiProvidersWithFeatureFlag) {
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(nullptr));
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));

  // Enabling `kGeicAllowAssistantSwitch` without a resolved GEiC guest URL does
  // not allow switching.
  {
    base::test::ScopedFeatureList flag_only;
    flag_only.InitAndEnableFeature(features::kGeicAllowAssistantSwitch);
    EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", "https://business.gemini.google/side-panel"}}}},
      {});

  // With `kGeicAllowAssistantSwitch` disabled (default), Finch URLs do not
  // allow switching.
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));

  base::test::ScopedFeatureList allow_switch;
  allow_switch.InitAndEnableFeature(features::kGeicAllowAssistantSwitch);

  base::expected<GeicGuestUrl, GuestUrlError> valid_guest_url =
      GeicGuestUrl::FromFinch("https://business.gemini.google/side-panel");
  ASSERT_TRUE(valid_guest_url.has_value());
  const GeicGuestUrl* const kValidGuestUrl = &*valid_guest_url;
  profile()->GetPrefs()->SetInteger(
      glic::prefs::kGlicAssistantSelection,
      static_cast<int>(glic::prefs::AssistantSelection::kConsumer));

  // Finch URL allows switching on both unmanaged and managed regular profiles.
  EXPECT_TRUE(CanSwitchBetweenGeminiProviders(profile()));
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(profile(), kValidGuestUrl));
  profile()->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
  EXPECT_TRUE(CanSwitchBetweenGeminiProviders(profile()));
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(profile(), kValidGuestUrl));

  // Off-the-record and Guest profiles cannot switch.
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true)));
  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(guest_profile.get()));

  // Consumer Gemini disabled by admin policy (`GeminiSettings`) disallows
  // switching even when `kGeicAllowAssistantSwitch` is enabled.
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));
  EXPECT_TRUE(ShouldLatchToGeminiEnterprise(profile(), kValidGuestUrl));
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      static_cast<int>(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_TRUE(CanSwitchBetweenGeminiProviders(profile()));

  // Policy-configured managed profiles (user-scoped or machine-scoped) can
  // switch when `kGeicAllowAssistantSwitch` is enabled.
  SetPolicyWithScope("https://ucs-widget.corp.google.com/side-panel",
                     policy::POLICY_SCOPE_USER);
  EXPECT_TRUE(CanSwitchBetweenGeminiProviders(profile()));
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(profile(), kValidGuestUrl));

  SetPolicyWithScope("https://ucs-widget.corp.google.com/side-panel",
                     policy::POLICY_SCOPE_MACHINE);
  EXPECT_TRUE(CanSwitchBetweenGeminiProviders(profile()));
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(profile(), kValidGuestUrl));

  // Disallowed policy URL resolves to no GEiC URL and cannot switch.
  SetPolicyWithScope("https://evil.com/side-panel",
                     policy::POLICY_SCOPE_MACHINE);
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(profile()));

  // Command-line `--geic-guest-url` also allows switching when the feature is
  // enabled.
  SetSwitchUrl("https://business.gemini.google/cli-panel");
  EXPECT_TRUE(CanSwitchBetweenGeminiProviders(profile()));
  EXPECT_FALSE(ShouldLatchToGeminiEnterprise(profile(), kValidGuestUrl));
}

TEST_F(GeicEnablingTest, AllowAssistantSwitchRespectsGoogleGroupsFilter) {
  constexpr char kGooglersGroupId[] = "429125351466";

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic, {{"enabled", "true"}}},
       {features::kGeicAllowAssistantSwitch,
        {{variations::internal::kGoogleGroupFeatureParamName,
          kGooglersGroupId}}}},
      {});

  TestingPrefServiceSimple local_state;
  local_state.registry()->RegisterDictionaryPref(
      variations::prefs::kVariationsGoogleGroups);

  auto create_policy_profile_with_groups =
      [&local_state](const std::vector<std::string>& groups) {
        TestingProfile::Builder builder;
        builder.AddTestingFactory(
            GoogleGroupsManagerFactory::GetInstance(),
            base::BindLambdaForTesting(
                [&local_state](content::BrowserContext* context)
                    -> std::unique_ptr<KeyedService> {
                  Profile* p = Profile::FromBrowserContext(context);
                  return std::make_unique<GoogleGroupsManager>(
                      local_state, p->GetPath().BaseName().AsUTF8Unsafe(),
                      *p->GetPrefs());
                }));
        std::unique_ptr<TestingProfile> profile = builder.Build();
        profile->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
        profile->GetPrefs()->SetString(
            glic::prefs::kGlicGeminiEnterpriseUrl,
            "https://ucs-widget.corp.google.com/side-panel");
        base::ListValue pref_groups_list;
        for (const std::string& group : groups) {
          base::DictValue group_dict;
          group_dict.Set(variations::kDogfoodGroupsSyncPrefGaiaIdKey, group);
          pref_groups_list.Append(std::move(group_dict));
        }
        profile->GetPrefs()->SetList(
#if BUILDFLAG(IS_CHROMEOS)
            variations::kOsDogfoodGroupsSyncPrefName,
#else
            variations::kDogfoodGroupsSyncPrefName,
#endif
            std::move(pref_groups_list));
        GoogleGroupsManagerFactory::GetForBrowserContext(profile.get());
        return profile;
      };

  // Profile in the required Google Group can switch.
  std::unique_ptr<TestingProfile> corp_profile =
      create_policy_profile_with_groups({kGooglersGroupId});
  EXPECT_TRUE(CanSwitchBetweenGeminiProviders(corp_profile.get()));

  // Profile not in the Google Group (or unsynced) cannot switch.
  std::unique_ptr<TestingProfile> other_profile =
      create_policy_profile_with_groups({"111111111"});
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(other_profile.get()));
  std::unique_ptr<TestingProfile> unsynced_profile =
      create_policy_profile_with_groups({});
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(unsynced_profile.get()));

  // Off-the-record profiles fail closed rather than bypassing the group filter.
  EXPECT_FALSE(CanSwitchBetweenGeminiProviders(
      corp_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true)));
}

TEST_F(GeicEnablingTest, GetGeicSkillsUrl) {
  // Resolves the guest URL from the `features::kGeic` guest URL param, so BYOID
  // Auth Portal URLs are unwrapped and the `idp` parameter is dropped.
  auto get_skills_url_for_finch_guest_url = [](const std::string& guest_url) {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kGeic,
          {{"enabled", "true"}, {"geic-guest-url", guest_url}}}},
        {});
    TestingProfile profile;
    return GetGeicSkillsUrl(&profile);
  };
  EXPECT_EQ(
      get_skills_url_for_finch_guest_url(
          "https://auth.cloud.google/signin/locations/global/workforcePools/"
          "my-pool-1/providers/my-idp?continueUrl=https%3A%2F%2F"
          "vertexaisearch.cloud.google%2Fhome%2Fcid%2Fabc123"),
      GURL("https://vertexaisearch.cloud.google/home/cid/abc123/r/skills"));
  EXPECT_EQ(
      get_skills_url_for_finch_guest_url(
          "https://gemini.cloud.google/work/cid/abc123/side-panel"),
      GURL("https://gemini.cloud.google/work/cid/abc123/customize/skills"));
  EXPECT_EQ(get_skills_url_for_finch_guest_url(""), GURL());

  // Does not forward `csesidx` from `glic::GeicSignInController`.
  {
    base::test::ScopedFeatureList workforce_feature_list;
    workforce_feature_list.InitWithFeaturesAndParameters(
        {{features::kGeic,
          {{"enabled", "true"},
           {"geic-guest-url",
            "https://vertexaisearch.cloud.google/home/cid/abc123"}}}},
        {});
    TestingProfile workforce_profile;
    content::RenderViewHostTestEnabler rvh_test_enabler;
    std::unique_ptr<content::WebContents> signin_contents =
        content::WebContentsTester::CreateTestWebContents(&workforce_profile,
                                                          nullptr);
    glic::GeicSignInController* controller =
        glic::GeicSignInController::GetForProfile(&workforce_profile);
    base::RunLoop run_loop;
    controller->ObserveSignInContentsForTesting(
        signin_contents.get(),
        url::Origin::Create(GURL("https://vertexaisearch.cloud.google")),
        run_loop.QuitClosure());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        signin_contents.get(),
        GURL("https://vertexaisearch.cloud.google/side-panel?csesidx=42"));
    run_loop.Run();
    ASSERT_EQ(
        controller->ResolveGuestUrl(
            GURL("https://vertexaisearch.cloud.google/side-panel")),
        GURL("https://vertexaisearch.cloud.google/side-panel?csesidx=42"));
    EXPECT_EQ(
        GetGeicSkillsUrl(&workforce_profile),
        GURL("https://vertexaisearch.cloud.google/home/cid/abc123/r/skills"));
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic, {{"enabled", "true"}}}}, {});

  // Consumer-latched profiles return an empty `GURL` even when
  // `::switches::kGlicGuestURL` is set.
  scoped_command_line_.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kGlicGuestURL,
      "https://gemini.google.com/work/cid/abc123/side-panel");
  EXPECT_EQ(GetGeicSkillsUrl(profile()), GURL());
}

TEST_F(GeicEnablingTest, SelectableStagesParsesValidJsonAndIgnoresInvalid) {
  EXPECT_TRUE(GetSelectableRolloutStages(nullptr).empty());

  {
    base::test::ScopedFeatureList malformed_json;
    malformed_json.InitWithFeaturesAndParameters(
        {{features::kGeic,
          {{"enabled", "true"}, {"geic-selectable-stages", "not-json"}}}},
        {});
    EXPECT_TRUE(GetSelectableRolloutStages(profile()).empty());
  }

  {
    base::test::ScopedFeatureList non_list_json;
    non_list_json.InitWithFeaturesAndParameters(
        {{features::kGeic,
          {{"enabled", "true"}, {"geic-selectable-stages", "{}"}}}},
        {});
    EXPECT_TRUE(GetSelectableRolloutStages(profile()).empty());
  }

  constexpr char kStagesJson[] = R"([
    {"id": "autopush", "label": "Autopush",
     "url": "https://business-autopush.gemini.google/side-panel"},
    {"id": "staging", "label": "Staging",
     "url": "https://business-staging.gemini.google/home/cid/stg"},
    {"id": "staging", "label": "Duplicate Staging",
     "url": "https://business.gemini.google/side-panel"},
    {"id": "http_only", "label": "Insecure",
     "url": "http://business.gemini.google/side-panel"},
    {"id": "disallowed", "label": "Disallowed Host",
     "url": "https://stage1.example.com/side-panel"},
    {"id": "", "label": "Missing Id",
     "url": "https://business.gemini.google/side-panel"},
    {"id": "missing_label", "label": "",
     "url": "https://business.gemini.google/side-panel"},
    "not-a-dict",
    {"id": "prod", "label": "Prod",
     "url": "https://business.gemini.google/side-panel"}
  ])";

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", "https://business.gemini.google/side-panel"},
         {"geic-selectable-stages", kStagesJson}}}},
      {});

  std::vector<GeicSelectableStage> stages =
      GetSelectableRolloutStages(profile());
  ASSERT_EQ(stages.size(), 3u);
  EXPECT_EQ(stages[0].id, "autopush");
  EXPECT_EQ(stages[0].label, "Autopush");
  EXPECT_EQ(stages[0].guest_url.url(),
            GURL("https://business-autopush.gemini.google/side-panel"));
  EXPECT_EQ(stages[1].id, "staging");
  EXPECT_EQ(stages[1].label, "Staging");
  EXPECT_EQ(
      stages[1].guest_url.url(),
      GURL("https://business-staging.gemini.google/side-panel?configId=stg"));
  EXPECT_EQ(stages[2].id, "prod");
  EXPECT_EQ(stages[2].label, "Prod");
  EXPECT_EQ(stages[2].guest_url.url(),
            GURL("https://business.gemini.google/side-panel"));

  // Off-the-record and Guest profiles do not expose selectable stages.
  EXPECT_TRUE(GetSelectableRolloutStages(
                  profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true))
                  .empty());
  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();
  EXPECT_FALSE(ResolveGeicGuestUrl(guest_profile.get()).has_value());
  EXPECT_TRUE(GetSelectableRolloutStages(guest_profile.get()).empty());
  EXPECT_TRUE(GetCurrentRolloutStageId(guest_profile.get(), stages).empty());
}

TEST_F(GeicEnablingTest, SelectedStageIdResolvesAndFallsBackToDefaultFinchUrl) {
  constexpr char kStagesJson[] = R"([
    {"id": "autopush", "label": "Autopush",
     "url": "https://business-autopush.gemini.google/side-panel"},
    {"id": "staging", "label": "Staging",
     "url": "https://business-staging.gemini.google/side-panel"},
    {"id": "prod", "label": "Prod",
     "url": "https://business.gemini.google/side-panel"}
  ])";

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", "https://business.gemini.google/side-panel"},
         {"geic-selectable-stages", kStagesJson}}},
       {features::kGeicProviderChangePrompt, {}}},
      {});

  // Fresh profile latches to default `geic-guest-url` ("prod").
  TestingProfile latched_profile;
  std::vector<GeicSelectableStage> stages =
      GetSelectableRolloutStages(&latched_profile);
  ASSERT_EQ(stages.size(), 3u);
  EXPECT_EQ(ResolvedGuestUrl(&latched_profile),
            GURL("https://business.gemini.google/side-panel"));
  EXPECT_EQ(GetCurrentRolloutStageId(&latched_profile, stages), "prod");

  // Selecting "staging" updates the resolved guest URL for next launch, while
  // `GetCurrentRolloutStageId` continues reporting the latched stage ("prod")
  // for the running session.
  latched_profile.GetPrefs()->SetString(prefs::kGeicSelectedStageId, "staging");
  EXPECT_EQ(ResolvedGuestUrl(&latched_profile),
            GURL("https://business-staging.gemini.google/side-panel"));
  EXPECT_EQ(GetCurrentRolloutStageId(&latched_profile, stages), "prod");
  EXPECT_EQ(glic::GlicEnabling::GetPendingProviderChange(&latched_profile),
            glic::GlicProviderChange::kGeicToOtherGeic);

  // Unknown stage ID falls back to `kGeicGuestURL`.
  latched_profile.GetPrefs()->SetString(prefs::kGeicSelectedStageId,
                                        "unknown_stage");
  EXPECT_EQ(ResolvedGuestUrl(&latched_profile),
            GURL("https://business.gemini.google/side-panel"));
}

TEST_F(GeicEnablingTest,
       LatchedUrlOutsideSelectableStagesKeepsCurrentStageEmptyUntilRestart) {
  constexpr char kStagesJson[] = R"([
    {"id": "autopush", "label": "Autopush",
     "url": "https://business-autopush.gemini.google/side-panel"},
    {"id": "staging", "label": "Staging",
     "url": "https://business-staging.gemini.google/side-panel"}
  ])";

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url", "https://enterprise.gemini.google.com/side-panel"},
         {"geic-selectable-stages", kStagesJson}}}},
      {});

  // Profile latches to `enterprise.gemini.google.com`, which is not in
  // `stages`.
  TestingProfile latched_profile;
  std::vector<GeicSelectableStage> stages =
      GetSelectableRolloutStages(&latched_profile);
  ASSERT_EQ(stages.size(), 2u);
  EXPECT_TRUE(GetCurrentRolloutStageId(&latched_profile, stages).empty());

  // Selecting "staging" in prefs must NOT cause `GetCurrentRolloutStageId` to
  // report "staging" while the session is still latched to the initial URL
  // (e.g. if a restart was aborted by `beforeunload`).
  latched_profile.GetPrefs()->SetString(prefs::kGeicSelectedStageId, "staging");
  EXPECT_EQ(ResolvedGuestUrl(&latched_profile),
            GURL("https://business-staging.gemini.google/side-panel"));
  EXPECT_TRUE(GetCurrentRolloutStageId(&latched_profile, stages).empty());
}

TEST_F(GeicEnablingTest, PolicyAndSwitchOverrideSelectedStage) {
  constexpr char kStagesJson[] = R"([
    {"id": "autopush", "label": "Autopush",
     "url": "https://business-autopush.gemini.google/side-panel"},
    {"id": "staging", "label": "Staging",
     "url": "https://business-staging.gemini.google/side-panel"}
  ])";

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{"enabled", "true"},
         {"geic-guest-url",
          "https://business-staging.gemini.google/side-panel"},
         {"geic-selectable-stages", kStagesJson}}}},
      {});

  profile()->GetPrefs()->SetString(prefs::kGeicSelectedStageId, "autopush");
  EXPECT_EQ(ResolvedGuestUrl(profile()),
            GURL("https://business-autopush.gemini.google/side-panel"));
  EXPECT_EQ(GetSelectableRolloutStages(profile()).size(), 2u);

  // Enterprise policy outranks `kGeicSelectedStageId` and hides selectable
  // stages.
  SetPolicyUrl("https://business.gemini.google/home/cid/policy");
  EXPECT_EQ(ResolvedGuestUrl(profile()),
            GURL("https://business.gemini.google/side-panel?configId=policy"));
  EXPECT_TRUE(GetSelectableRolloutStages(profile()).empty());

  // Command-line switch outranks both policy and `kGeicSelectedStageId`, and
  // hides selectable stages.
  SetSwitchUrl("https://business.gemini.google/home/cid/switch");
  EXPECT_EQ(ResolvedGuestUrl(profile()),
            GURL("https://business.gemini.google/side-panel?configId=switch"));
  EXPECT_TRUE(GetSelectableRolloutStages(profile()).empty());
}

TEST_F(GeicEnablingTest,
       CurrentStageIdIgnoresWorkforceCsesidxAndConsumerLatch) {
  constexpr char kStagesJson[] = R"([
    {"id": "workforce", "label": "Workforce",
     "url": "https://vertexaisearch.cloud.google/home/cid/abc123"},
    {"id": "prod", "label": "Prod",
     "url": "https://business.gemini.google/side-panel"}
  ])";

  // After Workforce Identity sign-in adds `csesidx` via `GeicSignInController`,
  // `GetCurrentRolloutStageId` still matches the raw latched `GeicGuestUrl`.
  {
    base::test::ScopedFeatureList workforce_feature_list;
    workforce_feature_list.InitWithFeaturesAndParameters(
        {{features::kGeic,
          {{"enabled", "true"},
           {"geic-guest-url",
            "https://vertexaisearch.cloud.google/home/cid/abc123"},
           {"geic-selectable-stages", kStagesJson}}}},
        {});
    TestingProfile workforce_profile;
    std::vector<GeicSelectableStage> stages =
        GetSelectableRolloutStages(&workforce_profile);
    ASSERT_EQ(stages.size(), 2u);

    content::RenderViewHostTestEnabler rvh_test_enabler;
    std::unique_ptr<content::WebContents> signin_contents =
        content::WebContentsTester::CreateTestWebContents(&workforce_profile,
                                                          nullptr);
    glic::GeicSignInController* controller =
        glic::GeicSignInController::GetForProfile(&workforce_profile);
    base::RunLoop run_loop;
    controller->ObserveSignInContentsForTesting(
        signin_contents.get(),
        url::Origin::Create(GURL("https://vertexaisearch.cloud.google")),
        run_loop.QuitClosure());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        signin_contents.get(),
        GURL("https://vertexaisearch.cloud.google/side-panel?csesidx=42"));
    run_loop.Run();
    ASSERT_EQ(
        controller->ResolveGuestUrl(GURL(
            "https://vertexaisearch.cloud.google/side-panel?configId=abc123")),
        GURL("https://vertexaisearch.cloud.google/"
             "side-panel?configId=abc123&csesidx=42"));
    EXPECT_EQ(GetCurrentRolloutStageId(&workforce_profile, stages),
              "workforce");
  }

  // Consumer-latched profile returns an empty stage ID even if `stages` is
  // non-empty.
  {
    base::test::ScopedFeatureList consumer_feature_list;
    consumer_feature_list.InitWithFeaturesAndParameters(
        {{features::kGeic,
          {{"enabled", "true"}, {"geic-selectable-stages", kStagesJson}}}},
        {});
    TestingProfile consumer_profile;
    std::vector<GeicSelectableStage> stages =
        GetSelectableRolloutStages(&consumer_profile);
    ASSERT_EQ(stages.size(), 2u);
    EXPECT_TRUE(GetCurrentRolloutStageId(&consumer_profile, stages).empty());
  }
}
}  // namespace
}  // namespace geic
