// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_assistant_switcher.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/browser_management/management_identity.h"
#include "chrome/browser/glic/common/glic_relaunch.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_latch.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "base/values.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_service_impl.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

namespace glic {
namespace {

mojom::SwitchAssistantResult RunSwitchAssistant(Profile& profile,
                                                mojom::AssistantTarget target) {
  base::test::TestFuture<mojom::SwitchAssistantResponsePtr> future;
  SwitchAssistant(profile, target, future.GetCallback());
  return future.Take()->result;
}

class GlicAssistantSwitcherUnitTest : public testing::Test {
 public:
  void SetUp() override {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGeic,
          {{"enabled", "true"},
           {"geic-guest-url", "https://business.gemini.google/side-panel"}}}},
        {});
    profile_ = std::make_unique<TestingProfile>();
  }

  void TearDown() override { profile_.reset(); }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<TestingProfile> profile_;

  // Counts restarts requested by `SwitchAssistant()` instead of restarting.
  int relaunch_count_ = 0;
  // Runs, if set, when a restart is requested.
  base::RepeatingClosure on_relaunch_;
  base::AutoReset<base::RepeatingClosure> reset_restart_ =
      SetRestartCallbackForTesting(base::BindLambdaForTesting([this]() {
        ++relaunch_count_;
        if (on_relaunch_) {
          on_relaunch_.Run();
        }
      }));
};

TEST_F(GlicAssistantSwitcherUnitTest, DisallowedByDefaultWithFinchUrl) {
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(CanSwitchToAnyAssistant(*profile_));
  EXPECT_FALSE(
      CanSwitchAssistant(*profile_, mojom::AssistantTarget::kGeminiConsumer));
  EXPECT_EQ(
      RunSwitchAssistant(*profile_, mojom::AssistantTarget::kGeminiConsumer),
      mojom::SwitchAssistantResult::kErrorNotAllowed);
  EXPECT_EQ(relaunch_count_, 0);
  EXPECT_EQ(profile_->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  histogram_tester.ExpectUniqueSample(
      "Glic.SwitchAssistant.Result.GeminiConsumer",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Enterprise.SwitchAssistant.Result.GeminiConsumer",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
}

TEST_F(GlicAssistantSwitcherUnitTest,
       AllowedWithFeatureFlagOnManagedFinchProfile) {
  base::test::ScopedFeatureList allow_switch;
  allow_switch.InitAndEnableFeature(features::kGeicAllowAssistantSwitch);
  TestingProfile::Builder builder;
  builder.OverridePolicyConnectorIsManagedForTesting(true);
  std::unique_ptr<TestingProfile> managed_profile = builder.Build();
  GlicEnabling::ScopedBypassEnablementChecksForTesting bypass_enablement_checks;
  managed_profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey,
      "https://business.gemini.google/side-panel");
  base::HistogramTester histogram_tester;
  base::test::TestFuture<mojom::SwitchAssistantResponsePtr> future;
  on_relaunch_ = base::BindLambdaForTesting([&]() {
    EXPECT_TRUE(future.IsReady());
    histogram_tester.ExpectUniqueSample(
        "Glic.SwitchAssistant.Result.GeminiConsumer",
        mojom::SwitchAssistantResult::kSuccess, 1);
    histogram_tester.ExpectUniqueSample(
        "Glic.Enterprise.SwitchAssistant.Result.GeminiConsumer",
        mojom::SwitchAssistantResult::kSuccess, 1);
    EXPECT_FALSE(managed_profile->GetPrefs()->HasPrefPath(
        prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  });

  EXPECT_TRUE(GetGlicProviderSpec(managed_profile.get())
                  .CanSwitchBetweenGeminiProviders());
  EXPECT_TRUE(CanSwitchToAnyAssistant(*managed_profile));
  EXPECT_FALSE(CanSwitchAssistant(*managed_profile,
                                  mojom::AssistantTarget::kGeminiEnterprise));
  EXPECT_TRUE(CanSwitchAssistant(*managed_profile,
                                 mojom::AssistantTarget::kGeminiConsumer));
  SwitchAssistant(*managed_profile, mojom::AssistantTarget::kGeminiConsumer,
                  future.GetCallback());
  EXPECT_EQ(future.Take()->result, mojom::SwitchAssistantResult::kSuccess);
  EXPECT_EQ(relaunch_count_, 1);
  EXPECT_EQ(
      managed_profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
      std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_FALSE(managed_profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
}

TEST_F(GlicAssistantSwitcherUnitTest,
       SwitchToEnterpriseAllowedWithFeatureFlag) {
  base::test::ScopedFeatureList allow_switch;
  allow_switch.InitAndEnableFeature(features::kGeicAllowAssistantSwitch);
  base::CallbackListSubscription subscription =
      BrowserContextDependencyManager::GetInstance()
          ->RegisterCreateServicesCallbackForTesting(
              base::BindLambdaForTesting([](content::BrowserContext* context) {
                Profile::FromBrowserContext(context)->GetPrefs()->SetInteger(
                    prefs::kGlicAssistantSelection,
                    std::to_underlying(prefs::AssistantSelection::kConsumer));
              }));
  TestingProfile::Builder builder;
  builder.OverridePolicyConnectorIsManagedForTesting(true);
  std::unique_ptr<TestingProfile> consumer_profile = builder.Build();
  GlicEnabling::ScopedBypassEnablementChecksForTesting bypass_enablement_checks;
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*consumer_profile),
            GlicProvider::kGemini);
  consumer_profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, "");
  base::HistogramTester histogram_tester;
  base::test::TestFuture<mojom::SwitchAssistantResponsePtr> future;
  on_relaunch_ = base::BindLambdaForTesting([&]() {
    EXPECT_TRUE(future.IsReady());
    histogram_tester.ExpectUniqueSample(
        "Glic.SwitchAssistant.Result.GeminiEnterprise",
        mojom::SwitchAssistantResult::kSuccess, 1);
    histogram_tester.ExpectUniqueSample(
        "Glic.Consumer.SwitchAssistant.Result.GeminiEnterprise",
        mojom::SwitchAssistantResult::kSuccess, 1);
    EXPECT_FALSE(consumer_profile->GetPrefs()->HasPrefPath(
        prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  });

  EXPECT_TRUE(GetGlicProviderSpec(consumer_profile.get())
                  .CanSwitchBetweenGeminiProviders());
  EXPECT_TRUE(CanSwitchToAnyAssistant(*consumer_profile));
  EXPECT_FALSE(CanSwitchAssistant(*consumer_profile,
                                  mojom::AssistantTarget::kGeminiConsumer));
  EXPECT_TRUE(CanSwitchAssistant(*consumer_profile,
                                 mojom::AssistantTarget::kGeminiEnterprise));
  SwitchAssistant(*consumer_profile, mojom::AssistantTarget::kGeminiEnterprise,
                  future.GetCallback());
  EXPECT_EQ(future.Take()->result, mojom::SwitchAssistantResult::kSuccess);
  EXPECT_EQ(relaunch_count_, 1);
  EXPECT_EQ(
      consumer_profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
      std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_FALSE(consumer_profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
}

TEST_F(GlicAssistantSwitcherUnitTest,
       DisallowedWithFeatureFlagWhenConsumerGeminiDisabledByPolicy) {
  base::test::ScopedFeatureList allow_switch;
  allow_switch.InitAndEnableFeature(features::kGeicAllowAssistantSwitch);
  profile_->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(CanSwitchToAnyAssistant(*profile_));
  EXPECT_FALSE(
      CanSwitchAssistant(*profile_, mojom::AssistantTarget::kGeminiConsumer));
  EXPECT_EQ(
      RunSwitchAssistant(*profile_, mojom::AssistantTarget::kGeminiConsumer),
      mojom::SwitchAssistantResult::kErrorNotAllowed);
  EXPECT_EQ(relaunch_count_, 0);
  EXPECT_EQ(profile_->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kAuto));
  histogram_tester.ExpectUniqueSample(
      "Glic.SwitchAssistant.Result.GeminiConsumer",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Enterprise.SwitchAssistant.Result.GeminiConsumer",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
}

TEST_F(GlicAssistantSwitcherUnitTest,
       AssistantChoicePromptWithAllowAssistantSwitch) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({features::kGeicAllowAssistantSwitch,
                             features::kGeicSidePanelAssistantChoice,
                             features::kGeicProviderChangePrompt},
                            {});
  TestingProfile::Builder builder;
  builder.OverridePolicyConnectorIsManagedForTesting(true);
  std::unique_ptr<TestingProfile> managed_profile = builder.Build();
  GlicEnabling::ScopedBypassEnablementChecksForTesting bypass_enablement_checks;

  EXPECT_EQ(GetAssistantChoiceState(*managed_profile),
            AssistantChoiceState::kPrompt);

  DeclineAssistantChoice(*managed_profile);
  EXPECT_EQ(GetAssistantChoiceState(*managed_profile),
            AssistantChoiceState::kRelaunchToGemini);
}

TEST_F(GlicAssistantSwitcherUnitTest, RejectsUnknownTarget) {
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(CanSwitchAssistant(*profile_, mojom::AssistantTarget::kUnknown));
  EXPECT_EQ(RunSwitchAssistant(*profile_, mojom::AssistantTarget::kUnknown),
            mojom::SwitchAssistantResult::kErrorInvalidTarget);
  EXPECT_EQ(relaunch_count_, 0);
  histogram_tester.ExpectUniqueSample(
      "Glic.SwitchAssistant.Result.Unknown",
      mojom::SwitchAssistantResult::kErrorInvalidTarget, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Enterprise.SwitchAssistant.Result.Unknown",
      mojom::SwitchAssistantResult::kErrorInvalidTarget, 1);
}

TEST_F(GlicAssistantSwitcherUnitTest, RejectsOffTheRecordProfile) {
  TestingProfile::Builder otr_builder;
  Profile* otr_profile = otr_builder.BuildIncognito(profile_.get());
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(CanSwitchToAnyAssistant(*otr_profile));
  EXPECT_FALSE(CanSwitchAssistant(*otr_profile,
                                  mojom::AssistantTarget::kGeminiConsumer));
  EXPECT_EQ(
      RunSwitchAssistant(*otr_profile, mojom::AssistantTarget::kGeminiConsumer),
      mojom::SwitchAssistantResult::kErrorNotAllowed);
  EXPECT_EQ(relaunch_count_, 0);
  histogram_tester.ExpectUniqueSample(
      "Glic.SwitchAssistant.Result.GeminiConsumer",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Enterprise.SwitchAssistant.Result.GeminiConsumer",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// Sets the GEiC guest URL through a mock `GeminiEnterpriseUrl` policy and
// builds a personal profile that latches with it.
class GlicAssistantSwitcherPolicyTest : public GlicAssistantSwitcherUnitTest {
 public:
  void SetUp() override {
    GlicAssistantSwitcherUnitTest::SetUp();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
  }

  void TearDown() override {
    policy_profile_.reset();
    policy_provider_.Shutdown();
    GlicAssistantSwitcherUnitTest::TearDown();
  }

 protected:
  static constexpr char kPolicyGuestUrl[] =
      "https://business.gemini.google/home/cid/abc123";

  // Sets the `GeminiEnterpriseUrl` policy at `scope`.
  void SetGeicPolicy(policy::PolicyScope scope) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kGeminiEnterpriseUrl,
                 policy::POLICY_LEVEL_MANDATORY, scope,
                 policy::POLICY_SOURCE_CLOUD, base::Value(kPolicyGuestUrl),
                 nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

  // Sets the policy at `scope` and creates a profile with `selection` that
  // latches with it.
  TestingProfile* CreatePolicyProfile(
      policy::PolicyScope scope,
      prefs::AssistantSelection selection = prefs::AssistantSelection::kAuto,
      bool is_managed = false) {
    SetGeicPolicy(scope);
    // The policy pref is set before the provider latches, when keyed services
    // are created.
    base::CallbackListSubscription subscription =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindLambdaForTesting(
                    [selection](content::BrowserContext* context) {
                      PrefService* prefs =
                          Profile::FromBrowserContext(context)->GetPrefs();
                      prefs->SetString(prefs::kGlicGeminiEnterpriseUrl,
                                       kPolicyGuestUrl);
                      prefs->SetInteger(prefs::kGlicAssistantSelection,
                                        std::to_underlying(selection));
                    }));
    policy::PolicyServiceImpl::Providers providers = {&policy_provider_};
    TestingProfile::Builder builder;
    if (is_managed) {
      builder.OverridePolicyConnectorIsManagedForTesting(true);
    }
    builder.SetPolicyService(
        std::make_unique<policy::PolicyServiceImpl>(std::move(providers)));
    policy_profile_ = builder.Build();
    // Makes the signed-out testing profile eligible. Set after building it, or
    // keyed services that need a `ProfileManager` get created.
    bypass_enablement_checks_.emplace();
    return policy_profile_.get();
  }

  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  std::unique_ptr<TestingProfile> policy_profile_;
  std::optional<GlicEnabling::ScopedBypassEnablementChecksForTesting>
      bypass_enablement_checks_;
};

TEST_F(GlicAssistantSwitcherPolicyTest, SwitchToConsumerAllowed) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);
  profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, kPolicyGuestUrl);
  base::HistogramTester histogram_tester;
  base::test::TestFuture<mojom::SwitchAssistantResponsePtr> future;
  // The callback runs, the result is recorded, and the known provider is
  // cleared before the restart is requested, since the browser may shut down
  // before code after the restart request runs.
  on_relaunch_ = base::BindLambdaForTesting([&]() {
    EXPECT_TRUE(future.IsReady());
    histogram_tester.ExpectUniqueSample(
        "Glic.SwitchAssistant.Result.GeminiConsumer",
        mojom::SwitchAssistantResult::kSuccess, 1);
    histogram_tester.ExpectUniqueSample(
        "Glic.Enterprise.SwitchAssistant.Result.GeminiConsumer",
        mojom::SwitchAssistantResult::kSuccess, 1);
    EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
        prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  });

  EXPECT_TRUE(CanSwitchToAnyAssistant(*profile));
  EXPECT_FALSE(
      CanSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiEnterprise));
  EXPECT_TRUE(
      CanSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer));
  SwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer,
                  future.GetCallback());
  EXPECT_EQ(future.Take()->result, mojom::SwitchAssistantResult::kSuccess);
  EXPECT_EQ(relaunch_count_, 1);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
}

TEST_F(GlicAssistantSwitcherPolicyTest,
       SwitchToEnterpriseNotAllowedWhenAlreadyLatchedToEnterprise) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);
  profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, kPolicyGuestUrl);
  base::HistogramTester histogram_tester;

  EXPECT_EQ(
      RunSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiEnterprise),
      mojom::SwitchAssistantResult::kErrorNotAllowed);
  EXPECT_EQ(relaunch_count_, 0);
  EXPECT_TRUE(profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  histogram_tester.ExpectUniqueSample(
      "Glic.SwitchAssistant.Result.GeminiEnterprise",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Enterprise.SwitchAssistant.Result.GeminiEnterprise",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
}

TEST_F(GlicAssistantSwitcherPolicyTest, SwitchToEnterpriseAllowed) {
  TestingProfile* profile = CreatePolicyProfile(
      policy::POLICY_SCOPE_MACHINE, prefs::AssistantSelection::kConsumer);
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGemini);
  profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, "");
  base::HistogramTester histogram_tester;
  base::test::TestFuture<mojom::SwitchAssistantResponsePtr> future;
  on_relaunch_ = base::BindLambdaForTesting([&]() {
    EXPECT_TRUE(future.IsReady());
    histogram_tester.ExpectUniqueSample(
        "Glic.SwitchAssistant.Result.GeminiEnterprise",
        mojom::SwitchAssistantResult::kSuccess, 1);
    histogram_tester.ExpectUniqueSample(
        "Glic.Consumer.SwitchAssistant.Result.GeminiEnterprise",
        mojom::SwitchAssistantResult::kSuccess, 1);
    EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
        prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  });

  EXPECT_TRUE(CanSwitchToAnyAssistant(*profile));
  EXPECT_FALSE(
      CanSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer));
  EXPECT_TRUE(
      CanSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiEnterprise));
  SwitchAssistant(*profile, mojom::AssistantTarget::kGeminiEnterprise,
                  future.GetCallback());
  EXPECT_EQ(future.Take()->result, mojom::SwitchAssistantResult::kSuccess);
  EXPECT_EQ(relaunch_count_, 1);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
}

TEST_F(GlicAssistantSwitcherPolicyTest,
       SwitchToConsumerNotAllowedWhenAlreadyLatchedToConsumer) {
  TestingProfile* profile = CreatePolicyProfile(
      policy::POLICY_SCOPE_MACHINE, prefs::AssistantSelection::kConsumer);
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGemini);
  profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, "");
  base::HistogramTester histogram_tester;

  EXPECT_EQ(
      RunSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer),
      mojom::SwitchAssistantResult::kErrorNotAllowed);
  EXPECT_EQ(relaunch_count_, 0);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_TRUE(profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  histogram_tester.ExpectUniqueSample(
      "Glic.SwitchAssistant.Result.GeminiConsumer",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.SwitchAssistant.Result.GeminiConsumer",
      mojom::SwitchAssistantResult::kErrorNotAllowed, 1);
}

// A Gemini Enterprise profile that isn't eligible for consumer Gemini can't
// switch to it. The unmet system requirement stands in for any reason.
TEST_F(GlicAssistantSwitcherPolicyTest,
       SwitchToConsumerNotAllowedWhenIneligibleForConsumerGemini) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGeminiEnterprise);
  ASSERT_TRUE(
      CanSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer));
  bypass_enablement_checks_.reset();
  GlicEnabling::SetSystemRequirementMetForTesting(false);
  base::ScopedClosureRunner reset_system_requirement(base::BindOnce(
      &GlicEnabling::SetSystemRequirementMetForTesting, std::nullopt));
  ASSERT_FALSE(
      GlicEnabling::IsEnabledForProvider(profile, GlicProvider::kGemini));

  EXPECT_FALSE(CanSwitchToAnyAssistant(*profile));
  EXPECT_FALSE(
      CanSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer));
  EXPECT_EQ(
      RunSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer),
      mojom::SwitchAssistantResult::kErrorNotAllowed);
  EXPECT_EQ(relaunch_count_, 0);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kAuto));
}

TEST_F(GlicAssistantSwitcherPolicyTest, DisallowedWithUserScopePolicy) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_USER);

  EXPECT_FALSE(CanSwitchToAnyAssistant(*profile));
  EXPECT_FALSE(
      CanSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer));
  EXPECT_EQ(
      RunSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer),
      mojom::SwitchAssistantResult::kErrorNotAllowed);
  EXPECT_EQ(relaunch_count_, 0);
}

TEST_F(GlicAssistantSwitcherPolicyTest,
       DisallowedWhenPolicyScopeMovesToUserMidSession) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);
  // The provider latched while the policy was machine-scoped.
  ASSERT_TRUE(GetGlicProviderSpec(profile).CanSwitchBetweenGeminiProviders());

  SetGeicPolicy(policy::POLICY_SCOPE_USER);

  EXPECT_FALSE(CanSwitchToAnyAssistant(*profile));
  EXPECT_FALSE(
      CanSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer));
  EXPECT_EQ(
      RunSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer),
      mojom::SwitchAssistantResult::kErrorNotAllowed);
  EXPECT_EQ(relaunch_count_, 0);
}
TEST_F(GlicAssistantSwitcherPolicyTest,
       AllowedWithFeatureFlagOnManagedUserScopePolicyProfile) {
  base::test::ScopedFeatureList allow_switch;
  allow_switch.InitAndEnableFeature(features::kGeicAllowAssistantSwitch);
  TestingProfile* profile = CreatePolicyProfile(
      policy::POLICY_SCOPE_USER, prefs::AssistantSelection::kAuto,
      /*is_managed=*/true);

  EXPECT_TRUE(GetGlicProviderSpec(profile).CanSwitchBetweenGeminiProviders());
  EXPECT_TRUE(CanSwitchToAnyAssistant(*profile));
  EXPECT_TRUE(
      CanSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer));
  EXPECT_EQ(
      RunSwitchAssistant(*profile, mojom::AssistantTarget::kGeminiConsumer),
      mojom::SwitchAssistantResult::kSuccess);
  EXPECT_EQ(relaunch_count_, 1);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
}

TEST_F(GlicAssistantSwitcherPolicyTest,
       AssistantChoicePromptNotShownWithoutFeature) {
  base::test::ScopedFeatureList choice_feature;
  choice_feature.InitAndDisableFeature(features::kGeicSidePanelAssistantChoice);
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);

  EXPECT_EQ(GetAssistantChoiceState(*profile), AssistantChoiceState::kNone);
}

// Enables `features::kGeicSidePanelAssistantChoice`, so that a personal profile
// that hasn't chosen a provider is asked which one to use. It latches to Gemini
// Enterprise until it chooses.
class GlicAssistantChoicePromptTest : public GlicAssistantSwitcherPolicyTest {
 public:
  void SetUp() override {
    GlicAssistantSwitcherPolicyTest::SetUp();
    choice_prompt_feature_.InitWithFeatures(
        {features::kGeicSidePanelAssistantChoice,
         features::kGeicProviderChangePrompt},
        {});
  }

 protected:
  // Creates a personal profile that hasn't chosen a provider but latched to
  // consumer Gemini, e.g. because the admin set the policy after Chrome
  // launched.
  TestingProfile* CreateAutoProfileLatchedToGemini() {
    TestingProfile* profile = CreatePolicyProfile(
        policy::POLICY_SCOPE_MACHINE, prefs::AssistantSelection::kConsumer);
    profile->GetPrefs()->SetInteger(
        prefs::kGlicAssistantSelection,
        std::to_underlying(prefs::AssistantSelection::kAuto));
    return profile;
  }

 private:
  base::test::ScopedFeatureList choice_prompt_feature_;
};

TEST_F(GlicAssistantChoicePromptTest, ShownUntilUserChooses) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGeminiEnterprise);
  ASSERT_EQ(GlicEnabling::GetPendingProviderChange(profile),
            GlicProviderChange::kNone);

  EXPECT_EQ(GetAssistantChoiceState(*profile), AssistantChoiceState::kPrompt);

  profile->GetPrefs()->SetInteger(
      prefs::kGlicAssistantSelection,
      std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_EQ(GetAssistantChoiceState(*profile), AssistantChoiceState::kNone);
}

TEST_F(GlicAssistantChoicePromptTest, ShownWhenAutoLatchedToGemini) {
  TestingProfile* profile = CreateAutoProfileLatchedToGemini();
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGemini);
  ASSERT_EQ(GlicEnabling::GetPendingProviderChange(profile),
            GlicProviderChange::kGeminiToGeic);

  EXPECT_EQ(GetAssistantChoiceState(*profile), AssistantChoiceState::kPrompt);
}

TEST_F(GlicAssistantChoicePromptTest, NotShownWithUserScopePolicy) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_USER);

  EXPECT_EQ(GetAssistantChoiceState(*profile), AssistantChoiceState::kNone);
}

TEST_F(GlicAssistantChoicePromptTest, NoneForOffTheRecordProfile) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);
  // Otherwise building the incognito profile creates keyed services that need
  // a `ProfileManager`.
  bypass_enablement_checks_.reset();
  TestingProfile::Builder otr_builder;
  Profile* otr_profile = otr_builder.BuildIncognito(profile);

  EXPECT_EQ(GetAssistantChoiceState(*otr_profile), AssistantChoiceState::kNone);
}

// Once the choice applied, there's nothing left to choose.
TEST_F(GlicAssistantChoicePromptTest, NoneWhenEnterpriseChosen) {
  TestingProfile* profile = CreatePolicyProfile(
      policy::POLICY_SCOPE_MACHINE, prefs::AssistantSelection::kEnterprise);
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGeminiEnterprise);

  EXPECT_EQ(GetAssistantChoiceState(*profile), AssistantChoiceState::kNone);
}

// The relaunch prompt after the user chooses needs
// `kGeicProviderChangePrompt`, so the prompt doesn't apply without it.
TEST_F(GlicAssistantChoicePromptTest, NoneWithoutProviderChangePrompt) {
  base::test::ScopedFeatureList provider_change_prompt;
  provider_change_prompt.InitAndDisableFeature(
      features::kGeicProviderChangePrompt);
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);

  EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*profile),
            GlicProvider::kGeminiEnterprise);
  EXPECT_EQ(GetAssistantChoiceState(*profile), AssistantChoiceState::kNone);
}

// Choosing the provider the profile is already latched to needs no relaunch.
TEST_F(GlicAssistantChoicePromptTest, AcceptNeedsNoRelaunch) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);
  profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, kPolicyGuestUrl);

  AcceptAssistantChoice(*profile);

  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_EQ(GlicEnabling::GetPendingProviderChange(profile),
            GlicProviderChange::kNone);
  EXPECT_EQ(GetAssistantChoiceState(*profile), AssistantChoiceState::kNone);
  EXPECT_EQ(GetProviderSwitchNotice(*profile), GlicProviderChange::kNone);
  EXPECT_EQ(relaunch_count_, 0);
}

TEST_F(GlicAssistantChoicePromptTest, DeclineSwitchesToGeminiOnRelaunch) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);
  profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, kPolicyGuestUrl);

  DeclineAssistantChoice(*profile);

  // Chrome restarts only when the user clicks "Relaunch Chrome".
  EXPECT_EQ(relaunch_count_, 0);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  // Recorded as user-initiated, so that no notice is shown after the relaunch.
  EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  EXPECT_EQ(GetAssistantChoiceState(*profile),
            AssistantChoiceState::kRelaunchToGemini);

  MaybeRelaunchForProviderChange(profile);
  EXPECT_EQ(relaunch_count_, 1);
}

TEST_F(GlicAssistantChoicePromptTest, DeclineDoesNotOnboardProfile) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);

  DeclineAssistantChoice(*profile);

  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
}

TEST_F(GlicAssistantChoicePromptTest, AcceptAndDeclineIgnoredWhenNotShown) {
  TestingProfile* profile = CreatePolicyProfile(
      policy::POLICY_SCOPE_MACHINE, prefs::AssistantSelection::kConsumer);

  AcceptAssistantChoice(*profile);
  DeclineAssistantChoice(*profile);

  EXPECT_EQ(relaunch_count_, 0);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
}

TEST_F(GlicAssistantChoicePromptTest,
       AcceptAndDeclineIgnoredWhenRelaunchToGemini) {
  TestingProfile* profile = CreatePolicyProfile(policy::POLICY_SCOPE_MACHINE);
  DeclineAssistantChoice(*profile);
  ASSERT_EQ(GetAssistantChoiceState(*profile),
            AssistantChoiceState::kRelaunchToGemini);

  AcceptAssistantChoice(*profile);
  DeclineAssistantChoice(*profile);

  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_EQ(GetAssistantChoiceState(*profile),
            AssistantChoiceState::kRelaunchToGemini);
}

TEST_F(GlicAssistantChoicePromptTest,
       AcceptWhenLatchedToGeminiSwitchesToEnterpriseOnRelaunch) {
  TestingProfile* profile = CreateAutoProfileLatchedToGemini();
  profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, "");

  AcceptAssistantChoice(*profile);

  // Chrome restarts only when the user clicks "Relaunch Chrome".
  EXPECT_EQ(relaunch_count_, 0);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  // Recorded as user-initiated, so that no notice is shown after the relaunch.
  EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  EXPECT_EQ(GetAssistantChoiceState(*profile),
            AssistantChoiceState::kRelaunchToGeminiEnterprise);

  MaybeRelaunchForProviderChange(profile);
  EXPECT_EQ(relaunch_count_, 1);
}

TEST_F(GlicAssistantChoicePromptTest,
       DeclineWhenLatchedToGeminiNeedsNoRelaunch) {
  TestingProfile* profile = CreateAutoProfileLatchedToGemini();
  // A provider switch notice is due, e.g. the user used Gemini Enterprise
  // before.
  profile->GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, kPolicyGuestUrl);

  DeclineAssistantChoice(*profile);

  EXPECT_EQ(relaunch_count_, 0);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_EQ(GetAssistantChoiceState(*profile), AssistantChoiceState::kNone);
  // The user chose consumer Gemini, so they aren't told they were switched.
  EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey));
  EXPECT_EQ(GetProviderSwitchNotice(*profile), GlicProviderChange::kNone);
}

TEST_F(GlicAssistantChoicePromptTest,
       AcceptAndDeclineIgnoredWhenRelaunchToGeminiEnterprise) {
  TestingProfile* profile = CreateAutoProfileLatchedToGemini();
  AcceptAssistantChoice(*profile);
  ASSERT_EQ(GetAssistantChoiceState(*profile),
            AssistantChoiceState::kRelaunchToGeminiEnterprise);

  DeclineAssistantChoice(*profile);
  AcceptAssistantChoice(*profile);

  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicAssistantSelection),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_EQ(GetAssistantChoiceState(*profile),
            AssistantChoiceState::kRelaunchToGeminiEnterprise);
}

TEST_F(GlicAssistantSwitcherUnitTest, DescriptionIncludesDeviceManager) {
  {
    ScopedDeviceManagerForTesting device_manager("example.com");
    EXPECT_EQ(GetAssistantChoiceDescription(),
              l10n_util::GetStringFUTF16(
                  IDS_GLIC_PROVIDER_SWITCH_CHOICE_GEIC_AVAILABLE_BODY_1,
                  u"example.com"));
  }
  {
    ScopedDeviceManagerForTesting device_manager("");
    EXPECT_EQ(GetAssistantChoiceDescription(),
              l10n_util::GetStringFUTF16(
                  IDS_GLIC_PROVIDER_SWITCH_CHOICE_GEIC_AVAILABLE_BODY_1,
                  l10n_util::GetStringUTF16(
                      IDS_SETTINGS_GEIC_DEFAULT_MANAGEMENT_DOMAIN)));
  }
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace glic
