// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/permissions/autofill_policy_service.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "components/autofill/core/browser/autofill_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/prefs/pref_service.h"
#include "url/gurl.h"

namespace autofill {

namespace {

// Offers and loyalty cards used to be controlled by the payments pref. Keep
// them blocked when an admin disables the deprecated AutofillCreditCardEnabled
// policy, so that they are not turned back on for managed users. The one-time
// pref migration intentionally skips policy-managed values, since an admin's
// choice should not be saved as the user's synced pref, so this check is what
// keeps them blocked. Identity docs and travel do the same for
// AutofillAddressEnabled.
bool IsBlockedByLegacyCreditCardPolicy(
    const PrefService& prefs,
    AutofillClient::AutofillPolicyDataCategory category) {
  return category ==
             AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards &&
         prefs.IsManagedPreference(prefs::kAutofillCreditCardEnabled) &&
         !prefs.GetBoolean(prefs::kAutofillCreditCardEnabled);
}

bool IsCategoryGloballyBlocked(
    const PrefService& prefs,
    AutofillClient::AutofillPolicyDataCategory category) {
  // Global / Legacy Policy Layer: Check if the category is disabled globally
  // (either by the user's settings toggles, or by legacy enterprise policies
  // like AutofillAddressEnabled / AutofillCreditCardEnabled). If so, it is
  // blocked for all URLs immediately.
  switch (category) {
    case AutofillClient::AutofillPolicyDataCategory::kContactInfo:
      if (!prefs::IsAutofillProfileEnabled(&prefs)) {
        return true;
      }
      break;
    case AutofillClient::AutofillPolicyDataCategory::kPayments:
      if (!prefs::IsAutofillPaymentMethodsEnabled(&prefs)) {
        return true;
      }
      break;
    case AutofillClient::AutofillPolicyDataCategory::kIdentityDocs:
      // Due to the legacy AutofillAddressEnabled policy, if
      // AutofillAddressEnabled is disabled by an enterprise admin, identity
      // docs are also blocked by policy.
      if (prefs.IsManagedPreference(prefs::kAutofillProfileEnabled) &&
          !prefs.GetBoolean(prefs::kAutofillProfileEnabled)) {
        return true;
      }
      if (!prefs.GetBoolean(prefs::kAutofillAiIdentityEntitiesEnabled)) {
        return true;
      }
      break;
    case AutofillClient::AutofillPolicyDataCategory::kTravel:
      // Due to the legacy AutofillAddressEnabled policy, if
      // AutofillAddressEnabled is disabled by an enterprise admin, travel
      // information is also blocked by policy.
      if (prefs.IsManagedPreference(prefs::kAutofillProfileEnabled) &&
          !prefs.GetBoolean(prefs::kAutofillProfileEnabled)) {
        return true;
      }
      if (!prefs.GetBoolean(prefs::kAutofillAiTravelEntitiesEnabled)) {
        return true;
      }
      break;
    case AutofillClient::AutofillPolicyDataCategory::kShopping:
      if (!prefs.GetBoolean(prefs::kAutofillAiShoppingEntitiesEnabled)) {
        return true;
      }
      break;
    case AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards:
      if (IsBlockedByLegacyCreditCardPolicy(prefs, category)) {
        return true;
      }
      if (!prefs.GetBoolean(prefs::kAutofillOffersAndLoyaltyCardsEnabled)) {
        return true;
      }
      break;
  }
  return false;
}

// LINT.IfChange(AutofillPolicyDataCategory)
constexpr auto kCategoryByName =
    base::MakeFixedFlatMap<std::string_view,
                           AutofillClient::AutofillPolicyDataCategory>({
        {prefs::kAutofillBlockedTypesContactInfoValue,
         AutofillClient::AutofillPolicyDataCategory::kContactInfo},
        {prefs::kAutofillBlockedTypesPaymentsValue,
         AutofillClient::AutofillPolicyDataCategory::kPayments},
        {prefs::kAutofillBlockedTypesIdentityDocsValue,
         AutofillClient::AutofillPolicyDataCategory::kIdentityDocs},
        {prefs::kAutofillBlockedTypesTravelValue,
         AutofillClient::AutofillPolicyDataCategory::kTravel},
        {prefs::kAutofillBlockedTypesShoppingValue,
         AutofillClient::AutofillPolicyDataCategory::kShopping},
        {prefs::kAutofillBlockedTypesDealsAndRewardsValue,
         AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards},
    });
// LINT.ThenChange(//components/autofill/core/browser/foundations/autofill_client.h:AutofillPolicyDataCategory,//components/autofill/core/browser/permissions/autofill_policy_service_unittest.cc:AutofillPolicyDataCategory,//chrome/browser/resources/settings/autofill_page/policy_utils.ts:AutofillPolicyDataCategory)

struct ParsedPolicyEntry {
  ContentSettingsPattern pattern;
  DenseSet<AutofillClient::AutofillPolicyDataCategory> categories;
};

// Parses a base::Value entry from the `kAutofillTypesBlocked` pref into a
// ParsedPolicyEntry. The schema of `entry` is expected to be a dict:
// {
//   "url_pattern": "<content settings pattern string>",
//   "blocked_types": ["contact_info", "payments", ...]
// }
// Returns std::nullopt if the entry doesn't match the schema or is invalid.
std::optional<ParsedPolicyEntry> ParsePolicyEntry(const base::Value& entry) {
  if (!entry.is_dict()) {
    return std::nullopt;
  }

  const base::DictValue& entry_dict = entry.GetDict();
  ASSIGN_OR_RETURN(
      std::string_view pattern_str,
      entry_dict.FindStr(prefs::kAutofillBlockedTypesUrlPatternKey));
  const base::ListValue* blocked_types =
      entry_dict.FindList(prefs::kAutofillBlockedTypesBlockedTypesKey);
  if (!blocked_types) {
    return std::nullopt;
  }

  ContentSettingsPattern pattern =
      ContentSettingsPattern::FromString(pattern_str);
  if (!pattern.IsValid()) {
    return std::nullopt;
  }

  DenseSet<AutofillClient::AutofillPolicyDataCategory> categories;
  for (const base::Value& blocked_type : *blocked_types) {
    if (!blocked_type.is_string()) {
      continue;
    }
    const std::string_view type_str = blocked_type.GetStr();
    if (type_str == prefs::kAutofillBlockedTypesAllValue) {
      categories.insert_all(
          DenseSet<AutofillClient::AutofillPolicyDataCategory>::all());
    } else if (const auto* category =
                   base::FindOrNull(kCategoryByName, type_str)) {
      categories.insert(*category);
    }
  }
  return ParsedPolicyEntry{std::move(pattern), categories};
}

// Evaluates the given `policy_list` (from the `kAutofillTypesBlocked` pref)
// to check whether the given `category` is blocked for the specified `url`.
// If `url` is empty, this checks if the category is blocked globally via a
// wildcard pattern ("*").
bool EvaluatePolicyList(const base::ListValue& policy_list,
                        const GURL& url,
                        AutofillClient::AutofillPolicyDataCategory category) {
  return std::ranges::any_of(policy_list, [&](const base::Value& entry) {
    const std::optional<ParsedPolicyEntry> parsed_entry =
        ParsePolicyEntry(entry);
    if (!parsed_entry) {
      return false;
    }

    const bool matches_url =
        url.is_empty()
            ? (parsed_entry->pattern == ContentSettingsPattern::Wildcard())
            : parsed_entry->pattern.Matches(url);

    return matches_url && parsed_entry->categories.contains(category);
  });
}

// Maps an Autofill AI EntityType to its corresponding policy data category.
constexpr AutofillClient::AutofillPolicyDataCategory
GetAutofillPolicyDataCategoryForEntityType(EntityType entity_type) {
  switch (entity_type.name()) {
    case EntityTypeName::kNationalIdCard:
    case EntityTypeName::kPassport:
    case EntityTypeName::kDriversLicense:
      return AutofillClient::AutofillPolicyDataCategory::kIdentityDocs;
    case EntityTypeName::kVehicle:
    case EntityTypeName::kFlightReservation:
    case EntityTypeName::kRedressNumber:
    case EntityTypeName::kKnownTravelerNumber:
      return AutofillClient::AutofillPolicyDataCategory::kTravel;
    case EntityTypeName::kOrder:
    case EntityTypeName::kShipment:
      return AutofillClient::AutofillPolicyDataCategory::kShopping;
  }
  NOTREACHED();
}

}  // namespace

AutofillPolicyService::AutofillPolicyService(PrefService* prefs)
    : prefs_(CHECK_DEREF(prefs)) {
  if (base::FeatureList::IsEnabled(
          features::kAutofillEnableAutofillSettingsEnterprisePolicy)) {
    autofill_types_blocked_change_registrar_.Init(prefs);
    autofill_types_blocked_change_registrar_.Add(
        prefs::kAutofillTypesBlocked,
        base::BindRepeating(&AutofillPolicyService::OnAutofillPolicyChanged,
                            base::Unretained(this)));
    OnAutofillPolicyChanged();
  }
}

AutofillPolicyService::~AutofillPolicyService() = default;

// static
bool AutofillPolicyService::IsAutofillTypeBlockedByPolicyFromPref(
    const PrefService& prefs,
    const GURL& url,
    AutofillClient::AutofillPolicyDataCategory category) {
  if (IsCategoryGloballyBlocked(prefs, category)) {
    return true;
  }

  return IsAutofillTypeDisabledByEnterprisePolicy(prefs, url, category);
}

// static
bool AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
    const PrefService& prefs,
    const GURL& url,
    AutofillClient::AutofillPolicyDataCategory category) {
  // Unlike the AutofillSettings policy below, the legacy policy applies
  // regardless of `kAutofillEnableAutofillSettingsEnterprisePolicy`, like in
  // `IsCategoryGloballyBlocked()`.
  if (IsBlockedByLegacyCreditCardPolicy(prefs, category)) {
    return true;
  }

  if (!base::FeatureList::IsEnabled(
          features::kAutofillEnableAutofillSettingsEnterprisePolicy)) {
    return false;
  }

  // If the legacy AutofillAddressEnabled policy is disabled by the enterprise
  // admin, identity docs and travel are disabled as well.
  if ((category == AutofillClient::AutofillPolicyDataCategory::kIdentityDocs ||
       category == AutofillClient::AutofillPolicyDataCategory::kTravel) &&
      prefs.IsManagedPreference(prefs::kAutofillProfileEnabled) &&
      !prefs.GetBoolean(prefs::kAutofillProfileEnabled)) {
    return true;
  }

  const base::ListValue& policy_list =
      prefs.GetList(prefs::kAutofillTypesBlocked);
  return EvaluatePolicyList(policy_list, url, category);
}

bool AutofillPolicyService::IsAutofillTypeBlockedByPolicy(
    const GURL& url,
    AutofillClient::AutofillPolicyDataCategory category) const {
  if (IsCategoryGloballyBlocked(*prefs_, category)) {
    return true;
  }

  if (!base::FeatureList::IsEnabled(
          features::kAutofillEnableAutofillSettingsEnterprisePolicy)) {
    return false;
  }

  // Enterprise Policy Layer: Check if there is an active GPO domain blocking
  // rule that matches the navigation URL for the requested data category.
  return std::ranges::any_of(
      blocked_patterns_cache_, [&](const BlockedPatternEntry& entry) {
        return entry.pattern.Matches(url) &&
               entry.blocked_categories.contains(category);
      });
}

// static
DenseSet<AutofillClient::AutofillPolicyDataCategory>
AutofillPolicyService::GetAutofillPolicyDataCategoriesForType(
    const AutofillType& type) {
  DenseSet<AutofillClient::AutofillPolicyDataCategory> categories;

  if (type.GetAddressType() != UNKNOWN_TYPE) {
    categories.insert(AutofillClient::AutofillPolicyDataCategory::kContactInfo);
  }

  if (type.GetCreditCardType() != UNKNOWN_TYPE ||
      type.GetTypes().contains(IBAN_VALUE)) {
    categories.insert(AutofillClient::AutofillPolicyDataCategory::kPayments);
  }

  for (EntityType entity_type : DenseSet<EntityType>::all()) {
    if (type.GetAutofillAiType(entity_type) != UNKNOWN_TYPE) {
      categories.insert(
          GetAutofillPolicyDataCategoryForEntityType(entity_type));
    }
  }

  // `FieldTypeGroup::kLoyaltyCard` covers `LOYALTY_MEMBERSHIP_ID`,
  // `LOYALTY_MEMBERSHIP_PROGRAM` and `LOYALTY_MEMBERSHIP_PROVIDER`.
  // `EMAIL_OR_LOYALTY_MEMBERSHIP_ID` is in `FieldTypeGroup::kEmail`, so it is
  // listed separately.
  if (base::FeatureList::IsEnabled(
          features::kAutofillEnableOffersAndLoyaltyCardsSettings) &&
      (type.GetGroups().contains(FieldTypeGroup::kLoyaltyCard) ||
       type.GetTypes().contains_any(
           {MERCHANT_PROMO_CODE, EMAIL_OR_LOYALTY_MEMBERSHIP_ID}))) {
    categories.insert(
        AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards);
  }

  return categories;
}

// static
AutofillClient::AutofillPolicyDataCategory
AutofillPolicyService::GetOffersAndLoyaltyCardsPolicyDataCategory() {
  return base::FeatureList::IsEnabled(
             features::kAutofillEnableOffersAndLoyaltyCardsSettings)
             ? AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards
             : AutofillClient::AutofillPolicyDataCategory::kPayments;
}

void AutofillPolicyService::OnAutofillPolicyChanged() {
  blocked_patterns_cache_.clear();
  const base::ListValue& blocked_list =
      prefs_->GetList(prefs::kAutofillTypesBlocked);
  for (const base::Value& entry : blocked_list) {
    if (std::optional<ParsedPolicyEntry> parsed_entry =
            ParsePolicyEntry(entry)) {
      blocked_patterns_cache_.push_back(
          {std::move(parsed_entry->pattern), parsed_entry->categories});
    }
  }
}

}  // namespace autofill
