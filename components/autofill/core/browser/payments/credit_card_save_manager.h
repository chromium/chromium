// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_PAYMENTS_CREDIT_CARD_SAVE_MANAGER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_PAYMENTS_CREDIT_CARD_SAVE_MANAGER_H_

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/form_import/form_data_importer.h"
#include "components/autofill/core/browser/form_import/payments/payments_form_data_importer.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/metrics/payments/credit_card_save_metrics.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_request_details.h"
#include "components/autofill/core/browser/strike_databases/payments/cardholder_name_fix_flow_strike_database.h"
#include "components/autofill/core/browser/strike_databases/payments/credit_card_save_strike_database.h"
#include "components/autofill/core/browser/strike_databases/payments/cvc_storage_strike_database.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-forward.h"
#include "components/strike_database/strike_database.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "url/origin.h"

class SaveCardOfferObserver;

namespace autofill {

using SaveCardPromptOffer = autofill_metrics::SaveCardPromptOffer;

class AutofillClient;

// Time in sec to wait before showing virtual card enrollment if save card
// confirmation prompt is still visible.
inline constexpr base::TimeDelta kVirtualCardEnrollDelaySec = base::Seconds(3);

// Manages logic for determining whether upload credit card save to Google
// Payments is available as well as actioning both local and upload credit card
// save logic. Owned by PaymentsFormDataImporter.
class CreditCardSaveManager {
 public:
  // Possible fields and values detected during credit card form submission, to
  // be sent to Google Payments to better determine if upload credit card save
  // should be offered.  These should stay consistent with the equivalent enum
  // in Google Payments code.
  enum DetectedValue {
    // Set if a valid CVC was detected.  Will always be set if the CVC fix flow
    // is enabled.
    CVC = 1 << 0,
    // Set if a cardholder name was found, *unless* conflicting names were
    // found.
    CARDHOLDER_NAME = 1 << 1,
    // Set if an address name was found, *unless* conflicting names were found.
    ADDRESS_NAME = 1 << 2,
    // Set if an address line was found in any address (regardless of
    // conflicts).
    ADDRESS_LINE = 1 << 3,
    // Set if a locality was found in any address (regardless of conflicts).
    LOCALITY = 1 << 4,
    // Set if an administrative area was found in any address (regardless of
    // conflicts).
    ADMINISTRATIVE_AREA = 1 << 5,
    // Set if a postal code was found in any address, *unless* conflicting
    // postal codes were found.
    POSTAL_CODE = 1 << 6,
    // Set if a country code was found in any address (regardless of conflicts).
    COUNTRY_CODE = 1 << 7,
    // Set if the user is already syncing data from a Google Payments account.
    HAS_GOOGLE_PAYMENTS_ACCOUNT = 1 << 8,
    // Card expiration month.
    CARD_EXPIRATION_MONTH = 1 << 9,
    // Card expiration year.
    CARD_EXPIRATION_YEAR = 1 << 10,
    // Phone number was found on any address (not currently used).
    PHONE_NUMBER = 1 << 11,
    // Set if cardholder name will be explicitly requested in the offer-to-save
    // dialog. In general, this should happen when name is conflicting/missing
    // and the user does not have a Google Payments account. On iOS, this is set
    // when cardholder name is conflicting/missing even when the user already
    // has a Google Payments account.
    USER_MUST_PROVIDE_NAME = 1 << 12,
    // Set if expiration date will be explicitly requested in the offer-to-save
    // dialog. In general, this should happen when expiration date month or year
    // is missing.
    USER_MUST_PROVIDE_EXPIRATION_DATE = 1 << 13,
  };

  // An observer class used by browsertests that gets notified whenever
  // particular actions occur.
  class ObserverForTest {
   public:
    virtual ~ObserverForTest() = default;
    virtual void OnOfferLocalSave() {}
    virtual void OnOfferUploadSave() {}
    virtual void OnDecideToRequestUploadSave() {}
    virtual void OnReceivedGetUploadDetailsResponse() {}
    virtual void OnSentUploadCardRequest() {}
    virtual void OnReceivedUploadCardResponse() {}
    virtual void OnShowCardSavedFeedback() {}
    virtual void OnStrikeChangeComplete() {}
  };

  // `client` must outlive the CreditCardSaveManager.
  explicit CreditCardSaveManager(AutofillClient* client);

  CreditCardSaveManager(const CreditCardSaveManager&) = delete;
  CreditCardSaveManager& operator=(const CreditCardSaveManager&) = delete;

  virtual ~CreditCardSaveManager();

  // Begins the process to offer local credit card save to the user.
  // `submission_source` is the source of the form submission that triggered the
  // save attempt, and is logged with the user's decision on the prompt. Returns
  // true if the prompt is shown.
  virtual bool AttemptToOfferCardLocalSave(
      const CreditCard& card,
      mojom::SubmissionSource submission_source);

  // Begins the process to offer local CVC save to the user. Returns true if the
  // prompt is shown. `card` is the credit card extracted from the form.
  virtual bool AttemptToOfferCvcLocalSave(const CreditCard& card);

  // Returns true if CVC local or upload save should be offered to the user.
  // `card` is the credit card extracted from the form. It refers to the
  // CVC-only save. If card is unknown we will offer to save the the card
  // including it's CVC. `credit_card_import_type` is the credit card type
  // extracted from the form.
  // TODO(crbug.com/40270301): Update param after resolving duplicate local and
  // server card issue.
  virtual bool ShouldOfferCvcSave(
      const CreditCard& card,
      payments::PaymentsFormDataImporter::CreditCardImportType
          credit_card_import_type,
      bool is_credit_card_upstream_enabled);

  // Check and attempt to offer if CVC or card local or upload save should be
  // offered to the user. `card` is the credit card extracted from the form.
  // `credit_card_import_type` is the credit card type extracted from the form.
  // Returns true if a save prompt is shown or initiated.
  virtual bool ProceedWithSavingIfApplicable(
      const FormStructure& submitted_form,
      const CreditCard& card,
      payments::PaymentsFormDataImporter::CreditCardImportType
          credit_card_import_type,
      bool is_credit_card_upstream_enabled,
      ukm::SourceId ukm_source_id);

  // Begins the process to offer upload credit card save to the user if the
  // imported card passes all requirements and Google Payments approves.
  // If `uploading_local_card` is true, the card being offered for upload is
  // already a local card on the device. Returns true if the upload flow is
  // initiated and not blocked by the strike database.
  bool AttemptToOfferCardUploadSave(const FormStructure& submitted_form,
                                    const CreditCard& card,
                                    const bool uploading_local_card,
                                    ukm::SourceId ukm_source_id);

  // Begins the process to offer server CVC save to the user. Returns true if
  // the prompt is shown. `card` is the credit card extracted from the form.
  virtual bool AttemptToOfferCvcUploadSave(const CreditCard& card);

  // Begins the process to offer updating the cardholder name of an existing
  // server card. `card` is the masked server card matched from the submitted
  // form, with the cardholder name and CVC that the user entered.
  virtual bool AttemptToOfferCardholderNameUpdate(const CreditCard& card);

  // Returns true if all the conditions for enabling the upload of credit card
  // are satisfied.
  virtual bool IsCreditCardUploadEnabled();

  // Set Autofill address profiles that are only preliminarily imported.
  // A preliminary import may happen when the address is found in the same
  // form as a credit card that is currently processed by the manager.
  void SetPreliminarilyImportedAutofillProfile(
      const std::vector<AutofillProfile>& profiles) {
    preliminarily_imported_address_profiles_ = profiles;
  }

  // Clear the preliminarily imported Autofill address profiles.
  void ClearPreliminarilyImportedAutofillProfile() {
    preliminarily_imported_address_profiles_.clear();
  }

 protected:
  // Returns the result of an upload request. If |result| ==
  // |PaymentsRpcResult::kSuccess|, clears strikes for the saved card.
  // Additionally, |server_id| may, optionally, contain the opaque identifier
  // for the card on the server. Exposed for testing.
  virtual void OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult result,
      const payments::UploadCardResponseDetails& upload_card_response_details);

 private:
  friend class CreditCardSaveManagerTest;
  friend class CreditCardSaveManagerTestObserverBridge;
  friend class TestCreditCardSaveManager;
  friend class SaveCardBubbleViewsFullFormBrowserTest;
  friend class FakeCreditCardServer;
  friend class ::SaveCardOfferObserver;
  FRIEND_TEST_ALL_PREFIXES(
      SaveCardBubbleViewsFullFormBrowserTestWithAutofillUpstream,
      StrikeDatabase_Upload_FullFlowTest);
  FRIEND_TEST_ALL_PREFIXES(SaveCardBubbleViewsFullFormBrowserTest,
                           StrikeDatabase_Local_FullFlowTest);
  FRIEND_TEST_ALL_PREFIXES(SaveCardBubbleViewsFullFormBrowserTestForStatusChip,
                           Feedback_CardSavingAnimation);

  // Starts upstream virtual card enrollment flow. Hides save card confirmation
  // prompt before showing virtual card enrollment prompt.
  void InitVirtualCardEnroll(
      const CreditCard& credit_card,
      std::optional<payments::GetDetailsForEnrollmentResponseDetails>
          get_details_for_enrollment_response_details);

  // Returns the CreditCardSaveStrikeDatabase for |client_|.
  CreditCardSaveStrikeDatabase* GetCreditCardSaveStrikeDatabase() const;

  // Returns the CvcStorageStrikeDatabase for `client_`.
  CvcStorageStrikeDatabase* GetCvcStorageStrikeDatabase();

  // Returns the CardholderNameFixFlowStrikeDatabase for `client_`.
  CardholderNameFixFlowStrikeDatabase* GetCardholderNameFixFlowStrikeDatabase();

  // Query the CvcStorageStrikeDatabase to check if the offer-to-save prompt for
  // this CVC should be blocked.
  bool DetermineAndLogCvcSaveStrikeDatabaseBlockDecision();

  // Returns the legal message retrieved from Payments. On failure or not
  // meeting Payments's conditions for upload, |legal_message| will contain
  // nullptr. |supported_card_bin_ranges| is a list of BIN prefix ranges which
  // are supported, with the first and second number in the pair being the start
  // and end of the range. `submission_source` is the source of the form
  // submission that requested the upload details.
  void OnDidGetUploadDetails(
      ukm::SourceId ukm_source_id,
      mojom::SubmissionSource submission_source,
      payments::PaymentsAutofillClient::PaymentsRpcResult result,
      const std::u16string& context_token,
      std::unique_ptr<base::DictValue> legal_message,
      std::vector<std::pair<int, int>> supported_card_bin_ranges);

  // Called when the GetDetailsForUpdateCard preflight request for `card`, sent
  // at `request_timestamp`, completes. On success, stores `card` and
  // `context_token` for the UpdateCard request and shows the cardholder name
  // update offer prompt for `card`. On failure, ends the flow without showing
  // any UI.
  void OnDidGetDetailsForUpdateCard(
      const CreditCard& card,
      base::TimeTicks request_timestamp,
      payments::PaymentsAutofillClient::PaymentsRpcResult result,
      const std::string& context_token);

  // Logs the number of strikes that a card had when save succeeded.
  void LogStrikesPresentWhenCardSaved(bool is_local, const int num_strikes);

  // Examines |card| and the stored profiles and if a candidate set of profiles
  // is found that matches the client-side validation rules, assigns the values
  // to |upload_request.profiles|. If any problems are found when determining
  // the candidate set of profiles, sets |upload_decision_metrics_| with the
  // failure reasons. Appends any experiments that were triggered to
  // |upload_request.active_experiments|. Note that if the relevant feature is
  // enabled, the addresses being assigned to |upload_request.profiles| may only
  // contain countries.
  void SetProfilesForCreditCardUpload(
      const CreditCard& card,
      payments::UploadCardRequestDetails* upload_request);

  // Analyzes the decisions made while importing address profile and credit card
  // data in preparation for upload credit card save, in order to determine what
  // uploadable data is actually available.
  int GetDetectedValues() const;

  // Offers local credit card save once the Autofill StrikeSystem has made its
  // decision. `submission_source` is logged with the user's decision on the
  // prompt.
  void OfferCardLocalSave(mojom::SubmissionSource submission_source);

  // Offers local CVC save once `AttemptToOfferCvcLocalSave()` decides it should
  // be allowed.
  void OfferCvcLocalSave();

  // Offers credit card upload if Payments has allowed offering to save and the
  // Autofill StrikeSystem has made its decision. `submission_source` is logged
  // with the user's decision on the prompt.
  void OfferCardUploadSave(ukm::SourceId ukm_source_id,
                           mojom::SubmissionSource submission_source);

  // Called once the user makes a decision with respect to the local credit card
  // offer-to-save prompt, which was triggered by a form submission detected
  // from `submission_source`. If accepted, clears strikes for the to-be-saved
  // card and has `PaymentsDataManager` save the card.
  void OnUserDidDecideOnLocalSave(
      mojom::SubmissionSource submission_source,
      payments::PaymentsAutofillClient::SaveCardOfferUserDecision
          user_decision);

  // Called once the user makes a decision with respect to the local CVC
  // offer-to-save prompt.
  void OnUserDidDecideOnCvcLocalSave(
      payments::PaymentsAutofillClient::SaveCardOfferUserDecision
          user_decision);

  // Called once the user makes a decision with respect to the credit card
  // upload offer-to-save prompt, which was triggered by a form submission
  // detected from `submission_source`.
  // If accepted:
  //   Sets |user_did_accept_upload_prompt_| and calls SendUploadCardRequest if
  //   the risk data is available. Sets the cardholder name on the upload
  //   request if |user_provided_card_details.cardholder_name| is set. Sets the
  //   expiration date on the upload request if
  //   |user_provided_card_details.expiration_date_month| and
  //   |user_provided_card_details.expiration_date_year| are both set.
  // If rejected or ignored:
  //   Logs a strike against the current card to deter future offers to save.
  void OnUserDidDecideOnUploadSave(
      mojom::SubmissionSource submission_source,
      payments::PaymentsAutofillClient::SaveCardOfferUserDecision user_decision,
      const payments::PaymentsAutofillClient::UserProvidedCardDetails&
          user_provided_card_details);

  // Called once the user makes a decision with respect to the server CVC
  // offer-to-save prompt.
  void OnUserDidDecideOnCvcUploadSave(
      payments::PaymentsAutofillClient::SaveCardOfferUserDecision user_decision,
      const payments::PaymentsAutofillClient::UserProvidedCardDetails&
          user_provided_card_details);

  // Called once the user makes a decision with respect to the cardholder name
  // update offer prompt for `card`.
  void OnUserDidDecideOnCardholderNameUpdate(
      const CreditCard& card,
      payments::PaymentsAutofillClient::SaveCardOfferUserDecision user_decision,
      const payments::PaymentsAutofillClient::UserProvidedCardDetails&
          user_provided_card_details);

  // Called when the risk data for the UpdateCard request is received.
  void OnDidGetUpdateCardRiskData(const std::string& risk_data);

  // Finalizes the update request and calls
  // MultipleRequestPaymentsNetworkInterface::UpdateCard().
  void SendUpdateCardRequest();

  // Called when the UpdateCard request for the card with `instrument_id`
  // completes.
  void OnDidUpdateCard(
      int64_t instrument_id,
      base::TimeTicks request_timestamp,
      payments::PaymentsAutofillClient::PaymentsRpcResult result);

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  // Upload the card details with the user provided cardholder_name.
  // Only relevant for mobile as fix flow is two steps on mobile compared to
  // one step on desktop.
  void OnUserDidAcceptAccountNameFixFlow(const std::u16string& cardholder_name);

  // Upload the card details with the user provided expiration date month and
  // year. Only relevant for mobile as fix flow is two steps on mobile compared
  // to one step on desktop.
  void OnUserDidAcceptExpirationDateFixFlow(const std::u16string& month,
                                            const std::u16string& year);
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

  // Helper function that calls SendUploadCardRequest by setting
  // UserProvidedCardDetails.
  void OnUserDidAcceptUploadHelper(
      const payments::PaymentsAutofillClient::UserProvidedCardDetails&
          user_provided_card_details);

  // Saves risk data in |uploading_risk_data_| and calls SendUploadCardRequest
  // if the user has accepted the prompt.
  void OnDidGetUploadRiskData(const std::string& risk_data);

  // Finalizes the upload request and calls
  // PaymentsNetworkInterface::UploadCard().
  void SendUploadCardRequest();

  // Called when the user ignored or declined the credit card save prompt. Logs
  // a strike for the given card in order to help deter future offers to save,
  // provided that save was actually offered to the user.
  void OnUserDidIgnoreOrDeclineSave(
      const std::u16string& card_last_four_digits);

  // Used for browsertests. Gives the |observer_for_testing_| a notification
  // a strike change has been made.
  void OnStrikeChangeComplete(const int num_strikes);

  // Returns metric relevant to the CVC field based on values in
  // |found_cvc_field_|, |found_value_in_cvc_field_| and
  // |found_cvc_value_in_non_cvc_field_|. Only called when a valid CVC was NOT
  // found.
  autofill_metrics::CardUploadDecision GetCVCCardUploadDecisionMetric() const;

  // Logs the card upload decisions in UKM and UMA.
  // |upload_decision_metrics| is a bitmask of
  // |AutofillMetrics::CardUploadDecisionMetric|.
  void LogCardUploadDecisions(ukm::SourceId ukm_source_id,
                              int upload_decision_metrics);

  // Logs the card upload decisions bitmask to chrome://autofill-internals.
  void LogCardUploadDecisionsToAutofillInternals(int upload_decision_metrics);

  // Logs the reason why expiration date was explicitly requested.
  void LogSaveCardRequestExpirationDateReasonMetric();

  // For testing.
  void SetEventObserverForTesting(ObserverForTest* observer) {
    observer_for_testing_ = observer;
  }

  // Returns true if the CVC-inclusive legal message should be requested from
  // the server.
  bool ShouldRequestCvcInclusiveLegalMessage() const;

  // Returns true if the CVC save flow is allowed. This is the case if CVC
  // storage is enabled and the client supports saving CVC.
  bool IsCvcSaveFlowAllowed() const;

  PaymentsDataManager& payments_data_manager();
  const PaymentsDataManager& payments_data_manager() const;

  payments::PaymentsAutofillClient& payments_autofill_client() {
    return *client_->GetPaymentsAutofillClient();
  }

  const raw_ref<AutofillClient> client_;

  // The credit card to be saved or updated if local credit card, local or
  // server CVC save, or server cardholder name update is accepted.
  CreditCard card_save_candidate_;

  // Collected information about a pending upload request.
  payments::UploadCardRequestDetails upload_request_;

  // Collected information about a pending card update request.
  payments::UpdateCardRequestDetails update_card_request_details_;

  // A bitmask of |AutofillMetrics::CardUploadDecisionMetric| representing the
  // decisions made when determining if credit card upload save should be
  // offered.
  int upload_decision_metrics_ = 0;

  // `true` if the offer-to-save bubble/infobar should pop-up, `false` if not.
  // Will be std::nullopt until data has been retrieved from the StrikeSystem.
  // Applies to both card and CVC-only save.
  std::optional<bool> show_save_prompt_;

  // std::nullopt until data is retrieved from the StrikeSystem, at which point
  // it will be populated with the eventual metric to be logged for a card save,
  // whether that is `kShown` or a specific `kNotShown[ForReason]` value.
  std::optional<SaveCardPromptOffer> save_card_prompt_offer_decision_;

  // |true| if the card being offered for upload is already a local card on the
  // device; |false| otherwise.
  bool uploading_local_card_ = false;

  // |true| if the user has opted to upload save their credit card to Google.
  bool user_did_accept_upload_prompt_ = false;

  // `true` if the user has accepted the cardholder name update offer prompt.
  // Reset back to false when the UpdateCard request is sent.
  bool user_did_accept_cardholder_name_update_ = false;

  // |should_request_expiration_date_from_user_| is |true| if the upload save
  // dialog should request expiration date from the user.
  bool should_request_expiration_date_from_user_ = false;

  // |should_request_name_from_user_| is |true| if the upload save dialog should
  // request cardholder name from the user (prefilled with Google Account name).
  bool should_request_name_from_user_ = false;

  // |found_cvc_field_| is |true| if there exists a field that is determined to
  // be a CVC field via heuristics.
  bool found_cvc_field_ = false;
  // |found_value_in_cvc_field_| is |true| if a field that is determined to
  // be a CVC field via heuristics has non-empty |value|.
  // |value| may or may not be a valid CVC.
  bool found_value_in_cvc_field_ = false;
  // |found_cvc_value_in_non_cvc_field_| is |true| if a field that is not
  // determined to be a CVC field via heuristics has a valid CVC |value|.
  bool found_cvc_value_in_non_cvc_field_ = false;

  // The origin of the top level frame from which a form is uploaded.
  url::Origin pending_upload_request_origin_;

  // The parsed lines from the legal message returned from GetUploadDetails.
  LegalMessageLines legal_message_lines_;

  std::optional<CreditCardSaveStrikeDatabase> credit_card_save_strike_database_;

  std::optional<CvcStorageStrikeDatabase> cvc_storage_strike_database_;

  std::optional<CardholderNameFixFlowStrikeDatabase>
      cardholder_name_fix_flow_strike_database_;

  // Profiles that are only preliminarily imported. Those profiles are used
  // during a card import to determine the name and country for storing a new
  // card.
  std::vector<AutofillProfile> preliminarily_imported_address_profiles_;

  // May be null.
  raw_ptr<ObserverForTest> observer_for_testing_ = nullptr;

  // Used only for the `GetCardUploadDetails()` response callback. Its weak
  // pointers are invalidated at the start of each upload save attempt, so a
  // pending response for an older form is never run on the state of a newer
  // one.
  base::WeakPtrFactory<CreditCardSaveManager> upload_details_weak_ptr_factory_{
      this};

  base::WeakPtrFactory<CreditCardSaveManager> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_PAYMENTS_CREDIT_CARD_SAVE_MANAGER_H_
