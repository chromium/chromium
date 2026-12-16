// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_PAYMENTS_BNPL_MANAGER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_PAYMENTS_BNPL_MANAGER_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "build/buildflag.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/payments/amount_extraction_manager.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_window_manager.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/autofill/core/common/aliases.h"
#include "url/gurl.h"

namespace autofill::payments {

using UpdateSuggestionsCallback =
    base::RepeatingCallback<void(std::vector<Suggestion>,
                                 AutofillSuggestionTriggerSource)>;

struct BnplFetchVcnResponseDetails;
struct BnplFetchUrlResponseDetails;

// Owned by BrowserAutofillManager. There is one instance of this class per
// frame. This class manages the flow for BNPL to complete a payment
// transaction.
class BnplManager : public AutofillManager::Observer {
 public:
  using OnBnplVcnFetchedCallback = base::OnceCallback<void(const CreditCard&)>;

  explicit BnplManager(BrowserAutofillManager* browser_autofill_manager);
  BnplManager(const BnplManager& other) = delete;
  BnplManager& operator=(const BnplManager& other) = delete;
  ~BnplManager() override;

  // Returns if `issuer_id` is a supported BNPL issuer.
  static bool IsBnplIssuerSupported(std::string_view issuer_id);

  // Initializes the BNPL flow, which includes UI shown to the user to select an
  // issuer, a possible ToS dialog, and redirecting to the selected issuer's
  // website before filling the form, if the flow succeeds.
  // `final_checkout_amount` is the checkout amount extracted from the page (in
  // micros). It is present if amount extraction completed successfully before
  // the user accepted the BNPL suggestion, and is empty if the user decided to
  // use BNPL before amount extraction finished running.
  // `on_bnpl_vcn_fetched_callback` is the callback that should be run if the
  // flow is completed successfully, to fill the form with the VCN that will
  // facilitate the BNPL transaction.
  virtual void OnUserDecisionToUseBnpl(
      std::optional<int64_t> final_checkout_amount,
      OnBnplVcnFetchedCallback on_bnpl_vcn_fetched_callback);

  // Runs after the user accepts a BNPL issuer. It will initiate AI amount
  // extraction if checkout amount is missing, or redirect to plan selection or
  // terms of services depending on the issuer if checkout amount has already
  // been extracted.
  virtual void OnIssuerAccepted(BnplIssuer issuer);

  // Notifies the BNPL manager that suggestion generation has been requested
  // with the given `trigger_source`. This must be called before
  // `OnCreditCardSuggestionsShown()` and `OnAmountExtractionReturned()`, so
  // that the manager can update suggestions for buy-now-pay-later.
  virtual void NotifyOfSuggestionGeneration(
      const AutofillSuggestionTriggerSource trigger_source);

  // Runs after credit card suggestions are shown and collects the current
  // shown suggestions and a callback for updating the suggestions. This must
  // be called after `NotifyOfSuggestionGeneration()`, so that the manager can
  // update suggestions for buy-now-pay-later.
  // TODO(crbug.com/477689220): Refactor to reuse and override
  // `AutofillManager::Observer::OnSuggestionsShown` instead.
  virtual void OnCreditCardSuggestionsShown(
      base::span<const Suggestion> suggestions,
      UpdateSuggestionsCallback update_suggestions_callback);

  // Runs after the user selects the Pay Now tab during the BNPL flow. It will
  // cancel all pending server requests and reset partial BNPL flow cache,
  // depending on the current flow status.
  // If the checkout amount is retrieved, it will update the current suggestion
  // list with the BNPL suggestions.
  virtual void OnUserDecisionToUseSavedCards();

  // Runs after amount extraction completion and collects the amount extraction
  // result. This must be called after `NotifyOfSuggestionGeneration()`, so
  // that the manager can update suggestions for buy-now-pay-later.
  virtual void OnAmountExtractionReturned(
      const std::optional<int64_t>& extracted_amount,
      bool timeout_reached);

  // Runs after amount extraction is complete from the server-side AI.
  virtual void OnAmountExtractionReturnedFromAi(
      const AiAmountExtractionResult::ResultType result);

  // Returns true if the issuer for the ongoing flow contains the required
  // action `PaymentInstrument::ActionRequired::kAcceptTos`.
  bool AcceptTosActionRequired() const;

  // Returns the cached suggestions. This will return an empty vector if there
  // are no cached suggestions present.
  const std::vector<Suggestion>& GetCachedSuggestions() const;

  // Returns suggestions for the Pay Later tab. This may be cached suggestions
  // or newly generated suggestions depending on if `cached_suggestions_` is
  // empty. This will also store `is_card_number_field_empty` for later use, and
  // cancel any ongoing requests if its false.
  std::vector<Suggestion> GetBnplSuggestions(bool is_card_number_field_empty);

  // Sets whether the card number field is empty.
  void SetIsCardNumberFieldEmpty(bool is_empty) {
    is_card_number_field_empty_ = is_empty;
  }

  // Cancels in-progress requests to `PaymentsNetworkInterface` and invalidates
  // `BnplManager` weak pointers from the factory.
  virtual void CancelOngoingRequests();

  base::WeakPtr<BnplManager> GetWeakPtr() { return weak_factory_.GetWeakPtr(); }

  // AutofillManager::Observer:
  void OnSuggestionsHidden(AutofillManager& manager,
                           SuggestionHidingReason reason) override;

 private:
  friend class BnplManagerTestApi;
  friend class BnplManagerTest;

  using SuggestionsShownResponse =
      std::tuple<std::vector<Suggestion>, UpdateSuggestionsCallback>;

  // A collection of information that represents the state of an ongoing BNPL
  // flow.
  struct OngoingFlowState {
    OngoingFlowState();
    OngoingFlowState(const OngoingFlowState&) = delete;
    OngoingFlowState& operator=(const OngoingFlowState&) = delete;
    ~OngoingFlowState();

    // True if the ToS UI was shown, and false otherwise.
    // Used to determine which UI to close during the BNPL flow.
    bool tos_ui_was_shown = false;

    // Billing customer number for the user's Google Payments account.
    int64_t billing_customer_number = 0;

    // The user's current app locale.
    base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");

    // Risk data contains the fingerprint data for the user and the device.
    std::string risk_data;

    // Context token shared between client and Payments server.
    std::string context_token;

    // URL that the the partner redirected the user to after finishing the BNPL
    // flow on the partner website.
    GURL redirect_url;

    // The BNPL partner the user is trying to retrieve the VCN from. Set when
    // the user selects an issuer in the issuer selection dialog. If it is an
    // unlinked issuer, and the user links it, `issuer` will still be the
    // unlinked version throughout the flow. The instrument ID returned from the
    // Payments server during the linking will be what is used to retrieve the
    // VCN, and then afterwards the linked version will be synced down to Chrome
    // for future flows.
    std::optional<BnplIssuer> issuer;

    // The final checkout amount on the page (in micros), used for the ongoing
    // BNPL flow. It is present if amount extraction has been completed
    // successfully, and is empty if amount extraction has not finished running.
    std::optional<int64_t> final_checkout_amount;

    // The callback that will fill the fetched BNPL VCN into the form.
    OnBnplVcnFetchedCallback on_bnpl_vcn_fetched_callback;

    // Ordered list of BNPL issuers to enforce stable sorting across flow UI
    // updates.
    std::vector<BnplIssuer> enforced_issuer_order;
  };

  // Returns true if the user has seen the amount extraction AI terms.
  bool HasSeenAmountExtractionAiTerms() const;

  // This function makes the appropriate call to the payments server to fetch
  // the VCN details for the BNPL issuer selected in the BNPL manager. `url` is
  // the last URL navigated to inside of the pop-up, and will contain
  // information that the issuer needs to fetch the virtual card details for the
  // flow.
  void FetchVcnDetails(GURL url);

  // The callback after the FetchVcnDetails call returns from the server. The
  // callback contains the result of the call as well as the VCN details.
  void OnVcnDetailsFetched(PaymentsAutofillClient::PaymentsRpcResult result,
                           const BnplFetchVcnResponseDetails& response_details);

  // Cancels in-progress requests to `PaymentsNetworkInterface` and resets the
  // BNPL flow state. Also invalidates `BnplManager` weak pointers from the
  // factory.
  void Reset();

  // Checks if a BNPL issuer was accepted and if the checkout amount is within
  // the issuer's range.
  bool IssuerAcceptedAndCheckoutAmountWithinRange();

  // Runs after the user accepts a BNPL issuer and the checkout amount is
  // already received, and will redirect to plan selection or terms of services
  // depending on the issuer.
  void OnIssuerAcceptedAndCheckoutAmountAvailable();

  // This function makes the appropriate server call to retrieve the ToS legal
  // message for the issuer.
  void GetLegalMessageFromServer();

  // This function makes the appropriate call to the payments server to get info
  // from the server for creating an instrument for the selected issuer.
  void GetDetailsForCreateBnplPaymentInstrument();

  // This function makes the appropriate call to the payments server to get info
  // from the server for updating an instrument for the selected issuer.
  void GetDetailsForUpdateBnplPaymentInstrument();

  // The callback after the legal message for the ToS flow is received from a
  // server call. The callback contains the result of the call, `legal_message`
  // to be displayed to users, and `context_token` for providing information
  // from this request that is needed by future server calls after ToS
  // flow completion.
  void OnDidGetLegalMessageFromServer(
      PaymentsAutofillClient::PaymentsRpcResult result,
      std::string context_token,
      LegalMessageLines legal_message);

  // Runs when a linked issuer is selected by the user. Will load risk data
  // if it is not cached, and then call the functions for fetching issuer
  // redirect urls.
  void LoadRiskDataForFetchingRedirectUrl();

  // Runs after the risk data is loaded. Will set the risk data for the flow,
  // and redirect to 'FetchRedirectUrl()' for sending the fetch redirect url
  // request.
  void OnRiskDataLoadedAfterIssuerSelectionDialogAcceptance(
      const std::string& risk_data);

  // Runs after failure happened after the Terms of Service is accepted.
  // Switches from the current view to the error view.
  void OnFailureAfterTosAccepted(
      PaymentsAutofillClient::PaymentsRpcResult result);

  // Makes the appropriate call to the payments server to fetch the redirect
  // urls from the selected issuer.
  void FetchRedirectUrl();

  // The callback after
  // `PaymentsNetworkInterface::GetBnplPaymentInstrumentForFetchingUrl()` calls.
  // The callback contains the result of the call as well as `context_token`
  // and urls from the issuer for redirecting and result checking.
  void OnRedirectUrlFetched(PaymentsAutofillClient::PaymentsRpcResult result,
                            const BnplFetchUrlResponseDetails& response);

  // The callback after `PaymentsWindowManager::InitBnplFlow()` calls.
  // The callback contains the result of the flow and will continue to
  // VCN fetching if successful. `url` is the last URL that was navigated to
  // inside of the pop-up.
  void OnPopupWindowCompleted(PaymentsWindowManager::BnplFlowResult result,
                              GURL url);

  // Combines `responses` from suggestion shown event and amount extraction,
  // and try to show card suggestions with buy-now-pay-later suggestion.
  void MaybeUpdateDesktopSuggestionsWithBnpl(
      const AutofillSuggestionTriggerSource trigger_source,
      std::vector<std::variant<SuggestionsShownResponse,
                               std::optional<int64_t>>> responses);

  // Callback triggered when the user accepts the ToS dialog. It will first load
  // risk data, and once risk data is loaded, initiate a call to the Payments
  // servers to create a BNPL instrument for the selected issuer. Risk data is
  // loaded here because the CreateBnplPaymentInstrument request is the first
  // time it is needed during the BNPL flow.
  void OnTosDialogAccepted();

  // Callback triggered once the prefetched risk data from the flow
  // initialization has finished loading.
  void OnPrefetchedRiskDataLoaded(const std::string& risk_data);

  // Callback triggered once risk data has finished loading after ToS dialog
  // acceptance, to set the risk data and trigger
  // `CreateBnplPaymentInstrument()`.
  void OnRiskDataLoadedAfterTosDialogAcceptance(const std::string& risk_data);

  // Sends a request to the Payments servers to create a BNPL payment
  // instrument.
  void CreateBnplPaymentInstrument();

  // Callback after attempting to create a BNPL payment instrument. `result`
  // indicates success/failure; `instrument_id` is the new ID if successful. If
  // successful, stores the ID and fetches the redirect URL.
  void OnBnplPaymentInstrumentCreated(
      PaymentsAutofillClient::PaymentsRpcResult result,
      std::string instrument_id);

  // Sends a request to the Payments servers to update a BNPL payment
  // instrument.
  void UpdateBnplPaymentInstrument();

  // Callback after attempting to update a BNPL payment instrument. `result`
  // indicates success/failure; If successful, fetches the redirect URL.
  void OnBnplPaymentInstrumentUpdated(
      PaymentsAutofillClient::PaymentsRpcResult result);

  // Updates the existing suggestions list based on the amount extraction
  // response.
  void ReplaceLoadingThrobberWithIssuerSuggestions(
      const std::vector<BnplIssuerContext>& issuer_contexts);

  // Replace the existing BNPL suggestions on the Pay Later tab of the
  // suggestion dropdown with a loading throbber.
  void ReplaceIssuerSuggestionsWithLoadingThrobber();

  // Hides the autofill suggestions or removes the select BNPL issuer or
  // progress UI.
  void HideSuggestionsOrRemoveSelectBnplIssuerOrProgressUi();

  // Helper function to update the suggestions list and store the new
  // suggestions into `cached_suggestions_`.
  void UpdateAndCacheSuggestions(std::vector<Suggestion> updated_suggestions);

#if BUILDFLAG(IS_ANDROID)
  // Callback triggered when Issuer selection is cancelled during Touch To Fill
  // flow.
  void OnTouchToFillIssuerSelectionCancelled();
#endif  // BUILDFLAG(IS_ANDROID)

  const PaymentsAutofillClient& payments_autofill_client() const {
    return const_cast<BnplManager*>(this)->payments_autofill_client();
  }

  PaymentsAutofillClient& payments_autofill_client() {
    return *browser_autofill_manager_->client().GetPaymentsAutofillClient();
  }

  // The associated browser autofill manager.
  const raw_ref<BrowserAutofillManager> browser_autofill_manager_;

  // The state for the ongoing flow. Only present if there is a flow currently
  // ongoing. Set when a flow is initiated, and reset upon flow completion.
  std::unique_ptr<OngoingFlowState> ongoing_flow_state_;

  // Set to true after the first time a BNPL suggestion being unavailable is
  // logged. Ensures that logging occurs only once per page load.
  bool has_logged_bnpl_suggestion_unavailable_reason_ = false;

  // Set to true after the first time it is logged whether an extracted amount
  // is within an issuer's range. Ensures that logging occurs only once per
  // page load.
  bool has_logged_ai_amount_extracted_in_issuer_range_ = false;

  // Set to true after the first time a BNPL issuer is accepted by users.
  bool has_logged_bnpl_suggestion_accepted_ = false;

  // Callback to collect the current shown suggestion list and checkout
  // amount, and insert BNPL suggestion if the amount is eligible.
  std::optional<base::RepeatingCallback<void(
      std::variant<SuggestionsShownResponse, std::optional<int64_t>>)>>
      update_suggestions_barrier_callback_;

  // Trigger source for the current autofill suggestions. Set when the
  // suggestions are generated, right before they are shown to the user. Reset
  // when the flow is over.
  std::optional<AutofillSuggestionTriggerSource>
      autofill_suggestion_trigger_source_;

  // Callback for updating the currently shown payments autofill suggestions.
  // Set when suggestions are shown, and reset when a BNPL flow is finished.
  UpdateSuggestionsCallback update_suggestions_callback_;

  // True if the user has seen the amount extraction AI terms before. Set when
  // suggestions are shown, and reset when a BNPL flow is ended.
  std::optional<bool> user_has_seen_bnpl_ai_terms_before_;

  // Cache for suggestions to preserve state between suggestion list
  // re-generations. Only used when `kAutofillEnablePayNowPayLaterTabs` is
  // enabled and is empty otherwise. Set when suggestions are shown, or when
  // they are updated during AI amount extraction. Cleared in `Reset()` upon
  // flow completion (which includes when the user manually closes the
  // suggestion popup).
  std::vector<Suggestion> cached_suggestions_;

  // Whether the card number field is empty in the current form. Set when
  // suggestions are generated. This is only used when
  // `kAutofillEnablePayNowPayLaterTabs` is enabled.
  // Note: Occasionally when the user inputs in the card number field and
  // triggers a popup refresh, `OnSuggestionsHidden()` is triggered and calls
  // `Reset()`, but `GetBnplSuggestions()` is not immediately triggered to
  // update the suggestions, so safely default to false.
  // TODO(crbug.com/477689220): Look into defaulting to true and setting to
  // false if `AutofillManager::OnAfterTextFieldValueChanged()` is observed for
  // a CC field to be more robust.
  bool is_card_number_field_empty_ = false;

  // Observes the AutofillManager so the BnplManager will be notified when
  // autofill suggestions are hidden.
  base::ScopedObservation<AutofillManager, AutofillManager::Observer>
      autofill_manager_observation_{this};

  base::WeakPtrFactory<BnplManager> weak_factory_{this};
};

}  // namespace autofill::payments

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_PAYMENTS_BNPL_MANAGER_H_
