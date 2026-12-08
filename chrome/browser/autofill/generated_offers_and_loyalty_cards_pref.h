// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AUTOFILL_GENERATED_OFFERS_AND_LOYALTY_CARDS_PREF_H_
#define CHROME_BROWSER_AUTOFILL_GENERATED_OFFERS_AND_LOYALTY_CARDS_PREF_H_

#include "base/memory/raw_ref.h"
#include "chrome/browser/extensions/api/settings_private/generated_pref.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"

namespace base {
class Value;
}  // namespace base

namespace autofill {

inline constexpr char kGeneratedOffersAndLoyaltyCardsPref[] =
    "generated.autofill.offers_and_loyalty_cards_enabled";

// A synthetic preference representing the effective "Fill offers and loyalty
// cards" setting state in Chrome Settings.
//
// Reads and writes the backing user preference
// `prefs::kAutofillOffersAndLoyaltyCardsEnabled`.
//
// When offers and loyalty cards are blocked by enterprise policy, the generated
// preference returns `false` enforced by policy and ignores write requests
// (`PREF_NOT_MODIFIABLE`). They are blocked if:
// - The deprecated AutofillCreditCardEnabled policy is disabled, since offers
//   and loyalty cards used to be controlled by the payments pref.
// - The AutofillSettings policy blocks offers and loyalty cards for all sites.
//
// TODO(crbug.com/546252995): Migrate the other Autofill settings toggles (e.g.
// payments, addresses, identity docs, travel and shopping) to generated prefs,
// and share their enterprise policy evaluation on the C++ side, e.g. using
// `AutofillPolicyService`'s cached patterns instead of parsing the
// AutofillSettings policy for each toggle.
class GeneratedOffersAndLoyaltyCardsPref
    : public extensions::settings_private::GeneratedPref {
 public:
  // `prefs` must not be `nullptr` and must outlive this object.
  explicit GeneratedOffersAndLoyaltyCardsPref(PrefService* prefs);

  GeneratedOffersAndLoyaltyCardsPref(
      const GeneratedOffersAndLoyaltyCardsPref&) = delete;
  GeneratedOffersAndLoyaltyCardsPref& operator=(
      const GeneratedOffersAndLoyaltyCardsPref&) = delete;

  ~GeneratedOffersAndLoyaltyCardsPref() override;

  // GeneratedPref implementation:
  extensions::settings_private::SetPrefResult SetPref(
      const base::Value* value) override;
  extensions::api::settings_private::PrefObject GetPrefObject() const override;

 private:
  // Returns the policy-controlled preference that blocks offers and loyalty
  // cards, or `nullptr` if they are not blocked by enterprise policy.
  const PrefService::Preference* GetBlockingPolicyPref() const;

  void OnSourcePreferencesChanged();

  const raw_ref<PrefService> prefs_;
  PrefChangeRegistrar prefs_registrar_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_AUTOFILL_GENERATED_OFFERS_AND_LOYALTY_CARDS_PREF_H_
