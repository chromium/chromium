// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_enterprise_policy_checker.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/actor/core/actor_features.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/startup_visibility.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/variations/service/test_variations_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace actor {
namespace {

class ActorEnterprisePolicyCheckerTest : public testing::Test {
 public:
  ActorEnterprisePolicyCheckerTest()
      : testing_profile_manager_(TestingBrowserProcess::GetGlobal()) {}
  ~ActorEnterprisePolicyCheckerTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(testing_profile_manager_.SetUp());
    profile_ = testing_profile_manager_.CreateTestingProfile("profile");
    unmanaged_override_ = std::make_unique<ScopedUnmanagedForTesting>(profile_);
    checker_ = std::make_unique<ActorEnterprisePolicyChecker>(profile_);
  }

  void TearDown() override {
    checker_.reset();
    unmanaged_override_.reset();
    profile_ = nullptr;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager testing_profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<ScopedUnmanagedForTesting> unmanaged_override_;
  std::unique_ptr<ActorEnterprisePolicyChecker> checker_;
};

TEST_F(ActorEnterprisePolicyCheckerTest, EvaluateDefaultUnblocked) {
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            EnterprisePolicyChecker::UrlBlockReason::kNotBlocked);
}

TEST_F(ActorEnterprisePolicyCheckerTest, EvaluateUrlBlocklistAndAllowlist) {
  base::test::TestFuture<void> on_url_lists_updated;
  base::CallbackListSubscription subscription =
      checker_->AddUrlListsUpdateObserver(
          on_url_lists_updated.GetRepeatingCallback());

  base::ListValue blocklist;
  blocklist.Append("blocked.example.com");
  profile_->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                                std::move(blocklist));

  base::ListValue allowlist;
  allowlist.Append("allowed.blocked.example.com");
  profile_->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebAllowedForURLs,
                                std::move(allowlist));
  ASSERT_TRUE(on_url_lists_updated.Wait());

  EXPECT_EQ(checker_->Evaluate(GURL("https://blocked.example.com/path")),
            EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);
  EXPECT_EQ(
      checker_->Evaluate(GURL("https://allowed.blocked.example.com/path")),
      EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);
  EXPECT_EQ(checker_->Evaluate(GURL("https://other.example.com/path")),
            EnterprisePolicyChecker::UrlBlockReason::kNotBlocked);
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       EvaluateManagedBrowserRespectsActuationPolicy) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::ManagementServiceFactory::GetForProfile(profile_),
      policy::EnterpriseManagementAuthority::CLOUD);

  profile_->GetPrefs()->SetInteger(
      glic::prefs::kGlicActuationOnWeb,
      std::to_underlying(
          glic::prefs::GlicActuationOnWebPolicyState::kDisabled));

  base::test::TestFuture<void> on_url_lists_updated;
  base::CallbackListSubscription subscription =
      checker_->AddUrlListsUpdateObserver(
          on_url_lists_updated.GetRepeatingCallback());

  base::ListValue allowlist;
  allowlist.Append("allowed.example.com");
  profile_->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebAllowedForURLs,
                                std::move(allowlist));
  ASSERT_TRUE(on_url_lists_updated.Wait());

  EXPECT_EQ(checker_->Evaluate(GURL("https://unlisted.example.com/path")),
            EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);
  EXPECT_EQ(checker_->Evaluate(GURL("https://allowed.example.com/path")),
            EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);

  profile_->GetPrefs()->SetInteger(
      glic::prefs::kGlicActuationOnWeb,
      std::to_underlying(glic::prefs::GlicActuationOnWebPolicyState::kEnabled));
  EXPECT_EQ(checker_->Evaluate(GURL("https://unlisted.example.com/path")),
            EnterprisePolicyChecker::UrlBlockReason::kNotBlocked);
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       ValidateContentSentToRendererNullFrameReturnsAllowed) {
  base::test::TestFuture<EnterprisePolicyChecker::ContentValidationReason>
      future;
  checker_->ValidateContentSentToRenderer(nullptr, "clipboard content",
                                          future.GetCallback());
  EXPECT_EQ(future.Get(),
            EnterprisePolicyChecker::ContentValidationReason::kAllowed);
}

TEST_F(ActorEnterprisePolicyCheckerTest, HasUrlPolicyReflectsUrlLists) {
  EXPECT_FALSE(checker_->HasUrlPolicy());

  base::ListValue blocklist;
  blocklist.Append("blocked.example.com");
  profile_->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                                std::move(blocklist));
  EXPECT_TRUE(checker_->HasUrlPolicy());

  profile_->GetPrefs()->ClearPref(
      glic::prefs::kGlicActuationOnWebBlockedForURLs);
  EXPECT_FALSE(checker_->HasUrlPolicy());

  base::ListValue allowlist;
  allowlist.Append("allowed.example.com");
  profile_->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebAllowedForURLs,
                                std::move(allowlist));
  EXPECT_TRUE(checker_->HasUrlPolicy());

  profile_->GetPrefs()->ClearPref(
      glic::prefs::kGlicActuationOnWebAllowedForURLs);
  EXPECT_FALSE(checker_->HasUrlPolicy());
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       NullEnterprisePolicyCheckerHasNoUrlPolicy) {
  const EnterprisePolicyChecker* checker = GetNullEnterprisePolicyChecker();
  ASSERT_NE(checker, nullptr);
  EXPECT_FALSE(checker->HasUrlPolicy());
  EXPECT_FALSE(checker->IsBlockedByExplicitUrlFilter(GURL("blob:https://a/1")));
  EXPECT_EQ(checker->Evaluate(GURL("https://example.com/page")),
            EnterprisePolicyChecker::UrlBlockReason::kNotBlocked);
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       IsBlockedByExplicitUrlFilterIgnoresWildcard) {
  auto set_lists = [&](std::vector<const char*> block_patterns,
                       std::vector<const char*> allow_patterns) {
    base::test::TestFuture<void> on_url_lists_updated;
    base::CallbackListSubscription subscription =
        checker_->AddUrlListsUpdateObserver(
            on_url_lists_updated.GetRepeatingCallback());

    base::ListValue blocklist;
    for (const char* p : block_patterns) {
      blocklist.Append(p);
    }
    profile_->GetPrefs()->SetList(
        glic::prefs::kGlicActuationOnWebBlockedForURLs, std::move(blocklist));

    base::ListValue allowlist;
    for (const char* p : allow_patterns) {
      allowlist.Append(p);
    }
    profile_->GetPrefs()->SetList(
        glic::prefs::kGlicActuationOnWebAllowedForURLs, std::move(allowlist));
    ASSERT_TRUE(on_url_lists_updated.Wait());
  };

  ASSERT_NO_FATAL_FAILURE(set_lists({"*"}, {"example.com"}));
  EXPECT_FALSE(checker_->IsBlockedByExplicitUrlFilter(GURL("about:blank")));
  EXPECT_FALSE(checker_->IsBlockedByExplicitUrlFilter(
      GURL("blob:https://example.com/123")));

  ASSERT_NO_FATAL_FAILURE(set_lists({"*", "blob:*"}, {"example.com"}));
  EXPECT_FALSE(checker_->IsBlockedByExplicitUrlFilter(GURL("about:blank")));
  EXPECT_TRUE(checker_->IsBlockedByExplicitUrlFilter(
      GURL("blob:https://example.com/123")));

  ASSERT_NO_FATAL_FAILURE(
      set_lists({"*", "blob:*"}, {"example.com", "blob:*"}));
  EXPECT_FALSE(checker_->IsBlockedByExplicitUrlFilter(
      GURL("blob:https://example.com/123")));
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       IsExecuteJsAllowed_NullProfileReturnsFalse) {
  EXPECT_FALSE(ActorEnterprisePolicyChecker::IsExecuteJsAllowed(nullptr));
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       IsExecuteJsAllowed_UnmanagedConsumerAllowedWithoutActivatingTrial) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(kActorExecuteJsForEnterprise,
                                                  {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(kActorExecuteJsForEnterprise);
  ASSERT_TRUE(trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  EXPECT_TRUE(ActorEnterprisePolicyChecker::IsExecuteJsAllowed(profile_));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       IsExecuteJsAllowed_BlockedForManagedProfileUnlessFeatureEnabled) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::ManagementServiceFactory::GetForProfile(profile_),
      policy::EnterpriseManagementAuthority::CLOUD);

  {
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(kActorExecuteJsForEnterprise);
    EXPECT_FALSE(ActorEnterprisePolicyChecker::IsExecuteJsAllowed(profile_));
  }

  base::test::ScopedFeatureList feature_list(kActorExecuteJsForEnterprise);
  EXPECT_TRUE(ActorEnterprisePolicyChecker::IsExecuteJsAllowed(profile_));
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       IsExecuteJsAllowed_BlockedForManagedDeviceUnlessFeatureEnabled) {
  policy::ScopedManagementServiceOverrideForTesting platform_override(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);

  {
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(kActorExecuteJsForEnterprise);
    EXPECT_FALSE(ActorEnterprisePolicyChecker::IsExecuteJsAllowed(profile_));
  }

  base::test::ScopedFeatureList feature_list(kActorExecuteJsForEnterprise);
  EXPECT_TRUE(ActorEnterprisePolicyChecker::IsExecuteJsAllowed(profile_));
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       IsExecuteJsAllowed_BlockedForEnterpriseAccountUnlessFeatureEnabled) {
  TestingProfile* signed_in_profile =
      testing_profile_manager_.CreateTestingProfile(
          "user@example.com", IdentityTestEnvironmentProfileAdaptor::
                                  GetIdentityTestEnvironmentFactories());
  policy::ScopedManagementServiceOverrideForTesting profile_override(
      policy::ManagementServiceFactory::GetForProfile(signed_in_profile),
      policy::EnterpriseManagementAuthority::NONE);

  IdentityTestEnvironmentProfileAdaptor adaptor(signed_in_profile);
  AccountInfo account_info =
      adaptor.identity_test_env()->MakePrimaryAccountAvailable(
          "user@example.com", signin::ConsentLevel::kSignin);
  account_info =
      AccountInfo::Builder(account_info).SetHostedDomain("example.com").Build();
  signin::UpdateAccountInfoForAccount(
      adaptor.identity_test_env()->identity_manager(), account_info);

  {
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(kActorExecuteJsForEnterprise);
    EXPECT_FALSE(
        ActorEnterprisePolicyChecker::IsExecuteJsAllowed(signed_in_profile));
  }

  base::test::ScopedFeatureList feature_list(kActorExecuteJsForEnterprise);
  EXPECT_TRUE(
      ActorEnterprisePolicyChecker::IsExecuteJsAllowed(signed_in_profile));
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       IsExecuteJsAllowed_SignedInAccountWithUnknownManagementFailsClosed) {
  TestingProfile* signed_in_profile =
      testing_profile_manager_.CreateTestingProfile(
          "user@gmail.com", IdentityTestEnvironmentProfileAdaptor::
                                GetIdentityTestEnvironmentFactories());
  policy::ScopedManagementServiceOverrideForTesting profile_override(
      policy::ManagementServiceFactory::GetForProfile(signed_in_profile),
      policy::EnterpriseManagementAuthority::NONE);

  IdentityTestEnvironmentProfileAdaptor adaptor(signed_in_profile);
  AccountInfo account_info =
      adaptor.identity_test_env()->MakePrimaryAccountAvailable(
          "user@gmail.com", signin::ConsentLevel::kSignin);

  // Before extended AccountInfo populates `hosted_domain`, managed state is
  // unknown so execution fails closed unless `kActorExecuteJsForEnterprise` is
  // enabled.
  {
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(kActorExecuteJsForEnterprise);
    EXPECT_FALSE(
        ActorEnterprisePolicyChecker::IsExecuteJsAllowed(signed_in_profile));
  }
  {
    base::test::ScopedFeatureList enabled_feature_list(
        kActorExecuteJsForEnterprise);
    EXPECT_TRUE(
        ActorEnterprisePolicyChecker::IsExecuteJsAllowed(signed_in_profile));
  }

  // Once the account is confirmed to have no hosted domain, it is allowed.
  account_info = AccountInfo::Builder(account_info)
                     .SetHostedDomain(signin::constants::kNoHostedDomainFound)
                     .Build();
  signin::UpdateAccountInfoForAccount(
      adaptor.identity_test_env()->identity_manager(), account_info);
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(kActorExecuteJsForEnterprise);
  EXPECT_TRUE(
      ActorEnterprisePolicyChecker::IsExecuteJsAllowed(signed_in_profile));
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       IsExecuteJsAllowed_PolicyControlExemptionAllowsManaged) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(kActorExecuteJsForEnterprise);
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::ManagementServiceFactory::GetForProfile(profile_),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);
  ASSERT_FALSE(ActorEnterprisePolicyChecker::IsExecuteJsAllowed(profile_));

  base::test::ScopedFeatureList feature_list(
      features::kGlicActorPolicyControlExemption);
  EXPECT_TRUE(ActorEnterprisePolicyChecker::IsExecuteJsAllowed(profile_));
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       IsExecuteJsAllowed_DogfoodExemptionRequiresGoogleInternalAccount) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(kActorExecuteJsForEnterprise);
  TestingPrefServiceSimple local_state;
  variations::TestVariationsService::RegisterPrefs(local_state.registry());
  metrics::TestEnabledStateProvider enabled_state_provider(/*consent=*/false,
                                                           /*enabled=*/false);
  auto metrics_state_manager = metrics::MetricsStateManager::Create(
      &local_state, &enabled_state_provider, std::wstring(), base::FilePath(),
      metrics::StartupVisibility::kUnknown);
  auto variations_service = std::make_unique<variations::TestVariationsService>(
      &local_state, metrics_state_manager.get());
  TestingBrowserProcess::GetGlobal()->SetVariationsService(
      variations_service.get());
  base::ScopedClosureRunner reset_variations(base::BindOnce([] {
    TestingBrowserProcess::GetGlobal()->SetVariationsService(nullptr);
  }));

  TestingProfile* google_profile =
      testing_profile_manager_.CreateTestingProfile("user@google.com");
  TestingProfile* external_profile =
      testing_profile_manager_.CreateTestingProfile("user@example.com");
  policy::ScopedManagementServiceOverrideForTesting google_override(
      policy::ManagementServiceFactory::GetForProfile(google_profile),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);
  policy::ScopedManagementServiceOverrideForTesting external_override(
      policy::ManagementServiceFactory::GetForProfile(external_profile),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);

  variations_service->SetIsLikelyDogfoodClientForTesting(false);
  EXPECT_FALSE(
      ActorEnterprisePolicyChecker::IsExecuteJsAllowed(google_profile));

  variations_service->SetIsLikelyDogfoodClientForTesting(true);
  EXPECT_TRUE(ActorEnterprisePolicyChecker::IsExecuteJsAllowed(google_profile));
  EXPECT_FALSE(
      ActorEnterprisePolicyChecker::IsExecuteJsAllowed(external_profile));
}

}  // namespace
}  // namespace actor
