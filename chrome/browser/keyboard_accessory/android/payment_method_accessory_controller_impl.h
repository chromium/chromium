// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KEYBOARD_ACCESSORY_ANDROID_PAYMENT_METHOD_ACCESSORY_CONTROLLER_IMPL_H_
#define CHROME_BROWSER_KEYBOARD_ACCESSORY_ANDROID_PAYMENT_METHOD_ACCESSORY_CONTROLLER_IMPL_H_

#include <optional>
#include <variant>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/keyboard_accessory/android/payment_method_accessory_controller.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/valuables_data_manager.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/foundations/scoped_autofill_managers_observation.h"
#include "content/public/browser/web_contents_user_data.h"
#include "url/origin.h"

namespace autofill {

class AutofillManager;
class BrowserAutofillManager;

// Use either PaymentMethodAccessoryController::GetOrCreate or
// PaymentMethodAccessoryController::GetIfExisting to obtain instances of this
// class.
class PaymentMethodAccessoryControllerImpl
    : public PaymentMethodAccessoryController,
      public PaymentsDataManager::Observer,
      public ValuablesDataManager::Observer,
      public content::WebContentsUserData<PaymentMethodAccessoryControllerImpl>,
      public AutofillManager::Observer {
 public:
  ~PaymentMethodAccessoryControllerImpl() override;

  // AccessoryController:
  void RegisterFillingSourceObserver(FillingSourceObserver observer) override;
  std::optional<AccessorySheetData> GetSheetData() const override;
  void OnFillingTriggered(FieldGlobalId focused_field_id,
                          const AccessorySheetField& selection) override;
  void OnPasskeySelected(const std::vector<uint8_t>& passkey_id) override;
  void OnOptionSelected(AccessoryAction selected_action) override;
  void OnToggleChanged(AccessoryAction toggled_action, bool enabled) override;

  // PaymentMethodAccessoryController:
  void RefreshSuggestions() override;
  base::WeakPtr<PaymentMethodAccessoryController> AsWeakPtr() override;

  // PaymentsDataManager::Observer:
  void OnPaymentsDataChanged() override;

  static void CreateForWebContentsForTesting(
      content::WebContents* web_contents,
      PaymentsDataManager* payments_data_manager,
      ValuablesDataManager* valuables_data_manager,
      BrowserAutofillManager* af_manager);

 private:
  friend class content::WebContentsUserData<PaymentMethodAccessoryControllerImpl>;

  using CardOrVirtualCard =
      std::variant<const CreditCard*, std::unique_ptr<CreditCard>>;

  // The field that a fetched value is meant for, and the origin that the
  // field's frame showed when the user asked for the value.
  struct FillTarget {
    FieldGlobalId field_id;
    url::Origin origin;
  };

  // Required for construction via |CreateForWebContents|:
  explicit PaymentMethodAccessoryControllerImpl(content::WebContents* contents);

  // Used by CreateForWebContentsForTesting:
  PaymentMethodAccessoryControllerImpl(
      content::WebContents* web_contents,
      PaymentsDataManager* payments_data_manager,
      ValuablesDataManager* valuables_data_manager,
      BrowserAutofillManager* af_manager);

  // Queries the `personal_data_manager_` for regular and virtual credit cards.
  // Virtual cards are (re-)created based on the enrollment status of the cards
  // and only exist temporarily, so in addition to `CreditCard` pointers, the
  // returned array can contain `unique_ptr<CreditCard>`s for virtual cards.
  // Recreation works only because CreditCard::CreateVirtualCard is a constant
  // projection for a card (based only on its GUID and a static suffix).
  std::vector<CardOrVirtualCard> GetAllCreditCards() const;

  // Cards that are already unmasked by the user. These are shown to the user in
  // plaintext and won't require any authentication when filling is triggered.
  std::vector<const CachedServerCardInfo*> GetUnmaskedCreditCards() const;

  // `OnFillingTriggered()` fetches the credit card and calls this function
  // once the `credit_card` is available. If successful, it fills it.
  void OnCreditCardFetched(const FillTarget& target,
                           const CreditCard& credit_card);

  // Applies the given `value` to the field of `target` via
  // `BrowserAutofillManager::FillOrPreviewField()` if its frame is still
  // focused and still shows the origin of `target`.
  void ApplyToField(const FillTarget& target,
                    const std::u16string& value,
                    FillingProduct filling_product,
                    FieldType field_type_used);

  // Routes a single-field fill through `autofill_manager` / `FormFiller`
  // so centralized pre-filling validation (such as secure context checks) runs.
  void FillField(BrowserAutofillManager& autofill_manager,
                 const FieldGlobalId& field_id,
                 const std::u16string& value,
                 FillingProduct filling_product,
                 FieldType field_type_used);

  // Gets promo code offers from personal data manager.
  std::vector<const AutofillOfferData*> GetPromoCodeOffers() const;

  // Gets IBANs from the personal data manager.
  std::vector<Iban> GetIbans() const;

  // Gets Google Wallet loyalty cards from the valuables data manager.
  std::vector<LoyaltyCard> GetLoyaltyCards() const;

  const BrowserAutofillManager* GetAutofillManager() const;
  BrowserAutofillManager* GetAutofillManager();

  content::WebContents& GetWebContents() const;

  // Returns true if the given `selection_id` represents an existing credit
  // card. This method also tries to fetch credit card and fill the form field.
  bool FetchIfCreditCardId(const std::string& selection_id, FillTarget target);

  // Returns true if the given `selection_id` represents an existing IBAN. This
  // method also tries to fetch IBAN and fill the form field.
  bool FetchIfIban(const std::string& selection_id, FillTarget target);

  // ValuablesDataManager::Observer:
  void OnValuablesDataChanged() override;

  // AutofillManager::Observer:
  void OnFillOrPreviewForm(
      AutofillManager&,
      FormGlobalId,
      FieldGlobalId trigger_field_id,
      mojom::ActionPersistence action_persistence,
      const base::flat_set<FieldGlobalId>& filled_field_ids,
      const base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>&,
      const FillingPayload&) override;

  const PaymentsDataManager* paydm() const {
    return paydm_observation_.GetSource();
  }

  const ValuablesDataManager* valuables_data_manager() const {
    return valuables_data_manager_observation_.GetSource();
  }

  raw_ptr<BrowserAutofillManager> af_manager_for_testing_ = nullptr;

  // The browser autofill manager associated with the last form fill.
  base::WeakPtr<BrowserAutofillManager> browser_autofill_manager_;

  // The observer to notify if available suggestions change.
  FillingSourceObserver source_observer_;

  // Observes the `PaymentsDataManager` of the profile to react to updates.
  base::ScopedObservation<PaymentsDataManager, PaymentsDataManager::Observer>
      paydm_observation_{this};

  // Observes the `ValuablesDataManager` of the profile to react to updates.
  base::ScopedObservation<ValuablesDataManager, ValuablesDataManager::Observer>
      valuables_data_manager_observation_{this};

  // The observation for the Autofill managers of the WebContents.
  ScopedAutofillManagersObservation autofill_managers_observation_{this};

  friend class PaymentMethodAccessoryControllerImplTestApi;

  WEB_CONTENTS_USER_DATA_KEY_DECL();

  base::WeakPtrFactory<PaymentMethodAccessoryControllerImpl> weak_ptr_factory_{
      this};
};

}  // namespace autofill

#endif  // CHROME_BROWSER_KEYBOARD_ACCESSORY_ANDROID_PAYMENT_METHOD_ACCESSORY_CONTROLLER_IMPL_H_
