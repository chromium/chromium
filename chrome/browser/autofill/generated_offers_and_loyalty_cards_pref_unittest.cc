// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/generated_offers_and_loyalty_cards_pref.h"

#include "base/test/scoped_feature_list.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/settings_private/generated_pref_test_base.h"
#include "chrome/browser/extensions/api/settings_private/prefs_util_enums.h"
#include "chrome/common/extensions/api/settings_private.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace settings_api = extensions::api::settings_private;
namespace settings_private = extensions::settings_private;

namespace autofill {
namespace {

class GeneratedOffersAndLoyaltyCardsPrefTest : public testing::Test {
 public:
  GeneratedOffersAndLoyaltyCardsPrefTest() {
    prefs::RegisterProfilePrefs(prefs_.registry());
  }

  sync_preferences::TestingPrefServiceSyncable& prefs() { return prefs_; }

  // Blocks offers and loyalty cards for all sites via the AutofillSettings
  // policy.
  void BlockOffersAndLoyaltyCardsForAllSites() {
    prefs().SetManagedPref(
        prefs::kAutofillTypesBlocked,
        base::test::ParseJson(
            R"([{"url_pattern": "*", "blocked_types": ["all"]}])"));
  }

 private:
  sync_preferences::TestingPrefServiceSyncable prefs_;
};

// Tests that the generated pref reflects the backing user pref when offers and
// loyalty cards are not blocked by policy.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest, GetPrefObject_NoPolicy) {
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());

  prefs().SetUserPref(prefs::kAutofillOffersAndLoyaltyCardsEnabled,
                      base::Value(true));
  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_EQ(pref_object.key, kGeneratedOffersAndLoyaltyCardsPref);
  EXPECT_EQ(pref_object.type, settings_api::PrefType::kBoolean);
  EXPECT_TRUE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kNone);

  prefs().SetUserPref(prefs::kAutofillOffersAndLoyaltyCardsEnabled,
                      base::Value(false));
  pref_object = pref.GetPrefObject();
  EXPECT_FALSE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kNone);
}

// Tests that `SetPref()` updates the backing user pref when offers and loyalty
// cards are not blocked by policy.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest, SetPref_NoPolicy) {
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());

  base::Value value_false(false);
  EXPECT_EQ(pref.SetPref(&value_false),
            settings_private::SetPrefResult::SUCCESS);
  EXPECT_FALSE(
      prefs().GetBoolean(prefs::kAutofillOffersAndLoyaltyCardsEnabled));

  base::Value value_true(true);
  EXPECT_EQ(pref.SetPref(&value_true),
            settings_private::SetPrefResult::SUCCESS);
  EXPECT_TRUE(prefs().GetBoolean(prefs::kAutofillOffersAndLoyaltyCardsEnabled));

  base::Value value_int(1);
  EXPECT_EQ(pref.SetPref(&value_int),
            settings_private::SetPrefResult::PREF_TYPE_MISMATCH);
}

// Tests that the user turning off payment methods autofill does not affect the
// generated pref, since offers and loyalty cards have their own pref.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest, UserCreditCardPrefIgnored) {
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  prefs().SetUserPref(prefs::kAutofillCreditCardEnabled, base::Value(false));

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_TRUE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kNone);
}

// Tests that the generated pref is off and enforced if the deprecated
// AutofillCreditCardEnabled policy is disabled, and that writes are rejected.
// The AutofillSettings policy is disabled, so that only the legacy policy
// applies.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest, ManagedCreditCardPrefDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  prefs().SetUserPref(prefs::kAutofillOffersAndLoyaltyCardsEnabled,
                      base::Value(true));
  prefs().SetManagedPref(prefs::kAutofillCreditCardEnabled, base::Value(false));

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_FALSE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kEnforced);
  EXPECT_EQ(pref_object.controlled_by,
            settings_api::ControlledBy::kDevicePolicy);

  base::Value value_false(false);
  EXPECT_EQ(pref.SetPref(&value_false),
            settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
  // The user's pref is left unchanged.
  EXPECT_TRUE(prefs().GetBoolean(prefs::kAutofillOffersAndLoyaltyCardsEnabled));
}

// Tests that the generated pref is not enforced if the
// AutofillCreditCardEnabled policy is enabled.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest, ManagedCreditCardPrefEnabled) {
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  prefs().SetManagedPref(prefs::kAutofillCreditCardEnabled, base::Value(true));

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_TRUE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kNone);
}

// Tests that an extension disabling payment methods autofill does not block
// offers and loyalty cards, matching `AutofillPolicyService`.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest,
       ExtensionControlledCreditCardPrefIgnored) {
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  prefs().SetExtensionPref(prefs::kAutofillCreditCardEnabled,
                           base::Value(false));

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_TRUE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kNone);

  base::Value value_false(false);
  EXPECT_EQ(pref.SetPref(&value_false),
            settings_private::SetPrefResult::SUCCESS);
}

// Tests that the deprecated AutofillCreditCardEnabled policy blocks offers and
// loyalty cards regardless of whether the AutofillSettings policy is enabled.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest,
       ManagedCreditCardPrefDisabled_AutofillSettingsPolicyEnabled) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  prefs().SetManagedPref(prefs::kAutofillCreditCardEnabled, base::Value(false));

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_FALSE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kEnforced);
}

// Tests that the generated pref is off and enforced if the AutofillSettings
// policy blocks offers and loyalty cards for all sites.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest,
       BlockedByAutofillSettingsPolicy) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  BlockOffersAndLoyaltyCardsForAllSites();

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_FALSE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kEnforced);
  EXPECT_EQ(pref_object.controlled_by,
            settings_api::ControlledBy::kDevicePolicy);

  base::Value value_true(true);
  EXPECT_EQ(pref.SetPref(&value_true),
            settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
}

// Tests that the AutofillSettings policy only blocks the generated pref if it
// blocks offers and loyalty cards for all sites, not just for some sites.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest,
       AutofillSettingsPolicyForSomeSitesIgnored) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  prefs().SetManagedPref(
      prefs::kAutofillTypesBlocked,
      base::test::ParseJson(
          R"([{"url_pattern": "https://example.com", "blocked_types": ["all"]}])"));

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_TRUE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kNone);
}

// Tests that the generated pref is off and enforced if the AutofillSettings
// policy blocks the offers and loyalty cards category itself for all sites.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest,
       BlockedByAutofillSettingsPolicyCategory) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  prefs().SetManagedPref(
      prefs::kAutofillTypesBlocked,
      base::test::ParseJson(
          R"([{"url_pattern": "*", "blocked_types": ["deals_and_rewards"]}])"));

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_FALSE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kEnforced);
}

// Tests that the AutofillSettings policy blocking payments does not block the
// generated pref, since offers and loyalty cards are a separate category.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest,
       AutofillSettingsPolicyBlockingPaymentsIgnored) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  prefs().SetManagedPref(
      prefs::kAutofillTypesBlocked,
      base::test::ParseJson(
          R"([{"url_pattern": "*", "blocked_types": ["payments"]}])"));

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_TRUE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kNone);
}

// Tests that the AutofillSettings policy is ignored if it is not enabled.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest,
       AutofillSettingsPolicyIgnoredWhenDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  BlockOffersAndLoyaltyCardsForAllSites();

  settings_api::PrefObject pref_object = pref.GetPrefObject();
  EXPECT_TRUE(pref_object.value->GetBool());
  EXPECT_EQ(pref_object.enforcement, settings_api::Enforcement::kNone);
}

// Tests that observers are notified when any of the source prefs change.
TEST_F(GeneratedOffersAndLoyaltyCardsPrefTest, NotifiesObservers) {
  GeneratedOffersAndLoyaltyCardsPref pref(&prefs());
  settings_private::TestGeneratedPrefObserver test_observer;
  pref.AddObserver(&test_observer);

  prefs().SetUserPref(prefs::kAutofillOffersAndLoyaltyCardsEnabled,
                      base::Value(false));
  EXPECT_EQ(test_observer.GetUpdatedPrefName(),
            kGeneratedOffersAndLoyaltyCardsPref);
  test_observer.Reset();

  prefs().SetManagedPref(prefs::kAutofillCreditCardEnabled, base::Value(false));
  EXPECT_EQ(test_observer.GetUpdatedPrefName(),
            kGeneratedOffersAndLoyaltyCardsPref);
  test_observer.Reset();

  BlockOffersAndLoyaltyCardsForAllSites();
  EXPECT_EQ(test_observer.GetUpdatedPrefName(),
            kGeneratedOffersAndLoyaltyCardsPref);

  pref.RemoveObserver(&test_observer);
}

}  // namespace
}  // namespace autofill
