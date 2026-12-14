// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/country_locale_filter/country_locale_filter.h"
#include "chrome/browser/indigo/indigo_prefs.h"
#include "chrome/browser/indigo/indigo_service.h"
#include "chrome/browser/indigo/indigo_service_factory.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#endif

namespace indigo {

namespace {

// See `GenAIDefaultSettings.yaml`.
constexpr int kGenAiDefaultSettingsAllowed = 0;
constexpr int kGenAiDefaultSettingsAllowedWithoutModelImprovement = 1;
constexpr int kGenAiDefaultSettingsDisabled = 2;

class IndigoPolicyTest : public policy::PolicyTest {
 public:
  IndigoPolicyTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kIndigo,
        {{features::kIndigoAllowForEnterprise.name, "true"}});
  }
  ~IndigoPolicyTest() override = default;

  Profile* profile() { return chrome_test_utils::GetProfile(this); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    policy::PolicyTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchPath(
        "indigo-script", base::FilePath(FILE_PATH_LITERAL("/test/script.js")));
  }

  void SetUpOnMainThread() override {
    policy::PolicyTest::SetUpOnMainThread();
    auto* identity_manager = IdentityManagerFactory::GetForProfile(profile());
    AccountInfo info = signin::MakePrimaryAccountAvailable(
        identity_manager, "test@example.com", signin::ConsentLevel::kSignin);
    AccountCapabilitiesTestMutator mutator(&info);
    mutator.set_can_use_model_execution_features(true);
    signin::UpdateAccountInfoForAccount(identity_manager, info);
#if BUILDFLAG(IS_CHROMEOS)
    stub_install_attributes_.Get()->SetCloudManaged("example.com", "device_id");
#endif
  }

  void SetPolicyCombination(std::optional<int> indigo_policy,
                            std::optional<int> gen_ai_policy) {
    policy::PolicyMap policies;
    if (indigo_policy.has_value()) {
      policies.Set(policy::key::kTryOnYouSettings,
                   policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                   policy::POLICY_SOURCE_CLOUD,
                   base::Value(indigo_policy.value()), nullptr);
    }
    if (gen_ai_policy.has_value()) {
      policies.Set(policy::key::kGenAiDefaultSettings,
                   policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                   policy::POLICY_SOURCE_CLOUD,
                   base::Value(gen_ai_policy.value()), nullptr);
    }
    UpdateProviderPolicy(policies);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  // Make the region deterministic, regardless of where the test runs.
  ScopedRegionSignalsOverrideForTesting region_override_{
      TestRegion::kUSEnglish};
#if BUILDFLAG(IS_CHROMEOS)
  ash::ScopedStubInstallAttributes stub_install_attributes_;
#endif
};

IN_PROC_BROWSER_TEST_F(IndigoPolicyTest, PolicyCombinations) {
  IndigoService* service = nullptr;

  {
    SCOPED_TRACE("PolicyEnabledWithModelImprovement");
    SetPolicyCombination(prefs::Policy::kAllowed, std::nullopt);
    service = IndigoServiceFactory::GetForProfile(profile());
    ASSERT_NE(service, nullptr);
    EXPECT_NE(service->GetLocalEligibility(),
              LocalEligibility::kDisabledByPolicy);
    EXPECT_TRUE(service->IsModelImprovementAllowed());
  }

  {
    SCOPED_TRACE("PolicyEnabledWithoutModelImprovement");
    SetPolicyCombination(prefs::Policy::kAllowedWithoutModelImprovement,
                         std::nullopt);
    EXPECT_NE(service->GetLocalEligibility(),
              LocalEligibility::kDisabledByPolicy);
    EXPECT_FALSE(service->IsModelImprovementAllowed());
  }

  {
    SCOPED_TRACE("PolicyDisabled");
    SetPolicyCombination(prefs::Policy::kDisallowed, std::nullopt);
    EXPECT_EQ(service->GetLocalEligibility(),
              LocalEligibility::kDisabledByPolicy);
  }

  {
    SCOPED_TRACE("PolicyDefaultSettingsAllowed");
    SetPolicyCombination(std::nullopt, kGenAiDefaultSettingsAllowed);
    EXPECT_NE(service->GetLocalEligibility(),
              LocalEligibility::kDisabledByPolicy);
    EXPECT_TRUE(service->IsModelImprovementAllowed());
  }

  {
    SCOPED_TRACE("PolicyDefaultSettingsDisabled");
    SetPolicyCombination(std::nullopt, kGenAiDefaultSettingsDisabled);
    EXPECT_EQ(service->GetLocalEligibility(),
              LocalEligibility::kDisabledByPolicy);
  }

  {
    SCOPED_TRACE("PolicyDefaultSettingsAllowedWithoutModelImprovement");
    SetPolicyCombination(std::nullopt,
                         kGenAiDefaultSettingsAllowedWithoutModelImprovement);
    EXPECT_NE(service->GetLocalEligibility(),
              LocalEligibility::kDisabledByPolicy);
    EXPECT_FALSE(service->IsModelImprovementAllowed());
  }

  {
    SCOPED_TRACE("SpecificPolicyDisabledOverridesDefaultSettingsAllowed");
    SetPolicyCombination(prefs::Policy::kDisallowed,
                         kGenAiDefaultSettingsAllowed);
    EXPECT_EQ(service->GetLocalEligibility(),
              LocalEligibility::kDisabledByPolicy);
  }

  {
    SCOPED_TRACE("SpecificPolicyAllowedOverridesDefaultSettingsDisabled");
    SetPolicyCombination(prefs::Policy::kAllowed,
                         kGenAiDefaultSettingsDisabled);
    EXPECT_NE(service->GetLocalEligibility(),
              LocalEligibility::kDisabledByPolicy);
  }
}

}  // namespace

}  // namespace indigo
