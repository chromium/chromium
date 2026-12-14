// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_policy_checker.h"

#import <memory>
#import <optional>
#import <string>
#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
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
#import "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/signin/public/identity_manager/signin_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

using WorkspacePolicyState = GeminiActuationPolicyChecker::WorkspacePolicyState;

constexpr int kPolicyEnabled = 0;
constexpr int kPolicyDisabled = 1;
constexpr char kAllowlistedHost[] = "allowed.example.com";
constexpr char kAllowlistedUrl[] = "https://allowed.example.com/path";

// Signs in a primary account on `identity_manager` with `email`, optional
// `hosted_domain`, and optional `can_use_model_execution` capability. Assumes
// `identity_manager` is non-null. Cached `AccountTrackerService` info persists
// across `ClearPrimaryAccount()`, so clearing `hosted_domain` or resetting a
// capability to `std::nullopt` requires a fresh email address.
void SetUpPrimaryAccount(
    signin::IdentityManager* identity_manager,
    const std::string& email = "foo@gmail.com",
    const std::string& hosted_domain = signin::constants::kNoHostedDomainFound,
    std::optional<bool> can_use_model_execution = true) {
  CHECK(identity_manager);
  AccountInfo account_info = signin::MakeAccountAvailable(
      identity_manager, signin::AccountAvailabilityOptionsBuilder()
                            .AsPrimary(signin::ConsentLevel::kSignin)
                            .Build(email));
  if (!hosted_domain.empty()) {
    account_info = AccountInfo::Builder(account_info)
                       .SetHostedDomain(hosted_domain)
                       .Build();
  }
  if (can_use_model_execution.has_value()) {
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_model_execution_features(*can_use_model_execution);
  }
  signin::UpdateAccountInfoForAccount(identity_manager, account_info);
}

// Updates `can_use_model_execution_features` on the primary account of
// `identity_manager`. Assumes `identity_manager` is non-null and signed in.
void SetModelExecutionCapability(signin::IdentityManager* identity_manager,
                                 bool enabled) {
  CHECK(identity_manager);
  AccountInfo account_info = identity_manager->FindExtendedAccountInfo(
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin));
  CHECK(!account_info.IsEmpty());
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_model_execution_features(enabled);
  signin::UpdateAccountInfoForAccount(identity_manager, account_info);
}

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
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kIOSBWGPageContentSetting, true);
    pref_service_.registry()->RegisterIntegerPref(
        prefs::kGeminiEnabledByPolicy,
        static_cast<int>(gemini::SettingsPolicy::kAllowed));

    SetUpPrimaryAccount(identity_test_env_.identity_manager());
    checker_ = std::make_unique<GeminiActuationPolicyChecker>(
        &pref_service_, &management_service_,
        identity_test_env_.identity_manager());
  }

  // Signs in a primary account with `email`, `hosted_domain`, and optional
  // `can_use_model_execution` capability. Cached `AccountTrackerService` info
  // persists across `ClearPrimaryAccount()`, so clearing `hosted_domain` or
  // resetting a capability to `std::nullopt` requires a fresh email address.
  void SignIn(const std::string& email,
              const std::string& hosted_domain,
              std::optional<bool> can_use_model_execution = true) {
    identity_test_env_.ClearPrimaryAccount();
    SetUpPrimaryAccount(identity_test_env_.identity_manager(), email,
                        hosted_domain, can_use_model_execution);
  }

  // Enables `GeminiActOnWebSettings` as a managed pref, adds `kAllowlistedHost`
  // to the allowlist, and waits until `checker_` evaluates `kAllowlistedUrl` as
  // `kExplicitlyAllowed`.
  bool EnablePolicyAndWaitForAllowlistedUrl() {
    pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                                 base::Value(kPolicyEnabled));
    pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                          base::ListValue().Append(kAllowlistedHost));

    return base::test::RunUntil([&]() {
      return checker_->Evaluate(GURL(kAllowlistedUrl)) ==
             actor::EnterprisePolicyUrlBlockReason::kExplicitlyAllowed;
    });
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple pref_service_;
  policy::ManagementService management_service_;
  signin::IdentityTestEnvironment identity_test_env_;
  std::unique_ptr<GeminiActuationPolicyChecker> checker_;
};

// Tests that `CanActOnWeb()` returns true by default when the policy is
// enabled.
TEST_F(GeminiActuationPolicyCheckerTest, CanActOnWebDefaultEnabled) {
  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that `CanActOnWeb()` returns false on a managed browser when the
// default policy is disabled and the allowlist is empty.
TEST_F(GeminiActuationPolicyCheckerTest,
       CanActOnWebDisabledWithEmptyAllowlist) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyDisabled));
  EXPECT_FALSE(checker_->CanActOnWeb());
}

// Tests that `CanActOnWeb()` returns true on a managed browser when the default
// policy is disabled but the allowlist is non-empty.
TEST_F(GeminiActuationPolicyCheckerTest,
       CanActOnWebDisabledWithNonEmptyAllowlist) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyDisabled));
  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));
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

// Tests that subscribers to `AddCanActOnWebChangedCallback()` are notified
// when `CanActOnWeb()` flips between true and false on a managed browser.
TEST_F(GeminiActuationPolicyCheckerTest,
       CanActOnWebChangedCallbackNotifiesOnChange) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyDisabled));
  EXPECT_FALSE(future.Take());

  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  EXPECT_TRUE(future.Take());
}

// Tests that subscribers to `AddCanActOnWebChangedCallback()` are not notified
// when a policy update leaves `CanActOnWeb()` and browser management unchanged.
TEST_F(GeminiActuationPolicyCheckerTest,
       CanActOnWebChangedCallbackDeduplicatesUnchangedValue) {
  int call_count = 0;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(base::BindRepeating(
          [](int* count, bool) { ++(*count); }, &call_count));

  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  EXPECT_EQ(0, call_count);
}

// Tests that `Evaluate()` returns `kNotBlocked` by default for an unlisted URL.
TEST_F(GeminiActuationPolicyCheckerTest, EvaluateDefaultNotBlocked) {
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);
}

// Tests that `Evaluate()` respects the URL blocklist and allowlist, and gives
// the allowlist precedence when a URL matches both.
TEST_F(GeminiActuationPolicyCheckerTest, EvaluateBlocklistAndAllowlist) {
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

// Tests that when `GeminiActOnWebSettings` is disabled on a managed browser,
// `Evaluate()` blocks unlisted URLs while still allowing URLs on the allowlist.
TEST_F(GeminiActuationPolicyCheckerTest,
       EvaluateDisableByDefaultAllowsOnlyAllowListedUrls) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyDisabled));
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

// Tests that an enterprise account in a managed browser cannot act on the web
// until an admin enables `GeminiActOnWebSettings`.
TEST_F(GeminiActuationPolicyCheckerTest,
       EnterpriseAccountOnManagedBrowserRequiresPolicyEnabledByAdmin) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  SignIn("foo@example.com", "example.com");

  EXPECT_FALSE(checker_->CanActOnWeb());

  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));

  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that an enterprise account in an unmanaged browser ignores policy prefs
// and the URL allowlist when enterprise accounts are disabled by default.
TEST_F(GeminiActuationPolicyCheckerTest,
       EnterpriseAccountOnUnmanagedBrowserIgnoresPolicyAndAllowlist) {
  SignIn("foo@example.com", "example.com");
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://allowed.example.com/path")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that an enterprise account in an unmanaged browser follows the
// enterprise-default feature parameter without trusting the URL allowlist,
// while still honoring URL blocklists.
TEST_F(GeminiActuationPolicyCheckerTest,
       EnterpriseAccountOnUnmanagedBrowserUsesFeatureParamAndHonorsBlocklist) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsEnabledByDefaultForEnterpriseParam, "true"}});
  SignIn("foo@example.com", "example.com");
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyDisabled));
  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));
  pref_service_.SetList(prefs::kGeminiActOnWebBlockedForURLs,
                        base::ListValue().Append("blocked.example.com"));

  EXPECT_TRUE(checker_->CanActOnWeb());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return checker_->Evaluate(GURL("https://blocked.example.com/path")) ==
           actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
  }));
  EXPECT_EQ(checker_->Evaluate(GURL("https://allowed.example.com/path")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);
  EXPECT_EQ(checker_->Evaluate(GURL("https://other.example.com/path")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);
}

// Tests that a consumer account can act on the web by default.
TEST_F(GeminiActuationPolicyCheckerTest, ConsumerAccountIsEnabledByDefault) {
  SignIn("foo@gmail.com", signin::constants::kNoHostedDomainFound);

  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that an adult account whose hosted domain is not known yet fails open
// (matching desktop) until its hosted domain resolves to an enterprise domain.
TEST_F(GeminiActuationPolicyCheckerTest,
       AccountWithUnknownHostedDomainFailsOpenUntilEnterpriseResolved) {
  SignIn("bar@example.com", /*hosted_domain=*/"",
         /*can_use_model_execution=*/true);

  EXPECT_TRUE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);

  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());
  const AccountInfo account_info =
      identity_test_env_.identity_manager()->FindExtendedAccountInfo(
          identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin));
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(account_info)
          .SetHostedDomain("example.com")
          .Build());

  EXPECT_FALSE(future.Take());
  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that signed-out users are blocked before policy or URL allowlists.
TEST_F(GeminiActuationPolicyCheckerTest,
       SignedOutAccountIsBlockedEvenWithAllowlist) {
  identity_test_env_.ClearPrimaryAccount();
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://allowed.example.com/path")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that accounts with an unknown model-execution capability fail closed
// even when policy is enabled and the URL is allowlisted.
TEST_F(GeminiActuationPolicyCheckerTest,
       UnknownModelExecutionCapabilityIsBlockedEvenWithAllowlist) {
  SignIn("bar@gmail.com", signin::constants::kNoHostedDomainFound,
         /*can_use_model_execution=*/std::nullopt);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://allowed.example.com/path")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that accounts without the adult model-execution capability are blocked
// even when policy is enabled and the URL is allowlisted.
TEST_F(GeminiActuationPolicyCheckerTest,
       MinorModelExecutionCapabilityIsBlockedEvenWithAllowlist) {
  SignIn("foo@gmail.com", signin::constants::kNoHostedDomainFound,
         /*can_use_model_execution=*/false);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://allowed.example.com/path")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that subscribers are notified when `can_use_model_execution_features`
// flips on the primary account.
TEST_F(GeminiActuationPolicyCheckerTest,
       NotifiesWhenModelExecutionCapabilityChanges) {
  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  SetModelExecutionCapability(identity_test_env_.identity_manager(), false);
  EXPECT_FALSE(future.Take());

  SetModelExecutionCapability(identity_test_env_.identity_manager(), true);
  EXPECT_TRUE(future.Take());
}

// Tests that subscribers are notified when the primary account's hosted domain
// updates to an enterprise domain on an unmanaged browser.
TEST_F(GeminiActuationPolicyCheckerTest,
       NotifiesWhenPrimaryAccountHostedDomainBecomesEnterprise) {
  ASSERT_TRUE(checker_->CanActOnWeb());

  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());
  const AccountInfo account_info =
      identity_test_env_.identity_manager()->FindExtendedAccountInfo(
          identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin));
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(account_info)
          .SetHostedDomain("example.com")
          .Build());

  EXPECT_FALSE(future.Take());
}

// Tests that subscribers are notified when the primary account signs out.
TEST_F(GeminiActuationPolicyCheckerTest, NotifiesWhenPrimaryAccountSignsOut) {
  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  identity_test_env_.ClearPrimaryAccount();
  EXPECT_FALSE(future.Take());
}

// Tests that subscribers are notified with true when an eligible account signs
// in from a signed-out state.
TEST_F(GeminiActuationPolicyCheckerTest, NotifiesWhenPrimaryAccountSignsIn) {
  identity_test_env_.ClearPrimaryAccount();
  ASSERT_FALSE(checker_->CanActOnWeb());

  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("bar@gmail.com");
  account_info = AccountInfo::Builder(account_info)
                     .SetHostedDomain(signin::constants::kNoHostedDomainFound)
                     .Build();
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_model_execution_features(true);
  identity_test_env_.UpdateAccountInfoForAccount(account_info);
  ASSERT_FALSE(checker_->CanActOnWeb());

  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  identity_test_env_.SetPrimaryAccount("bar@gmail.com",
                                       signin::ConsentLevel::kSignin);
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Take());
  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that removing extended account info for the primary account notifies
// subscribers with false and fails closed.
TEST_F(GeminiActuationPolicyCheckerTest,
       NotifiesAndFailsClosedWhenPrimaryExtendedAccountInfoRemoved) {
  identity_test_env_.EnableRemovalOfExtendedAccountInfo();
  ASSERT_TRUE(checker_->CanActOnWeb());

  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  identity_test_env_.RemoveRefreshTokenForPrimaryAccount();
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take());
  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that removing extended account info for a secondary account does not
// notify subscribers or alter eligibility.
TEST_F(GeminiActuationPolicyCheckerTest,
       IgnoresExtendedAccountInfoRemovalForSecondaryAccounts) {
  identity_test_env_.EnableRemovalOfExtendedAccountInfo();
  const AccountInfo secondary =
      identity_test_env_.MakeAccountAvailable("bar@example.com");

  int call_count = 0;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(base::BindRepeating(
          [](int* count, bool) { ++(*count); }, &call_count));

  identity_test_env_.RemoveRefreshTokenForAccount(secondary.GetAccountId());

  EXPECT_EQ(0, call_count);
  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that subscribers are notified synchronously when the allowlist pref
// transitions between empty and non-empty while the default policy is disabled
// on a managed browser.
TEST_F(GeminiActuationPolicyCheckerTest,
       NotifiesSynchronouslyWhenAllowlistPrefChanges) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyDisabled));
  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  pref_service_.SetList(prefs::kGeminiActOnWebAllowedForURLs,
                        base::ListValue().Append("allowed.example.com"));
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Take());

  pref_service_.ClearPref(prefs::kGeminiActOnWebAllowedForURLs);
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take());
}

// Tests that extended account info updates for non-primary accounts do not emit
// notifications or alter eligibility.
TEST_F(GeminiActuationPolicyCheckerTest, IgnoresUpdatesForSecondaryAccounts) {
  int call_count = 0;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(base::BindRepeating(
          [](int* count, bool) { ++(*count); }, &call_count));

  const AccountInfo secondary =
      identity_test_env_.MakeAccountAvailable("bar@example.com");
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(secondary).SetHostedDomain("example.com").Build());

  EXPECT_EQ(0, call_count);
  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that the checker notifies and fails closed if `IdentityManager` shuts
// down before the checker is destroyed.
TEST_F(GeminiActuationPolicyCheckerTest, FailsClosedOnIdentityManagerShutdown) {
  auto local_identity_env = std::make_unique<signin::IdentityTestEnvironment>();
  SetUpPrimaryAccount(local_identity_env->identity_manager());
  GeminiActuationPolicyChecker local_checker(
      &pref_service_, &management_service_,
      local_identity_env->identity_manager());
  ASSERT_TRUE(local_checker.CanActOnWeb());

  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      local_checker.AddCanActOnWebChangedCallback(
          future.GetRepeatingCallback());

  local_identity_env.reset();
  EXPECT_FALSE(future.Take());
  EXPECT_FALSE(local_checker.CanActOnWeb());
  EXPECT_EQ(local_checker.Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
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

// Tests that `ForceDisabledForEnterprise` overrides both an explicit admin
// enable policy and `EnabledByDefaultForEnterprise` on a managed browser while
// still honoring explicit URL allowlist entries, matching desktop's
// `forced_disabled` state.
TEST_F(GeminiActuationPolicyCheckerTest,
       ForceDisabledParamOverridesExplicitAdminEnableOnManagedBrowser) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsEnabledByDefaultForEnterpriseParam, "true"},
                    {kActorToolsForceDisabledForEnterpriseParam, "true"}});
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);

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

// Tests that `ForceDisabledForEnterprise` overrides
// `EnabledByDefaultForEnterprise` for an enterprise account on an unmanaged
// browser.
TEST_F(GeminiActuationPolicyCheckerTest,
       ForceDisabledParamOverridesFeatureParamOnUnmanagedEnterpriseAccount) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsEnabledByDefaultForEnterpriseParam, "true"},
                    {kActorToolsForceDisabledForEnterpriseParam, "true"}});
  SignIn("foo@example.com", "example.com");

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that `ForceDisabledForEnterprise` does not affect an unmanaged consumer
// account.
TEST_F(GeminiActuationPolicyCheckerTest,
       ForceDisabledParamDoesNotAffectUnmanagedConsumerAccount) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsForceDisabledForEnterpriseParam, "true"}});

  EXPECT_TRUE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);
}

// Tests that disabling page content sharing in Gemini settings blocks actuation
// even when enterprise policy is enabled and the URL is allowlisted.
TEST_F(GeminiActuationPolicyCheckerTest,
       PageContentSettingDisabledBlocksEvenWithAllowlist) {
  ASSERT_TRUE(EnablePolicyAndWaitForAllowlistedUrl());

  pref_service_.SetBoolean(prefs::kIOSBWGPageContentSetting, false);

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL(kAllowlistedUrl)),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
}

// Tests that subscribers are notified synchronously when the page content
// sharing setting toggles between disabled and enabled.
TEST_F(GeminiActuationPolicyCheckerTest,
       NotifiesWhenPageContentSettingChanges) {
  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  pref_service_.SetBoolean(prefs::kIOSBWGPageContentSetting, false);
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take());
  EXPECT_FALSE(checker_->CanActOnWeb());

  pref_service_.SetBoolean(prefs::kIOSBWGPageContentSetting, true);
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Take());
  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that re-enabling page content sharing does not enable actuation or
// emit a notification while enterprise policy disables actuation on a managed
// browser.
TEST_F(GeminiActuationPolicyCheckerTest,
       ReenablingPageContentSettingRespectsDisabledEnterprisePolicy) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyDisabled));
  pref_service_.SetBoolean(prefs::kIOSBWGPageContentSetting, false);
  ASSERT_FALSE(checker_->CanActOnWeb());

  int call_count = 0;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(base::BindRepeating(
          [](int* count, bool) { ++(*count); }, &call_count));

  pref_service_.SetBoolean(prefs::kIOSBWGPageContentSetting, true);

  EXPECT_EQ(0, call_count);
  EXPECT_FALSE(checker_->CanActOnWeb());
}

// Tests that a restricted Gemini Workspace policy blocks actuation even with an
// allowlist and notifies subscribers on change.
TEST_F(GeminiActuationPolicyCheckerTest,
       WorkspacePolicyRestrictedBlocksEvenWithAllowlist) {
  ASSERT_TRUE(EnablePolicyAndWaitForAllowlistedUrl());
  ASSERT_TRUE(checker_->CanActOnWeb());

  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  checker_->SetWorkspacePolicyState(WorkspacePolicyState::kDisabled);
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take());
  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL(kAllowlistedUrl)),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);

  checker_->SetWorkspacePolicyState(WorkspacePolicyState::kAllowed);
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Take());
  EXPECT_TRUE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL(kAllowlistedUrl)),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyAllowed);
}

// Tests that an enterprise account fails open while the Gemini Workspace policy
// check has not resolved yet (matching desktop), then blocks and notifies when
// disabled.
TEST_F(GeminiActuationPolicyCheckerTest,
       WorkspacePolicyAllowsEnterpriseAccountUntilDisabled) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyEnabled));
  SignIn("foo@example.com", "example.com");

  EXPECT_TRUE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);

  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  checker_->SetWorkspacePolicyState(WorkspacePolicyState::kDisabled);
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take());
  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);

  checker_->SetWorkspacePolicyState(WorkspacePolicyState::kAllowed);
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Take());
  EXPECT_TRUE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);
}

// Tests that `SetWorkspacePolicyState()` does not notify subscribers when the
// state is unchanged.
TEST_F(GeminiActuationPolicyCheckerTest,
       WorkspacePolicyStateDeduplicatesUnchangedEligibility) {
  ASSERT_TRUE(checker_->CanActOnWeb());
  int call_count = 0;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(base::BindRepeating(
          [](int* count, bool) { ++(*count); }, &call_count));

  checker_->SetWorkspacePolicyState(WorkspacePolicyState::kAllowed);
  EXPECT_EQ(0, call_count);
  EXPECT_TRUE(checker_->CanActOnWeb());

  checker_->SetWorkspacePolicyState(WorkspacePolicyState::kDisabled);
  checker_->SetWorkspacePolicyState(WorkspacePolicyState::kDisabled);
  EXPECT_EQ(1, call_count);
  EXPECT_FALSE(checker_->CanActOnWeb());
}

// Tests that disabling Gemini by enterprise policy (`kGeminiEnabledByPolicy`,
// populated from `GeminiSettings` / `GenAiDefaultSettings`) blocks actuation
// even when the URL is allowlisted, and re-allowing restores actuation.
TEST_F(GeminiActuationPolicyCheckerTest,
       GeminiPolicyDisabledBlocksEvenWithAllowlist) {
  ASSERT_TRUE(EnablePolicyAndWaitForAllowlistedUrl());

  pref_service_.SetInteger(
      prefs::kGeminiEnabledByPolicy,
      static_cast<int>(gemini::SettingsPolicy::kNotAllowed));

  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL(kAllowlistedUrl)),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);

  pref_service_.SetInteger(prefs::kGeminiEnabledByPolicy,
                           static_cast<int>(gemini::SettingsPolicy::kAllowed));

  EXPECT_TRUE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL(kAllowlistedUrl)),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyAllowed);
}

// Tests that subscribers are notified synchronously when
// `prefs::kGeminiEnabledByPolicy` toggles between disallowed and allowed.
TEST_F(GeminiActuationPolicyCheckerTest, NotifiesWhenGeminiPolicyChanges) {
  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  pref_service_.SetInteger(
      prefs::kGeminiEnabledByPolicy,
      static_cast<int>(gemini::SettingsPolicy::kNotAllowed));
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take());
  EXPECT_FALSE(checker_->CanActOnWeb());

  pref_service_.SetInteger(prefs::kGeminiEnabledByPolicy,
                           static_cast<int>(gemini::SettingsPolicy::kAllowed));
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Take());
  EXPECT_TRUE(checker_->CanActOnWeb());
}

// Tests that an unmanaged browser with a consumer account ignores
// `GeminiActOnWebSettings` disabled (matching desktop), while still honoring
// explicit URL blocklists.
TEST_F(GeminiActuationPolicyCheckerTest,
       UnmanagedBrowserIgnoresActOnWebDisabledPolicy) {
  pref_service_.SetManagedPref(prefs::kGeminiActOnWebSettings,
                               base::Value(kPolicyDisabled));
  pref_service_.SetList(prefs::kGeminiActOnWebBlockedForURLs,
                        base::ListValue().Append("blocked.example.com"));

  EXPECT_TRUE(checker_->CanActOnWeb());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return checker_->Evaluate(GURL("https://blocked.example.com/path")) ==
           actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
  }));
  EXPECT_EQ(checker_->Evaluate(GURL("https://example.com/page")),
            actor::EnterprisePolicyUrlBlockReason::kNotBlocked);
}

// Tests that a FlexOrg account (no hosted domain, but
// `is_subject_to_enterprise_features` true) is treated as an enterprise account
// on an unmanaged browser and notifies subscribers when the capability updates.
TEST_F(GeminiActuationPolicyCheckerTest,
       FlexOrgAccountIsTreatedAsEnterpriseAccount) {
  ASSERT_TRUE(EnablePolicyAndWaitForAllowlistedUrl());
  ASSERT_TRUE(checker_->CanActOnWeb());

  base::test::TestFuture<bool> future;
  base::CallbackListSubscription subscription =
      checker_->AddCanActOnWebChangedCallback(future.GetRepeatingCallback());

  AccountInfo account_info =
      identity_test_env_.identity_manager()->FindExtendedAccountInfo(
          identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin));
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_is_subject_to_enterprise_features(true);
  identity_test_env_.UpdateAccountInfoForAccount(account_info);

  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take());
  EXPECT_FALSE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL(kAllowlistedUrl)),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);

  // On a managed browser with admin-enabled `GeminiActOnWebSettings`, a FlexOrg
  // account can act on the web.
  policy::ScopedManagementServiceOverrideForTesting management_override(
      &management_service_, policy::EnterpriseManagementAuthority::CLOUD);
  EXPECT_TRUE(checker_->CanActOnWeb());
  EXPECT_EQ(checker_->Evaluate(GURL(kAllowlistedUrl)),
            actor::EnterprisePolicyUrlBlockReason::kExplicitlyAllowed);
}

}  // namespace
