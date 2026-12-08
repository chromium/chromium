// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_policy_checker.h"

#import <memory>
#import <string>
#import <utility>

#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/values.h"
#import "components/policy/core/common/management/management_service.h"
#import "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/signin/public/identity_manager/signin_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

constexpr int kPolicyEnabled = 0;
constexpr int kPolicyDisabled = 1;

class GeminiActuationPolicyCheckerTest : public PlatformTest {
 protected:
  GeminiActuationPolicyCheckerTest() : management_service_({}) {}

  void SetUp() override {
    PlatformTest::SetUp();
    pref_service_.registry()->RegisterIntegerPref(
        prefs::kGeminiActOnWebSettings, kPolicyEnabled);
    pref_service_.registry()->RegisterListPref(
        prefs::kGeminiActOnWebAllowedForURLs);
    pref_service_.registry()->RegisterListPref(
        prefs::kGeminiActOnWebBlockedForURLs);

    checker_ = std::make_unique<GeminiActuationPolicyChecker>(
        &pref_service_, &management_service_,
        identity_test_env_.identity_manager());
  }

  // Signs in a primary account with `email` and `hosted_domain`.
  void SignIn(const std::string& email, const std::string& hosted_domain) {
    const AccountInfo account_info =
        identity_test_env_.MakePrimaryAccountAvailable(
            email, signin::ConsentLevel::kSignin);
    identity_test_env_.UpdateAccountInfoForAccount(
        AccountInfo::Builder(account_info)
            .SetHostedDomain(hosted_domain)
            .Build());
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple pref_service_;
  policy::ManagementService management_service_;
  signin::IdentityTestEnvironment identity_test_env_;
  std::unique_ptr<GeminiActuationPolicyChecker> checker_;
};

// Tests that `CanActOnWeb()` returns true by default when the policy is
// enabled.
TEST_F(GeminiActuationPolicyCheckerTest, CanActOnWeb_DefaultEnabled) {
  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that `CanActOnWeb()` returns false when the default policy is disabled
// and the allowlist is empty.
TEST_F(GeminiActuationPolicyCheckerTest,
       CanActOnWeb_DisabledWithEmptyAllowlist) {
  pref_service_.SetInteger(prefs::kGeminiActOnWebSettings, kPolicyDisabled);
  EXPECT_FALSE(checker_->CanActOnWeb());
}

// Tests that `CanActOnWeb()` returns true when the default policy is disabled
// but the allowlist is non-empty.
TEST_F(GeminiActuationPolicyCheckerTest,
       CanActOnWeb_DisabledWithNonEmptyAllowlist) {
  pref_service_.SetInteger(prefs::kGeminiActOnWebSettings, kPolicyDisabled);
  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));
  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that subscribers to `AddCanActOnWebChangedCallback()` are notified
// when `CanActOnWeb()` flips between true and false.
TEST_F(GeminiActuationPolicyCheckerTest,
       CanActOnWebChangedCallback_NotifiesOnChange) {
  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  pref_service_.SetInteger(prefs::kGeminiActOnWebSettings, kPolicyDisabled);
  EXPECT_FALSE(future.Take());

  pref_service_.SetInteger(prefs::kGeminiActOnWebSettings, kPolicyEnabled);
  EXPECT_TRUE(future.Take());
}

// Tests that subscribers to `AddCanActOnWebChangedCallback()` are also notified
// of policy updates that leave `CanActOnWeb()` unchanged.
TEST_F(GeminiActuationPolicyCheckerTest,
       CanActOnWebChangedCallbackNotifiesOnUpdateWithoutChange) {
  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  EXPECT_TRUE(future.Take());
}

// Tests that `Evaluate()` returns `kNotBlocked` by default for an unlisted URL.
TEST_F(GeminiActuationPolicyCheckerTest, Evaluate_DefaultNotBlocked) {
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);
}

// Tests that `Evaluate()` respects the URL blocklist and allowlist, and gives
// the allowlist precedence when a URL matches both.
TEST_F(GeminiActuationPolicyCheckerTest, Evaluate_BlocklistAndAllowlist) {
  pref_service_.SetList(prefs::kGeminiActOnWebBlockedForURLs,
                        base::ListValue().Append("blocked.example.com"));
  pref_service_.SetList(
      prefs::kGeminiActOnWebAllowedForURLs,
      base::ListValue().Append("allowed.blocked.example.com"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return checker_->Evaluate(GURL("https://blocked.example.com/path")) ==
           actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
  }));
  EXPECT_EQ(
      checker_->Evaluate(GURL("https://allowed.blocked.example.com/path")),
      actor::EnterprisePolicyUrlBlockReason::kExplicitlyAllowed);
  EXPECT_EQ(checker_->Evaluate(GURL("https://other.example.com/path")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);
}

// Tests that when `GeminiActOnWebSettings` is disabled, `Evaluate()` blocks
// unlisted URLs while still allowing URLs on the allowlist.
TEST_F(GeminiActuationPolicyCheckerTest,
       Evaluate_DisableByDefaultAllowsOnlyAllowListedUrls) {
  pref_service_.SetInteger(prefs::kGeminiActOnWebSettings, kPolicyDisabled);
  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return checker_->Evaluate(GURL("https://allowed.example.com/path")) ==
           actor::EnterprisePolicyUrlBlockReason::kExplicitlyAllowed;
  }));

  EXPECT_EQ(checker_->Evaluate(GURL("https://unlisted.example.com/path")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that a managed profile cannot act on the web until an admin enables
// `GeminiActOnWebSettings`.
TEST_F(GeminiActuationPolicyCheckerTest,
       ManagedProfileRequiresPolicyEnabledByAdmin) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);

  // Enabling the setting without a policy is not enough.
  pref_service_.SetInteger(prefs::kGeminiActOnWebSettings, kPolicyEnabled);
  EXPECT_FALSE(checker_->CanActOnWeb());

  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));

  EXPECT_TRUE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);
}

// Tests that a managed profile with an unset `GeminiActOnWebSettings` can still
// act on allowlisted URLs.
TEST_F(GeminiActuationPolicyCheckerTest,
       ManagedProfileWithUnsetPolicyAllowsOnlyAllowlistedUrls) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));

  EXPECT_TRUE(checker_->CanActOnWeb());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return checker_->Evaluate(GURL("https://allowed.example.com/path")) ==
           actor::EnterprisePolicyUrlBlockReason::kExplicitlyAllowed;
  }));
  EXPECT_EQ(checker_->Evaluate(GURL("https://unlisted.example.com/path")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that an enterprise account in an unmanaged profile cannot act on the
// web until an admin enables `GeminiActOnWebSettings`.
TEST_F(GeminiActuationPolicyCheckerTest,
       EnterpriseAccountRequiresPolicyEnabledByAdmin) {
  SignIn("foo@example.com", "example.com");

  EXPECT_FALSE(checker_->CanActOnWeb());

  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));

  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that a consumer account can act on the web by default.
TEST_F(GeminiActuationPolicyCheckerTest, ConsumerAccountIsEnabledByDefault) {
  SignIn("foo@gmail.com", signin::constants::kNoHostedDomainFound);

  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that an account whose hosted domain is not known yet is not treated as
// an enterprise account.
TEST_F(GeminiActuationPolicyCheckerTest,
       AccountWithUnknownHostedDomainIsEnabledByDefault) {
  identity_test_env_.MakePrimaryAccountAvailable("foo@example.com",
                                                 signin::ConsentLevel::kSignin);

  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that a managed profile can act on the web with an unset
// `GeminiActOnWebSettings` when the feature parameter enables enterprise users
// by default, while still honoring URL blocklists and explicit admin disabling.
TEST_F(GeminiActuationPolicyCheckerTest,
       ManagedProfileIsEnabledByDefaultWithFeatureParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsEnabledByDefaultForEnterpriseParam, "true"}});
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetList(prefs::kGeminiActOnWebBlockedForURLs,
                        base::ListValue().Append("blocked.example.com"));

  EXPECT_TRUE(checker_->CanActOnWeb());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return checker_->Evaluate(GURL("https://blocked.example.com/path")) ==
           actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
  }));
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);

  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyDisabled));

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that enabling `kActorTools` without `EnabledByDefaultForEnterprise`
// keeps unset `GeminiActOnWebSettings` disabled for managed profiles.
TEST_F(GeminiActuationPolicyCheckerTest,
       ManagedProfileIsDisabledWhenActorToolsEnabledWithoutParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kActorTools);
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that subscribers to `AddCanActOnWebChangedCallback()` are notified on a
// managed profile when an admin sets or clears `GeminiActOnWebSettings` even
// though the effective integer value stays enabled.
TEST_F(GeminiActuationPolicyCheckerTest,
       CanActOnWebChangedCallbackNotifiesOnManagedPrefToggle) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  EXPECT_TRUE(future.Take());

  pref_service_.RemoveManagedPref(prefs::kGeminiActOnWebSettings);
  EXPECT_FALSE(future.Take());
}

// Tests that an enterprise account can act on the web with an unset
// `GeminiActOnWebSettings` when the feature parameter enables enterprise users
// by default.
TEST_F(GeminiActuationPolicyCheckerTest,
       EnterpriseAccountIsEnabledByDefaultWithFeatureParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsEnabledByDefaultForEnterpriseParam, "true"}});
  SignIn("foo@example.com", "example.com");

  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that `GetWeakPtr()` returns a live weak pointer that invalidates on
// destruction.
TEST_F(GeminiActuationPolicyCheckerTest, GetWeakPtrInvalidatesOnDestruction) {
  base::WeakPtr<actor::EnterprisePolicyChecker> weak_checker =
      checker_->GetWeakPtr();
  ASSERT_TRUE(weak_checker);
  EXPECT_TRUE(weak_checker->CanActOnWeb());

  checker_.reset();
  EXPECT_FALSE(weak_checker);
}

}  // namespace
