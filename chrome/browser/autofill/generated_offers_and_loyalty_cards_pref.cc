// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/generated_offers_and_loyalty_cards_pref.h"

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/settings_private/prefs_util_enums.h"
#include "chrome/common/extensions/api/settings_private.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/permissions/autofill_policy_service.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/prefs/pref_service.h"
#include "url/gurl.h"

namespace settings_api = extensions::api::settings_private;

namespace autofill {

GeneratedOffersAndLoyaltyCardsPref::GeneratedOffersAndLoyaltyCardsPref(
    PrefService* prefs)
    : prefs_(CHECK_DEREF(prefs)) {
  prefs_registrar_.Init(&prefs_.get());
  for (const char* pref :
       {prefs::kAutofillOffersAndLoyaltyCardsEnabled,
        prefs::kAutofillCreditCardEnabled, prefs::kAutofillTypesBlocked}) {
    prefs_registrar_.Add(
        pref,
        base::BindRepeating(
            &GeneratedOffersAndLoyaltyCardsPref::OnSourcePreferencesChanged,
            base::Unretained(this)));
  }
}

GeneratedOffersAndLoyaltyCardsPref::~GeneratedOffersAndLoyaltyCardsPref() =
    default;

extensions::settings_private::SetPrefResult
GeneratedOffersAndLoyaltyCardsPref::SetPref(const base::Value* value) {
  if (!value || !value->is_bool()) {
    return extensions::settings_private::SetPrefResult::PREF_TYPE_MISMATCH;
  }

  if (GetBlockingPolicyPref()) {
    return extensions::settings_private::SetPrefResult::PREF_NOT_MODIFIABLE;
  }

  if (!CHECK_DEREF(
           prefs_->FindPreference(prefs::kAutofillOffersAndLoyaltyCardsEnabled))
           .IsUserModifiable()) {
    return extensions::settings_private::SetPrefResult::PREF_NOT_MODIFIABLE;
  }

  prefs_->SetBoolean(prefs::kAutofillOffersAndLoyaltyCardsEnabled,
                     value->GetBool());
  return extensions::settings_private::SetPrefResult::SUCCESS;
}

settings_api::PrefObject GeneratedOffersAndLoyaltyCardsPref::GetPrefObject()
    const {
  settings_api::PrefObject pref_object;
  pref_object.key = kGeneratedOffersAndLoyaltyCardsPref;
  pref_object.type = settings_api::PrefType::kBoolean;

  if (const PrefService::Preference* const policy_pref =
          GetBlockingPolicyPref()) {
    pref_object.value = base::Value(false);
    pref_object.enforcement = settings_api::Enforcement::kEnforced;
    if (!policy_pref->IsUserModifiable()) {
      ApplyControlledByFromPref(&pref_object, policy_pref);
    } else {
      pref_object.controlled_by = settings_api::ControlledBy::kUserPolicy;
    }
    return pref_object;
  }

  const PrefService::Preference& backing_pref = CHECK_DEREF(
      prefs_->FindPreference(prefs::kAutofillOffersAndLoyaltyCardsEnabled));
  pref_object.value = base::Value(backing_pref.GetValue()->GetBool());
  if (!backing_pref.IsUserModifiable()) {
    pref_object.enforcement = settings_api::Enforcement::kEnforced;
    ApplyControlledByFromPref(&pref_object, &backing_pref);
  }
  return pref_object;
}

const PrefService::Preference*
GeneratedOffersAndLoyaltyCardsPref::GetBlockingPolicyPref() const {
  const PrefService& prefs = *prefs_;

  // Offers and loyalty cards used to be controlled by the payments pref, so
  // they stay blocked when an admin disables the deprecated
  // AutofillCreditCardEnabled policy, regardless of whether the
  // AutofillSettings policy is enabled. Unlike enterprise policies, extensions
  // that disable payment methods autofill do not block offers and loyalty
  // cards. This is checked here rather than through `AutofillPolicyService`
  // so that the credit card pref is returned as the blocking pref.
  const PrefService::Preference& credit_card_pref =
      CHECK_DEREF(prefs.FindPreference(prefs::kAutofillCreditCardEnabled));
  if (credit_card_pref.IsManaged() && !credit_card_pref.GetValue()->GetBool()) {
    return &credit_card_pref;
  }

  // An empty URL checks whether the AutofillSettings policy blocks offers and
  // loyalty cards for all sites.
  if (AutofillPolicyService::IsAutofillTypeDisabledByEnterprisePolicy(
          prefs, GURL(),
          AutofillClient::AutofillPolicyDataCategory::kDealsAndRewards)) {
    return &CHECK_DEREF(prefs.FindPreference(prefs::kAutofillTypesBlocked));
  }

  return nullptr;
}

void GeneratedOffersAndLoyaltyCardsPref::OnSourcePreferencesChanged() {
  NotifyObservers(kGeneratedOffersAndLoyaltyCardsPref);
}

}  // namespace autofill
