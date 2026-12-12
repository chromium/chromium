// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_enterprise_policy_checker.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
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
    scoped_platform_management_override_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForPlatform(),
            policy::EnterpriseManagementAuthority::NONE);
    ASSERT_TRUE(testing_profile_manager_.SetUp());
    profile_ = testing_profile_manager_.CreateTestingProfile("profile");
    checker_ = std::make_unique<ActorEnterprisePolicyChecker>(profile_);
  }

  void TearDown() override {
    checker_.reset();
    profile_ = nullptr;
    scoped_platform_management_override_.reset();
  }

 protected:
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_platform_management_override_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager testing_profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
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
       EvaluateDeviceManagedOnlyRespectsActuationPolicy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicActorCheckDeviceManagement);

  policy::ScopedManagementServiceOverrideForTesting platform_override(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);

  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);

  profile_->GetPrefs()->SetInteger(
      glic::prefs::kGlicActuationOnWeb,
      std::to_underlying(glic::prefs::GlicActuationOnWebPolicyState::kEnabled));
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            EnterprisePolicyChecker::UrlBlockReason::kNotBlocked);
}

TEST_F(ActorEnterprisePolicyCheckerTest,
       EvaluateDeviceManagedOnlyFeatureDisabledUnblocked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicActorCheckDeviceManagement);

  policy::ScopedManagementServiceOverrideForTesting platform_override(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);

  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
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

}  // namespace
}  // namespace actor
