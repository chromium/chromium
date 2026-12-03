// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/permissions/autofill_policy_service.h"

#include <utility>

#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "components/autofill/core/browser/autofill_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace autofill {
namespace {

class AutofillPolicyServiceTest : public testing::Test {
 public:
  AutofillPolicyServiceTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kAutofillEnableAutofillSettingsEnterprisePolicy);
    prefs_.registry()->RegisterListPref(prefs::kAutofillTypesBlocked);
    prefs_.registry()->RegisterBooleanPref(prefs::kAutofillProfileEnabled,
                                           true);
    prefs_.registry()->RegisterBooleanPref(prefs::kAutofillCreditCardEnabled,
                                           true);
    prefs_.registry()->RegisterBooleanPref(
        prefs::kAutofillAiIdentityEntitiesEnabled, true);
    prefs_.registry()->RegisterBooleanPref(
        prefs::kAutofillAiTravelEntitiesEnabled, true);
    prefs_.registry()->RegisterBooleanPref(
        prefs::kAutofillAiShoppingEntitiesEnabled, true);
    prefs_.registry()->RegisterBooleanPref(
        prefs::kAutofillOffersAndLoyaltyCardsEnabled, true);
    service_ = std::make_unique<AutofillPolicyService>(&prefs_);
  }

  void SetPolicy(base::ListValue blocked_list) {
    prefs_.SetList(prefs::kAutofillTypesBlocked, std::move(blocked_list));
  }

  AutofillPolicyService* service() { return service_.get(); }

  bool IsAutofillTypeBlockedByPolicy(
      const GURL& url,
      AutofillClient::AutofillPolicyDataCategory category) {
    bool instance_result =
        service()->IsAutofillTypeBlockedByPolicy(url, category);
    bool static_result =
        AutofillPolicyService::IsAutofillTypeBlockedByPolicyFromPref(
            prefs_, url, category);
    EXPECT_EQ(instance_result, static_result);
    return instance_result;
  }

 protected:
  TestingPrefServiceSimple prefs_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<AutofillPolicyService> service_;
};

// Tests that when no enterprise policy rules are configured in preference, all
// Autofill data categories are permitted across all navigation URLs.
TEST_F(AutofillPolicyServiceTest, EmptyPolicyAllowsAllAutofillCategories) {
  const GURL url("https://www.example.com");
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kContactInfo));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kIdentityDocs));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kTravel));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kShopping));
}

// Tests that categories explicitly configured in the policy rule are blocked
// on matching subdomains, while unlisted categories remain allowed.
TEST_F(AutofillPolicyServiceTest,
       ConfiguredCategoryOnMatchingDomainBlocksAutofill) {
  base::ListValue blocked_list;
  base::DictValue entry;
  entry.Set("url_pattern", "https://[*.]example.com");
  base::ListValue blocked_types;
  blocked_types.Append("contact_info");
  blocked_types.Append("identity_docs");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  SetPolicy(std::move(blocked_list));

  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kIdentityDocs));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kTravel));
}

// Tests that domain block rules strictly scope to matching URL patterns
// and do not affect unrelated navigation URLs.
TEST_F(AutofillPolicyServiceTest, ActiveRuleOnUnrelatedDomainAllowsAutofill) {
  base::ListValue blocked_list;
  base::DictValue entry;
  entry.Set("url_pattern", "https://[*.]example.com");
  base::ListValue blocked_types;
  blocked_types.Append("contact_info");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  SetPolicy(std::move(blocked_list));

  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.google.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
}

// Tests that when the enterprise policy feature flag is disabled, all
// Autofill data categories remain allowed regardless of configured rules.
TEST_F(AutofillPolicyServiceTest, FeatureFlagDisabledAllowsAllAutofill) {
  base::test::ScopedFeatureList disabled_features;
  disabled_features.InitAndDisableFeature(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);

  base::ListValue blocked_list;
  base::DictValue entry;
  entry.Set("url_pattern", "https://[*.]example.com");
  base::ListValue blocked_types;
  blocked_types.Append("contact_info");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  SetPolicy(std::move(blocked_list));

  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
}

// Tests that when a user preference is disabled, IsAutofillTypeBlockedByPolicy
// returns true (blocked) regardless of whether there is an enterprise policy.
TEST_F(AutofillPolicyServiceTest, UserSettingDisabledBlocksAutofill) {
  const GURL url("https://www.example.com");

  // 1. Initially enabled.
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kTravel));

  // 2. Disable user setting.
  prefs_.SetBoolean(prefs::kAutofillAiTravelEntitiesEnabled, false);

  // 3. Getter should now return true (blocked).
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kTravel));

  // Other categories should still be allowed if enabled.
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kContactInfo));
}

// Tests that IsAutofillTypeDisabledByEnterprisePolicy only evaluates
// kAutofillTypesBlocked and is not affected by user settings.
TEST_F(AutofillPolicyServiceTest, IsAutofillTypeDisabledByEnterprisePolicy) {
  EXPECT_FALSE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, GURL(),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));

  // Disabling user setting does not affect enterprise policy check.
  prefs_.SetBoolean(prefs::kAutofillProfileEnabled, false);
  EXPECT_FALSE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, GURL(),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));

  // Setting a specific domain policy matches that domain but not an empty GURL.
  base::ListValue blocked_list;
  base::DictValue entry;
  entry.Set("url_pattern", "https://example.com");
  base::ListValue blocked_types;
  blocked_types.Append("contact_info");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  SetPolicy(std::move(blocked_list));

  EXPECT_FALSE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, GURL(),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
  EXPECT_TRUE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, GURL("https://example.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));

  // Setting wildcard pattern '*' blocks empty GURL as well.
  base::ListValue wildcard_list;
  base::DictValue wildcard_entry;
  wildcard_entry.Set("url_pattern", "*");
  base::ListValue wildcard_types;
  wildcard_types.Append("contact_info");
  wildcard_entry.Set("blocked_types", std::move(wildcard_types));
  wildcard_list.Append(std::move(wildcard_entry));
  SetPolicy(std::move(wildcard_list));

  EXPECT_TRUE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, GURL(),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
  EXPECT_FALSE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, GURL(), AutofillClient::AutofillPolicyDataCategory::kPayments));
}

// Tests that live preference changes pushed by Group Policy dynamically
// update the in-memory blocking cache without restarting the service.
TEST_F(AutofillPolicyServiceTest,
       LivePreferenceChangeUpdatesBlockingCacheDynamically) {
  const GURL url("https://www.example.com");

  // 1. Initial state: policy list is empty, URL should not be blocked.
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kContactInfo));

  // 2. Set policy to block contact_info on example.com.
  base::ListValue blocked_list;
  base::DictValue entry;
  entry.Set("url_pattern", "https://[*.]example.com");
  base::ListValue blocked_types;
  blocked_types.Append("contact_info");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  SetPolicy(std::move(blocked_list));

  // 3. Observer should have updated the cache: URL should now be blocked.
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kContactInfo));

  // 4. Update policy to empty list (revoking policy).
  base::ListValue empty_list;
  SetPolicy(std::move(empty_list));

  // 5. Cache should naturally be cleared: URL should no longer be blocked.
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kContactInfo));
}

// Tests that a rule specifying a global wildcard URL pattern ('*') blocks its
// configured categories across all navigation URLs.
TEST_F(AutofillPolicyServiceTest,
       GlobalWildcardPatternBlocksAutofillAcrossAllDomains) {
  base::ListValue blocked_list;
  base::DictValue entry;
  entry.Set("url_pattern", "*");
  base::ListValue blocked_types;
  blocked_types.Append("payments");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  SetPolicy(std::move(blocked_list));

  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.google.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
}

// Tests that when both global wildcard rules and domain-specific rules target
// the same navigation URL, their blocked categories merge into a union.
TEST_F(AutofillPolicyServiceTest,
       MultipleRulesTargetingSameDomainMergeBlockedCategoriesUnion) {
  base::ListValue blocked_list;

  // Wildcard entry: blocks payments everywhere.
  base::DictValue entry1;
  entry1.Set("url_pattern", "*");
  base::ListValue blocked_types1;
  blocked_types1.Append("payments");
  entry1.Set("blocked_types", std::move(blocked_types1));
  blocked_list.Append(std::move(entry1));

  // Specific entry: blocks contact_info on example.com.
  base::DictValue entry2;
  entry2.Set("url_pattern", "https://[*.]example.com");
  base::ListValue blocked_types2;
  blocked_types2.Append("contact_info");
  entry2.Set("blocked_types", std::move(blocked_types2));
  blocked_list.Append(std::move(entry2));

  SetPolicy(std::move(blocked_list));

  // example.com matches both wildcard '*' and '[*.]example.com' (union).
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));

  // google.com only matches wildcard '*'.
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.google.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.google.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
}

// Tests that policy rules with malformed URL patterns or unknown category
// strings are filtered out silently without invalidating valid co-existing
// rules.
TEST_F(AutofillPolicyServiceTest,
       MalformedUrlPatternRuleIsIgnoredWithoutAffectingValidRules) {
  base::ListValue blocked_list;

  base::DictValue valid_entry;
  valid_entry.Set("url_pattern", "https://[*.]example.com");
  base::ListValue valid_types;
  valid_types.Append("contact_info");
  valid_types.Append("unknown_future_category");
  valid_entry.Set("blocked_types", std::move(valid_types));
  blocked_list.Append(std::move(valid_entry));

  base::DictValue invalid_entry;
  invalid_entry.Set("url_pattern", "invalid-pattern-123");
  base::ListValue invalid_types;
  invalid_types.Append("travel");
  invalid_entry.Set("blocked_types", std::move(invalid_types));
  blocked_list.Append(std::move(invalid_entry));

  base::DictValue malformed_pattern_entry;
  malformed_pattern_entry.Set("url_pattern", "http://[*.]example.com:invalid");
  base::ListValue malformed_pattern_types;
  malformed_pattern_types.Append("payments");
  malformed_pattern_entry.Set("blocked_types",
                              std::move(malformed_pattern_types));
  blocked_list.Append(std::move(malformed_pattern_entry));

  SetPolicy(std::move(blocked_list));

  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kTravel));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
}

// Tests that shopping category is blocked when the policy rule configures it
// for a matching domain. Unrelated domains are unaffected.
TEST_F(AutofillPolicyServiceTest, ShoppingCategoryBlocksAutofill) {
  base::ListValue blocked_list;
  base::DictValue entry;
  entry.Set("url_pattern", "https://[*.]example.com");
  base::ListValue blocked_types;
  blocked_types.Append("shopping");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  SetPolicy(std::move(blocked_list));

  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kShopping));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.google.com"),
      AutofillClient::AutofillPolicyDataCategory::kShopping));
}

// Tests that when the "all" category is configured in a policy rule for a
// specific domain, all Autofill data categories are blocked on that domain.
// Unrelated domains are unaffected.
TEST_F(AutofillPolicyServiceTest, AllCategoryBlocksAllAutofillDataTypes) {
  base::ListValue blocked_list;
  base::DictValue entry;
  entry.Set("url_pattern", "https://[*.]example.com");
  base::ListValue blocked_types;
  blocked_types.Append("all");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  SetPolicy(std::move(blocked_list));

  // LINT.IfChange(AutofillPolicyDataCategory)
  EXPECT_TRUE(service()->IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
  EXPECT_TRUE(service()->IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_TRUE(service()->IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kIdentityDocs));
  EXPECT_TRUE(service()->IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kTravel));
  EXPECT_TRUE(service()->IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kShopping));
  EXPECT_TRUE(service()->IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
  // LINT.ThenChange(//components/autofill/core/browser/foundations/autofill_client.h:AutofillPolicyDataCategory,//components/autofill/core/browser/permissions/autofill_policy_service.cc:AutofillPolicyDataCategory)

  EXPECT_FALSE(service()->IsAutofillTypeBlockedByPolicy(
      GURL("https://www.google.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
}

// Tests that when the "all" category is configured with a global wildcard
// pattern ('*'), all Autofill data categories are blocked across all navigation
// URLs.
TEST_F(AutofillPolicyServiceTest, AllCategoryWithWildcardBlocksAllAutofill) {
  base::ListValue blocked_list;
  base::DictValue entry;
  // Wildcard matches all URLs.
  entry.Set("url_pattern", "*");
  base::ListValue blocked_types;
  blocked_types.Append("all");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  SetPolicy(std::move(blocked_list));

  // Should be blocked on example.com.
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kIdentityDocs));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kTravel));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kShopping));

  // Should be blocked on google.com too because of the wildcard.
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.google.com"),
      AutofillClient::AutofillPolicyDataCategory::kContactInfo));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.google.com"),
      AutofillClient::AutofillPolicyDataCategory::kShopping));
}

// Tests that when AutofillAddressEnabled is disabled by enterprise admin
// policy (managed pref), identity_docs and travel are also blocked by policy,
// while shopping remains unaffected.
TEST_F(AutofillPolicyServiceTest,
       AddressAutofillManagedDisabledBlocksIdentityDocsAndTravel) {
  const GURL url("https://www.example.com");

  // Initially all are allowed.
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kIdentityDocs));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kTravel));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kShopping));

  // User disabling address autofill does NOT block identity docs or travel by
  // enterprise policy.
  prefs_.SetBoolean(prefs::kAutofillProfileEnabled, false);
  EXPECT_FALSE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, url, AutofillClient::AutofillPolicyDataCategory::kIdentityDocs));
  EXPECT_FALSE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, url, AutofillClient::AutofillPolicyDataCategory::kTravel));

  // Enterprise admin disabling address autofill BLOCKS identity docs and
  // travel by policy.
  prefs_.SetManagedPref(prefs::kAutofillProfileEnabled, base::Value(false));

  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kIdentityDocs));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kTravel));
  EXPECT_TRUE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, url, AutofillClient::AutofillPolicyDataCategory::kIdentityDocs));
  EXPECT_TRUE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, url, AutofillClient::AutofillPolicyDataCategory::kTravel));

  // Shopping is not blocked by address policy.
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kShopping));
  EXPECT_FALSE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, url, AutofillClient::AutofillPolicyDataCategory::kShopping));
}

// Tests that the offers and loyalty cards category is blocked when the policy
// rule configures it for a matching domain, without blocking payments.
TEST_F(AutofillPolicyServiceTest, DealsAndRewardsCategoryBlocksAutofill) {
  SetPolicy(base::ListValue().Append(
      base::DictValue()
          .Set("url_pattern", "https://[*.]example.com")
          .Set("blocked_types",
               base::ListValue().Append("deals_and_rewards"))));

  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.google.com"),
      AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
}

// Tests that blocking payments does not block offers and loyalty cards, since
// they are a separate category.
TEST_F(AutofillPolicyServiceTest, PaymentsCategoryDoesNotBlockDealsAndRewards) {
  SetPolicy(base::ListValue().Append(
      base::DictValue()
          .Set("url_pattern", "https://[*.]example.com")
          .Set("blocked_types", base::ListValue().Append("payments"))));

  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kPayments));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      GURL("https://www.example.com"),
      AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
}

// Tests that turning off the offers and loyalty cards pref blocks the category
// everywhere, without blocking payments.
TEST_F(AutofillPolicyServiceTest,
       OffersAndLoyaltyCardsPrefDisabledBlocksCategory) {
  const GURL url("https://www.example.com");
  prefs_.SetBoolean(prefs::kAutofillOffersAndLoyaltyCardsEnabled, false);

  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kPayments));
  // The user's choice is not an enterprise policy.
  EXPECT_FALSE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, url,
      AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
}

// Tests that when AutofillCreditCardEnabled is disabled by enterprise admin
// policy (managed pref), offers and loyalty cards are also blocked by policy.
// The user turning off payment methods autofill does not block them.
TEST_F(AutofillPolicyServiceTest,
       CreditCardAutofillManagedDisabledBlocksOffersAndLoyaltyCards) {
  const GURL url("https://www.example.com");

  // User disabling payment methods autofill does NOT block offers and loyalty
  // cards. They have their own pref.
  prefs_.SetBoolean(prefs::kAutofillCreditCardEnabled, false);
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
  EXPECT_FALSE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, url,
      AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));

  // Enterprise admin disabling payment methods autofill BLOCKS offers and
  // loyalty cards by policy.
  prefs_.SetManagedPref(prefs::kAutofillCreditCardEnabled, base::Value(false));
  EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
  EXPECT_TRUE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
      prefs_, url,
      AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));

  // The legacy policy applies even when the AutofillSettings policy is
  // disabled, in both methods.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kAutofillEnableAutofillSettingsEnterprisePolicy);
    EXPECT_TRUE(IsAutofillTypeBlockedByPolicy(
        url, AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
    EXPECT_TRUE(AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
        prefs_, url,
        AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
  }

  // An enterprise admin enabling payment methods autofill does not block them.
  prefs_.SetManagedPref(prefs::kAutofillCreditCardEnabled, base::Value(true));
  EXPECT_FALSE(IsAutofillTypeBlockedByPolicy(
      url, AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards));
}

TEST(AutofillPolicyServiceCategoryTest,
     GetAutofillPolicyDataCategoriesForType) {
  using enum AutofillClient::AutofillPolicyDataCategory;

  auto categories_for_type = [](FieldType type) {
    return AutofillPolicyService::GetAutofillPolicyDataCategoriesForType(
        AutofillType(type));
  };

  // Payments
  EXPECT_TRUE(categories_for_type(CREDIT_CARD_NUMBER).contains(kPayments));
  EXPECT_TRUE(categories_for_type(CREDIT_CARD_NAME_FULL).contains(kPayments));
  EXPECT_TRUE(categories_for_type(IBAN_VALUE).contains(kPayments));
  EXPECT_TRUE(categories_for_type(CREDIT_CARD_STANDALONE_VERIFICATION_CODE)
                  .contains(kPayments));

  // Autofill AI
  EXPECT_TRUE(categories_for_type(PASSPORT_NUMBER).contains(kIdentityDocs));
  EXPECT_TRUE(
      categories_for_type(DRIVERS_LICENSE_NUMBER).contains(kIdentityDocs));
  EXPECT_TRUE(categories_for_type(VEHICLE_VIN).contains(kTravel));
  EXPECT_TRUE(categories_for_type(FLIGHT_RESERVATION_CONFIRMATION_CODE)
                  .contains(kTravel));
  EXPECT_TRUE(categories_for_type(ORDER_ID).contains(kShopping));
  EXPECT_TRUE(
      categories_for_type(SHIPMENT_TRACKING_NUMBER).contains(kShopping));

  // Contact Info
  // NAME_FIRST is an address type and also an Autofill AI type (passport,
  // travel).
  EXPECT_TRUE(categories_for_type(NAME_FIRST).contains(kContactInfo));
  EXPECT_TRUE(categories_for_type(NAME_FIRST).contains(kIdentityDocs));
  EXPECT_TRUE(categories_for_type(ADDRESS_HOME_LINE1).contains(kContactInfo));
  EXPECT_TRUE(categories_for_type(EMAIL_ADDRESS).contains(kContactInfo));

  // Types that do not match any data category return an empty set.
  EXPECT_TRUE(categories_for_type(UNKNOWN_TYPE).empty());

  // Multi-typed field with predictions in both payments and identity docs.
  DenseSet<AutofillClient::AutofillPolicyDataCategory> multi_categories =
      AutofillPolicyService::GetAutofillPolicyDataCategoriesForType(
          AutofillType({CREDIT_CARD_NUMBER, PASSPORT_NUMBER}));
  EXPECT_TRUE(multi_categories.contains(kPayments));
  EXPECT_TRUE(multi_categories.contains(kIdentityDocs));
}

// Tests that promo code and loyalty fields map to the offers and loyalty cards
// category when the feature is enabled.
TEST(AutofillPolicyServiceCategoryTest,
     GetAutofillPolicyDataCategoriesForType_DealsAndRewards) {
  using enum AutofillClient::AutofillPolicyDataCategory;
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableOffersAndLoyaltyCardsSettings};

  auto categories_for_type = [](FieldType type) {
    return AutofillPolicyService::GetAutofillPolicyDataCategoriesForType(
        AutofillType(type));
  };

  EXPECT_EQ(categories_for_type(MERCHANT_PROMO_CODE),
            DenseSet({kDealsAndRewards}));
  EXPECT_EQ(categories_for_type(LOYALTY_MEMBERSHIP_ID),
            DenseSet({kDealsAndRewards}));
  EXPECT_EQ(categories_for_type(LOYALTY_MEMBERSHIP_PROGRAM),
            DenseSet({kDealsAndRewards}));
  EXPECT_EQ(categories_for_type(LOYALTY_MEMBERSHIP_PROVIDER),
            DenseSet({kDealsAndRewards}));
  // `EMAIL_OR_LOYALTY_MEMBERSHIP_ID` is also an email type.
  EXPECT_EQ(categories_for_type(EMAIL_OR_LOYALTY_MEMBERSHIP_ID),
            DenseSet({kContactInfo, kDealsAndRewards}));
  EXPECT_FALSE(
      categories_for_type(CREDIT_CARD_NUMBER).contains(kDealsAndRewards));
  EXPECT_FALSE(categories_for_type(EMAIL_ADDRESS).contains(kDealsAndRewards));
}

// Tests that promo code and loyalty fields don't map to the offers and loyalty
// cards category when the feature is disabled.
TEST(AutofillPolicyServiceCategoryTest,
     GetAutofillPolicyDataCategoriesForType_DealsAndRewardsDisabled) {
  using enum AutofillClient::AutofillPolicyDataCategory;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableOffersAndLoyaltyCardsSettings);

  auto categories_for_type = [](FieldType type) {
    return AutofillPolicyService::GetAutofillPolicyDataCategoriesForType(
        AutofillType(type));
  };

  EXPECT_TRUE(categories_for_type(MERCHANT_PROMO_CODE).empty());
  EXPECT_TRUE(categories_for_type(LOYALTY_MEMBERSHIP_ID).empty());
  EXPECT_TRUE(categories_for_type(LOYALTY_MEMBERSHIP_PROGRAM).empty());
  EXPECT_TRUE(categories_for_type(LOYALTY_MEMBERSHIP_PROVIDER).empty());
  EXPECT_EQ(categories_for_type(EMAIL_OR_LOYALTY_MEMBERSHIP_ID),
            DenseSet({kContactInfo}));
}

}  // namespace
}  // namespace autofill
