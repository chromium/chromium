// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/payments_churned_users_manager.h"

#include <algorithm>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/scoped_autofill_managers_observation.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_churned_users_metrics.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/strike_database/strike_database.h"

namespace autofill::payments {

namespace {

// Returns true if `driver` belongs to an outermost main frame (not a fenced
// frame or other embedded frame tree) of the active page (not prerendered or
// in the back/forward cache).
bool IsPrimaryMainFrame(const AutofillDriver& driver) {
  return driver.IsMain() && !driver.IsEmbedded() && driver.IsActive();
}

}  // namespace

PaymentsChurnedUsersManager::PaymentsChurnedUsersManager(
    AutofillClient* autofill_client)
    : client_(CHECK_DEREF(autofill_client)) {
  autofill_managers_observation_.Observe(
      autofill_client, ScopedAutofillManagersObservation::InitializationPolicy::
                           kObservePreexistingManagers);
  if (autofill_client->GetStrikeDatabase()) {
    strike_database_ = std::make_unique<PaymentsChurnedUsersStrikeDatabase>(
        autofill_client->GetStrikeDatabase());
  }
}

PaymentsChurnedUsersManager::~PaymentsChurnedUsersManager() = default;

void PaymentsChurnedUsersManager::OnFieldTypesDetermined(
    AutofillManager& manager,
    FormGlobalId form,
    AutofillManager::Observer::FieldTypeSource source) {
  if (!IsPrimaryMainFrame(manager.driver())) {
    return;
  }

  if (client_->IsOffTheRecord()) {
    autofill_metrics::LogPaymentsChurnedUsersUiShowResult(
        autofill_metrics::PaymentsChurnedUsersUiShowResult::kOffTheRecord);
    return;
  }

  const FormStructure* form_structure = manager.FindCachedFormById(form);
  if (!form_structure) {
    autofill_metrics::LogPaymentsChurnedUsersUiShowResult(
        autofill_metrics::PaymentsChurnedUsersUiShowResult::kNoCachedForm);
    return;
  }

  if (strike_database_ && strike_database_->ShouldBlockFeature() &&
      !base::FeatureList::IsEnabled(
          features::kAutofillIgnorePaymentsChurnedUsersStrikesForTesting)) {
    autofill_metrics::LogPaymentsChurnedUsersUiShowResult(
        autofill_metrics::PaymentsChurnedUsersUiShowResult::
            kStrikeDatabaseBlocked);
    return;
  }

  bool is_visible_credit_card_form =
      std::ranges::any_of(form_structure->fields(), [](const auto& field) {
        return field->Type().GetGroups().contains(
                   FieldTypeGroup::kCreditCard) &&
               field->is_visible();
      });

  if (!is_visible_credit_card_form) {
    autofill_metrics::LogPaymentsChurnedUsersUiShowResult(
        autofill_metrics::PaymentsChurnedUsersUiShowResult::
            kNoVisibleCreditCardForm);
    return;
  }

  PrefService* prefs = client_->GetPrefs();
  if (!prefs) {
    return;
  }

  const PrefService::Preference* pref =
      prefs->FindPreference(prefs::kAutofillCreditCardEnabled);
  if (pref) {
    // If autofill is already turned on, there is no need to display the churned
    // users UI.
    if (pref->GetValue()->GetBool()) {
      autofill_metrics::LogPaymentsChurnedUsersUiShowResult(
          autofill_metrics::PaymentsChurnedUsersUiShowResult::
              kPrefAlreadyTurnedOn);
      return;
    }

    // If autofill was not turned off by the user, there is no need to display
    // the churned users UI.
    if (!pref->IsUserControlled()) {
      autofill_metrics::LogPaymentsChurnedUsersUiShowResult(
          autofill_metrics::PaymentsChurnedUsersUiShowResult::
              kPrefNotUserControlled);
      return;
    }

    if (base::FeatureList::IsEnabled(
            features::kAutofillEnableResurrectingPaymentsUsers)) {
      AccountInfo account_info = GetAccountInfo();
      if (account_info.IsEmpty()) {
        autofill_metrics::LogPaymentsChurnedUsersUiShowResult(
            autofill_metrics::PaymentsChurnedUsersUiShowResult::
                kNoAccountInfoPresent);
        return;
      }

      if (payments::PaymentsAutofillClient* payments_client =
              client_->GetPaymentsAutofillClient()) {
        payments_client->ShowPaymentsChurnedUsersUI(
            std::move(account_info),
            base::BindOnce(&PaymentsChurnedUsersManager::OnUiClosed,
                           weak_factory_.GetWeakPtr()));
      }
    }
  }
}

void PaymentsChurnedUsersManager::OnUiClosed(
    PaymentsUiClosedReason closed_reason) {
  if (closed_reason == PaymentsUiClosedReason::kAccepted) {
    if (PrefService* prefs = client_->GetPrefs()) {
      prefs->SetBoolean(prefs::kAutofillCreditCardEnabled, true);
    }
  }
  if (!strike_database_) {
    return;
  }
  switch (closed_reason) {
    case PaymentsUiClosedReason::kAccepted:
    case PaymentsUiClosedReason::kCancelled:
      strike_database_->AddStrikes(strike_database_->GetMaxStrikesLimit());
      break;
    case PaymentsUiClosedReason::kNotInteracted:
    case PaymentsUiClosedReason::kClosed:
    case PaymentsUiClosedReason::kLostFocus:
      strike_database_->AddStrike();
      break;
    case PaymentsUiClosedReason::kUnknown:
      // kUnknown results in 0 strikes.
      break;
  }
}

AccountInfo PaymentsChurnedUsersManager::GetAccountInfo() const {
  signin::IdentityManager* identity_manager = client_->GetIdentityManager();
  if (!identity_manager) {
    return AccountInfo();
  }

  payments::PaymentsAutofillClient* payments_client =
      client_->GetPaymentsAutofillClient();
  if (!payments_client) {
    return AccountInfo();
  }

  return identity_manager->FindExtendedAccountInfo(
      payments_client->GetPaymentsDataManager()
          .GetAccountInfoForPaymentsServer());
}

}  // namespace autofill::payments
