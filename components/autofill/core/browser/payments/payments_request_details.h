// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_PAYMENTS_PAYMENTS_REQUEST_DETAILS_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_PAYMENTS_PAYMENTS_REQUEST_DETAILS_H_

#include <stdint.h>

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/i18n/language_tag.h"
#include "base/values.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/payments/autofill_error_dialog_context.h"
#include "components/autofill/core/browser/payments/card_unmask_challenge_option.h"
#include "components/autofill/core/browser/payments/card_unmask_delegate.h"
#include "components/autofill/core/browser/payments/client_behavior_constants.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_window_manager.h"
#include "components/autofill/core/browser/payments/virtual_card_enrollment_flow.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill::payments {

// Details for card unmasking, such as the suggested method of authentication,
// along with any information required to facilitate the authentication.
struct UnmaskDetails {
  // The state of the mandatory re-authentication setting that the Payments
  // server stores for a device.
  enum class MandatoryReauthStatus {
    // The setting has not been chosen for the device.
    kUnknown,
    // The user turned the setting off.
    kDisabled,
    // The setting is on: FIDO authentication is required to unmask a card.
    kEnabled,
  };

  UnmaskDetails();
  UnmaskDetails(const UnmaskDetails&);
  UnmaskDetails(UnmaskDetails&&);
  UnmaskDetails& operator=(const UnmaskDetails&);
  UnmaskDetails& operator=(UnmaskDetails&&);
  ~UnmaskDetails();

  // The type of authentication method suggested for card unmask.
  PaymentsAutofillClient::UnmaskAuthMethod unmask_auth_method =
      PaymentsAutofillClient::UnmaskAuthMethod::kUnknown;
  // Boolean to denote that the user is not opted-in to FIDO in the server, but
  // is eligible for opt-in.
  bool server_denotes_fido_eligible_but_not_opted_in = false;
  // Public Key Credential Request Options required for authentication.
  // https://www.w3.org/TR/webauthn/#dictdef-publickeycredentialrequestoptions
  base::DictValue fido_request_options;
  // Public Key Credential Creation Options required for enrolling this device
  // into FIDO authentication while unmasking a card. Empty unless the server
  // expects a new credential to be created.
  // https://www.w3.org/TR/webauthn/#dictdef-publickeycredentialcreationoptions
  base::DictValue fido_creation_options;
  // Set of credit cards ids that are eligible for FIDO Authentication.
  std::set<std::string> fido_eligible_card_ids;
  // Set of card instrument IDs that have already been CVC-verified on this
  // device.
  base::flat_set<int64_t> verified_instrument_ids;
  // The mandatory re-authentication status of this device. Not set if the
  // server did not report one, which means that the server does not control
  // mandatory re-authentication.
  std::optional<MandatoryReauthStatus> mandatory_reauth_status;
};

// A collection of the information required to make a credit card unmask
// request.
struct UnmaskRequestDetails {
  UnmaskRequestDetails();
  UnmaskRequestDetails(const UnmaskRequestDetails& other);
  UnmaskRequestDetails(UnmaskRequestDetails&&);
  UnmaskRequestDetails& operator=(const UnmaskRequestDetails& other);
  UnmaskRequestDetails& operator=(UnmaskRequestDetails&&);
  ~UnmaskRequestDetails();

  int64_t billing_customer_number = 0;
  CreditCard card;
  std::string risk_data;
  CardUnmaskDelegate::UserProvidedUnmaskDetails user_response;
  std::optional<base::DictValue> fido_assertion_info;
  // The WebAuthn response that enrolls this device into FIDO authentication
  // with the same request that unmasks the card: either the attestation of a
  // newly created credential or an assertion signed with an existing one.
  // Mutually exclusive with `fido_assertion_info`, which only authenticates.
  std::optional<base::DictValue> fido_authenticator_response;
  std::u16string otp;
  // An opaque token used to chain consecutive payments requests together.
  std::string context_token;
  // The origin of the primary main frame where the unmasking happened. Should
  // be populated when the unmasking is for a virtual card or a card enrolled in
  // runtime retrieval. An opaque origin is never sent to the server.
  std::optional<url::Origin> last_committed_primary_main_frame_origin;
  // The selected challenge option. Should be populated when we are doing CVC
  // unmasking for a virtual card.
  std::optional<CardUnmaskChallengeOption> selected_challenge_option;
  // A vector of signals used to share client behavior with the Payments
  // server.
  std::vector<ClientBehaviorConstants> client_behavior_signals;
  // The token received in the final redirect of a PaymentsWindowManager flow,
  // which is the only scenario where this field should be populated.
  PaymentsWindowManager::RedirectCompletionResult redirect_completion_result;
};

// Information retrieved from an UnmaskRequest.
struct UnmaskResponseDetails {
  UnmaskResponseDetails();
  UnmaskResponseDetails(const UnmaskResponseDetails& other);
  UnmaskResponseDetails(UnmaskResponseDetails&&);
  UnmaskResponseDetails& operator=(const UnmaskResponseDetails& other);
  UnmaskResponseDetails& operator=(UnmaskResponseDetails&&);
  ~UnmaskResponseDetails();

  UnmaskResponseDetails& with_real_pan(std::string r) {
    real_pan = r;
    return *this;
  }

  UnmaskResponseDetails& with_dcvv(std::string d) {
    dcvv = d;
    return *this;
  }

  std::string real_pan;
  std::string dcvv;
  // The expiration month of the card. It falls in between 1 - 12. Should be
  // populated when the card is a virtual-card which does not necessarily have
  // the same expiration date as its related actual card.
  std::string expiration_month;
  // The four-digit expiration year of the card. Should be populated when the
  // card is a virtual-card which does not necessarily have the same
  // expiration date as its related actual card.
  std::string expiration_year;
  // Challenge required for authorizing user for FIDO authentication for
  // future card unmasking.
  base::DictValue fido_request_options;
  // An opaque token used to logically chain consecutive UnmaskCard and
  // OptChange calls together.
  std::string card_authorization_token;
  // Available card unmask challenge options.
  std::vector<CardUnmaskChallengeOption> card_unmask_challenge_options;
  // An opaque token used to chain consecutive payments requests together.
  // Client should not update or modify this token.
  std::string context_token;
  // An intermediate status in cases other than immediate success or failure.
  std::string flow_status;

  // The type of the returned credit card.
  PaymentsAutofillClient::PaymentsRpcCardType card_type =
      PaymentsAutofillClient::PaymentsRpcCardType::kUnknown;

  // Context for the error dialog that is returned from the Payments server.
  // If present, that means this response was an error, and these fields
  // should be used for the autofill error dialog as they will provide detail
  // into the specific error that occurred.
  std::optional<AutofillErrorDialogContext> autofill_error_dialog_context;
};

// A collection of information required to make an unmask IBAN request.
struct UnmaskIbanRequestDetails {
  UnmaskIbanRequestDetails();
  UnmaskIbanRequestDetails(const UnmaskIbanRequestDetails& other);
  ~UnmaskIbanRequestDetails();

  int64_t billing_customer_number = 0;
  int64_t instrument_id = 0;
};

// Information required to either opt-in or opt-out a user for FIDO
// Authentication.
struct OptChangeRequestDetails {
  OptChangeRequestDetails();
  OptChangeRequestDetails(const OptChangeRequestDetails& other);
  ~OptChangeRequestDetails();

  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");

  // The reason for making the request.
  enum class Reason {
    // Unknown default.
    kUnknownReason = 0,
    // The user wants to enable FIDO authentication for card unmasking.
    kEnableFidoAuth = 1,
    // The user wants to disable FIDO authentication for card unmasking.
    kDisableFidoAuth = 2,
    // The user is authorizing a new card for future FIDO authentication
    // unmasking.
    kAddCardForFidoAuth = 3,
    // The authenticator of this device can no longer be used for the FIDO
    // authentication that the server mandates for card unmasking, so the
    // server has to stop mandating it for this device. This also wipes all
    // previous CVC verifications of cards on this device, so that the lowered
    // security does not unintentionally allow risk-based unmasking.
    kForceDisableMandatoryReauth = 4,
    kMaxValue = kForceDisableMandatoryReauth,
  };

  // Reason for the request.
  Reason reason = Reason::kUnknownReason;
  // Signature required for enrolling user into FIDO authentication for future
  // card unmasking.
  std::optional<base::DictValue> fido_authenticator_response;
  // An opaque token used to logically chain consecutive UnmaskCard and
  // OptChange calls together.
  std::string card_authorization_token;
};

// Information retrieved from an OptChange request.
struct OptChangeResponseDetails {
  OptChangeResponseDetails();
  OptChangeResponseDetails(const OptChangeResponseDetails& other);
  ~OptChangeResponseDetails();

  // Unset if response failed. True if user is opted-in for FIDO
  // authentication for card unmasking. False otherwise.
  std::optional<bool> user_is_opted_in;
  // Challenge required for enrolling user into FIDO authentication for future
  // card unmasking.
  std::optional<base::DictValue> fido_creation_options;
  // Challenge required for authorizing user for FIDO authentication for
  // future card unmasking.
  std::optional<base::DictValue> fido_request_options;
};

// A collection of the information required to make local credit cards
// migration request.
struct MigrationRequestDetails {
  MigrationRequestDetails();
  MigrationRequestDetails(const MigrationRequestDetails& other);
  ~MigrationRequestDetails();

  int64_t billing_customer_number = 0;
  std::u16string context_token;
  std::string risk_data;
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
};

// A collection of the information required to make select challenge option
// request.
struct SelectChallengeOptionRequestDetails {
  SelectChallengeOptionRequestDetails();
  SelectChallengeOptionRequestDetails(
      const SelectChallengeOptionRequestDetails& other);
  ~SelectChallengeOptionRequestDetails();

  CardUnmaskChallengeOption selected_challenge_option;
  // An opaque token used to chain consecutive payments requests together.
  std::string context_token;
  int64_t billing_customer_number = 0;
};

// A collection of information needed for the
// UpdateVirtualCardEnrollmentRequest.
struct UpdateVirtualCardEnrollmentRequestDetails {
  UpdateVirtualCardEnrollmentRequestDetails();
  UpdateVirtualCardEnrollmentRequestDetails(
      const UpdateVirtualCardEnrollmentRequestDetails&);
  UpdateVirtualCardEnrollmentRequestDetails& operator=(
      const UpdateVirtualCardEnrollmentRequestDetails&);
  ~UpdateVirtualCardEnrollmentRequestDetails();
  // Denotes the source that the corresponding
  // UpdateVirtualCardEnrollmentRequest for this
  // UpdateVirtualCardEnrollmentRequestDetails originated from, i.e., a
  // |virtual_card_enrollment_source| of kUpstream means the request happens
  // after a user saved a card in the upstream flow.
  VirtualCardEnrollmentSource virtual_card_enrollment_source =
      VirtualCardEnrollmentSource::kNone;
  // Denotes the type of this specific UpdateVirtualCardEnrollmentRequest,
  // i.e., a type of VirtualCardEnrollmentRequestType::kEnroll would mean this
  // is an enroll request.
  VirtualCardEnrollmentRequestType virtual_card_enrollment_request_type =
      VirtualCardEnrollmentRequestType::kNone;
  // The billing customer number for the account this request is sent to. If
  // |billing_customer_number| is non-zero, it means the user has a Google
  // Payments account.
  int64_t billing_customer_number = 0;
  // Populated if it is an unenroll request. |instrument_id| lets the server
  // know which card to unenroll from VCN.
  std::optional<int64_t> instrument_id;
  // Populated if it is an enroll request. Based on the |vcn_context_token|
  // the server is able to retrieve the instrument id, and using
  // |vcn_context_token| for enroll allows the server to link a
  // GetDetailsForEnroll call with the corresponding Enroll call.
  std::optional<std::string> vcn_context_token;
};

// The struct to hold all detailed information to construct a
// GetDetailsForEnrollmentRequest.
struct GetDetailsForEnrollmentRequestDetails {
  GetDetailsForEnrollmentRequestDetails();
  GetDetailsForEnrollmentRequestDetails(
      const GetDetailsForEnrollmentRequestDetails& other);
  ~GetDetailsForEnrollmentRequestDetails();

  // The type of the enrollment this request is for.
  VirtualCardEnrollmentSource source = VirtualCardEnrollmentSource::kNone;

  // |instrument_id| is used by the server to identify a specific card to get
  // details for.
  int64_t instrument_id = 0;

  // The billing customer number of the account this request is sent to.
  int64_t billing_customer_number = 0;

  // |risk_data| contains some fingerprint data for the user and the device.
  std::string risk_data;

  // |app_locale| is the Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
};

// A collection of information received in the response for a
// GetDetailsForEnrollRequest.
struct GetDetailsForEnrollmentResponseDetails {
  GetDetailsForEnrollmentResponseDetails();
  GetDetailsForEnrollmentResponseDetails(
      const GetDetailsForEnrollmentResponseDetails& other);
  ~GetDetailsForEnrollmentResponseDetails();
  // |vcn_context_token| is used in the sequential Enroll call, where it
  // allows the server to get the instrument id for this |vcn_context_token|
  // and link this specific GetDetailsForEnroll call with its corresponding
  // enroll call.
  std::string vcn_context_token;
  // Google's legal message lines in the virtual-card enroll flow for this
  // specific card based on |vcn_context_token|.
  LegalMessageLines google_legal_message;
  // The issuer's legal message lines in the virtual-card enroll flow for this
  // specific card based on |vcn_context_token|.
  LegalMessageLines issuer_legal_message;
};

// An enum set in the GetCardUploadDetailsRequest indicating the source of the
// request when uploading a card to Google Payments. It should stay consistent
// with the same enum in Google Payments server code.
enum class UploadCardSource {
  // Source unknown.
  kUnknown,
  // Single card is being uploaded from the normal credit card offer-to-save
  // prompt during a checkout flow.
  kUpstreamCheckoutFlow,
  // Single card is being uploaded from chrome://settings/payments.
  kUpstreamSettingsPage,
  // Single card is being uploaded after being scanned by OCR.
  kUpstreamCardOcr,
  // Single card is being uploaded from the Save and Fill dialog during a
  // non-post-checkout flow.
  kUpstreamSaveAndFill,
  kMaxValue = kUpstreamSaveAndFill,
};

// A collection of the information required to make a credit card upload
// request.
struct UploadCardRequestDetails {
  UploadCardRequestDetails();
  UploadCardRequestDetails(const UploadCardRequestDetails& other);
  ~UploadCardRequestDetails();

  int64_t billing_customer_number = 0;
  int detected_values = 0;
  CreditCard card;
  std::u16string cvc;
  std::vector<AutofillProfile> profiles;
  std::u16string context_token;
  std::string risk_data;
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  std::vector<ClientBehaviorConstants> client_behavior_signals;
  UploadCardSource upload_card_source = UploadCardSource::kUnknown;
};

// A collection of information required to make an IBAN upload request.
struct UploadIbanRequestDetails {
  UploadIbanRequestDetails();
  UploadIbanRequestDetails(const UploadIbanRequestDetails& other);
  ~UploadIbanRequestDetails();

  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  int64_t billing_customer_number = 0;
  std::u16string context_token;
  std::u16string value;
  std::u16string nickname;
  std::string risk_data;
  std::vector<ClientBehaviorConstants> client_behavior_signals;
};

// A collection of information received in the response for an
// UploadCardRequest.
struct UploadCardResponseDetails {
  UploadCardResponseDetails();
  UploadCardResponseDetails(const UploadCardResponseDetails&);
  UploadCardResponseDetails(UploadCardResponseDetails&&);
  UploadCardResponseDetails& operator=(const UploadCardResponseDetails&);
  UploadCardResponseDetails& operator=(UploadCardResponseDetails&&);
  ~UploadCardResponseDetails();
  // |instrument_id| is used by the server as an identifier for the card that
  // was uploaded. Currently, we have it in the UploadCardResponseDetails so
  // that we can send it in the GetDetailsForEnrollRequest in the virtual card
  // enrollment flow. Will only not be populated in the case of an imperfect
  // conversion from string to int64_t, or if the server does not return an
  // instrument id.
  std::optional<int64_t> instrument_id;
  // |virtual_card_enrollment_state| is used to determine whether we want to
  // pursue further action with the credit card that was uploaded regarding
  // virtual card enrollment. For example, if the state is
  // kUnenrolledAndEligible we might offer the user the option to enroll the
  // card that was uploaded into virtual card.
  CreditCard::VirtualCardEnrollmentState virtual_card_enrollment_state =
      CreditCard::VirtualCardEnrollmentState::kUnspecified;
  // |card_art_url| is the mapping that would be used by PersonalDataManager
  // to try to get the card art for the credit card that was uploaded. It is
  // used in flows where after uploading a card we want to display its card
  // art. Since chrome sync does not instantly sync the card art with the url,
  // the actual card art image might not always be present. Flows that use
  // |card_art_url| need to make sure they handle the case where the image has
  // not been synced yet. For virtual card eligible cards this should not be
  // empty. If using this field use DCHECKs to ensure it is populated.
  GURL card_art_url;
  // If the uploaded card is VCN eligible,
  // |get_details_for_enrollment_response_details| will be populated so that
  // we can display the virtual card enrollment bubble without needing to do
  // another GetDetailsForEnroll network call.
  std::optional<GetDetailsForEnrollmentResponseDetails>
      get_details_for_enrollment_response_details;
};

// A collection of information required to fetch details for creating a payment
// instrument request to link a BNPL partner.
struct GetDetailsForCreateBnplPaymentInstrumentRequestDetails {
  GetDetailsForCreateBnplPaymentInstrumentRequestDetails();
  GetDetailsForCreateBnplPaymentInstrumentRequestDetails(
      const GetDetailsForCreateBnplPaymentInstrumentRequestDetails& other);
  GetDetailsForCreateBnplPaymentInstrumentRequestDetails& operator=(
      const GetDetailsForCreateBnplPaymentInstrumentRequestDetails& other);
  GetDetailsForCreateBnplPaymentInstrumentRequestDetails(
      GetDetailsForCreateBnplPaymentInstrumentRequestDetails&&);
  GetDetailsForCreateBnplPaymentInstrumentRequestDetails& operator=(
      GetDetailsForCreateBnplPaymentInstrumentRequestDetails&&);
  ~GetDetailsForCreateBnplPaymentInstrumentRequestDetails();

  // `app_locale` is the Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  // The billing customer number for the account this request is sent to.
  int64_t billing_customer_number = 0;
  // A vector of signals used to share client behavior with the Payments
  // server.
  std::vector<ClientBehaviorConstants> client_behavior_signals;
  // The ID of the BNPL partner to be linked. i.e. Affirm
  std::string issuer_id;
};

// A collection of information required to create a payment instrument request
// to link a BNPL partner.
struct CreateBnplPaymentInstrumentRequestDetails {
  CreateBnplPaymentInstrumentRequestDetails();
  CreateBnplPaymentInstrumentRequestDetails(
      const CreateBnplPaymentInstrumentRequestDetails& other);
  CreateBnplPaymentInstrumentRequestDetails& operator=(
      const CreateBnplPaymentInstrumentRequestDetails& other);
  CreateBnplPaymentInstrumentRequestDetails(
      CreateBnplPaymentInstrumentRequestDetails&&);
  CreateBnplPaymentInstrumentRequestDetails& operator=(
      CreateBnplPaymentInstrumentRequestDetails&&);
  ~CreateBnplPaymentInstrumentRequestDetails();

  // `app_locale` is the Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  // The billing customer number for the account this request is sent to.
  int64_t billing_customer_number = 0;
  // The ID of the BNPL partner to be linked. i.e. Affirm
  std::string issuer_id;
  // An opaque token used to chain consecutive payments requests together.
  std::string context_token;
  // Client encoded risk data.
  std::string risk_data;
};

// A collection of information required to fetch the BNPL VCN details.
struct GetBnplPaymentInstrumentForFetchingVcnRequestDetails {
  GetBnplPaymentInstrumentForFetchingVcnRequestDetails();
  GetBnplPaymentInstrumentForFetchingVcnRequestDetails(
      const GetBnplPaymentInstrumentForFetchingVcnRequestDetails& other);
  GetBnplPaymentInstrumentForFetchingVcnRequestDetails& operator=(
      const GetBnplPaymentInstrumentForFetchingVcnRequestDetails& other);
  GetBnplPaymentInstrumentForFetchingVcnRequestDetails(
      GetBnplPaymentInstrumentForFetchingVcnRequestDetails&&);
  GetBnplPaymentInstrumentForFetchingVcnRequestDetails& operator=(
      GetBnplPaymentInstrumentForFetchingVcnRequestDetails&&);
  ~GetBnplPaymentInstrumentForFetchingVcnRequestDetails();

  // The number for the Google Payments account this request is sent to.
  int64_t billing_customer_number = 0;
  // The instrument ID is used by the server to identify a specific BNPL issuer.
  std::string instrument_id;
  // The fingerprint data for the user and the device.
  std::string risk_data;
  // An opaque token used to chain consecutive payments requests together.
  // Client should not update or modify this token.
  std::string context_token;
  // The URL the partner redirected the user to after finishing the BNPL flow on
  // the partner website.
  GURL redirect_url;
  // The ID of the BNPL partner the user is trying to retrieve the VCN from.
  std::string issuer_id;
};

// Information retrieved from a BNPL FetchVcnRequest.
struct BnplFetchVcnResponseDetails {
  BnplFetchVcnResponseDetails();
  BnplFetchVcnResponseDetails(const BnplFetchVcnResponseDetails& other);
  BnplFetchVcnResponseDetails(BnplFetchVcnResponseDetails&&);
  BnplFetchVcnResponseDetails& operator=(
      const BnplFetchVcnResponseDetails& other);
  BnplFetchVcnResponseDetails& operator=(BnplFetchVcnResponseDetails&&);
  ~BnplFetchVcnResponseDetails();

  std::string pan;
  std::string cvv;
  // The expiration month of the card. It falls in between 1 - 12.
  std::string expiration_month;
  // The four-digit expiration year of the card.
  std::string expiration_year;
  std::string cardholder_name;
};

// A collection of information required to fetch the BNPL redirect URL details.
struct GetBnplPaymentInstrumentForFetchingUrlRequestDetails {
  GetBnplPaymentInstrumentForFetchingUrlRequestDetails();
  GetBnplPaymentInstrumentForFetchingUrlRequestDetails(
      const GetBnplPaymentInstrumentForFetchingUrlRequestDetails& other);
  GetBnplPaymentInstrumentForFetchingUrlRequestDetails& operator=(
      const GetBnplPaymentInstrumentForFetchingUrlRequestDetails& other);
  GetBnplPaymentInstrumentForFetchingUrlRequestDetails(
      GetBnplPaymentInstrumentForFetchingUrlRequestDetails&&);
  GetBnplPaymentInstrumentForFetchingUrlRequestDetails& operator=(
      GetBnplPaymentInstrumentForFetchingUrlRequestDetails&&);
  ~GetBnplPaymentInstrumentForFetchingUrlRequestDetails();

  // The number for the Google Payments account this request is sent to.
  int64_t billing_customer_number = 0;
  // The instrument ID is used by the server to identify a specific BNPL issuer.
  std::string instrument_id;
  // The fingerprint data for the user and the device.
  std::string risk_data;
  // The merchant domain (including the scheme).
  GURL merchant_domain;
  // The total purchase amount (in micros) from the merchant checkout page.
  int64_t total_amount = 0;
  // Currency of the amount represented by a three-letter currency code.
  std::string currency;
};

// Information retrieved from a BNPL FetchUrlRequest.
struct BnplFetchUrlResponseDetails {
  BnplFetchUrlResponseDetails();
  BnplFetchUrlResponseDetails(const BnplFetchUrlResponseDetails& other);
  BnplFetchUrlResponseDetails(BnplFetchUrlResponseDetails&&);
  BnplFetchUrlResponseDetails& operator=(
      const BnplFetchUrlResponseDetails& other);
  BnplFetchUrlResponseDetails& operator=(BnplFetchUrlResponseDetails&&);
  ~BnplFetchUrlResponseDetails();

  // The URL used to redirect the user to the partner website.
  GURL redirect_url;
  // The prefix of the URL the partner redirects the user to after finishing the
  // BNPL flow successfully on the partner website.
  GURL success_url_prefix;
  // The prefix of the URL the partner redirects the user to after failing to
  // finish the BNPL flow on the partner website.
  GURL failure_url_prefix;
  // An opaque token used to chain consecutive payments requests together.
  // Client should not update or modify this token.
  std::string context_token;
};

// A collection of information required to fetch details for creating an update
// payment instrument request.
struct GetDetailsForUpdateBnplPaymentInstrumentRequestDetails {
  GetDetailsForUpdateBnplPaymentInstrumentRequestDetails();
  GetDetailsForUpdateBnplPaymentInstrumentRequestDetails(
      const GetDetailsForUpdateBnplPaymentInstrumentRequestDetails& other);
  GetDetailsForUpdateBnplPaymentInstrumentRequestDetails& operator=(
      const GetDetailsForUpdateBnplPaymentInstrumentRequestDetails& other);
  GetDetailsForUpdateBnplPaymentInstrumentRequestDetails(
      GetDetailsForUpdateBnplPaymentInstrumentRequestDetails&&);
  GetDetailsForUpdateBnplPaymentInstrumentRequestDetails& operator=(
      GetDetailsForUpdateBnplPaymentInstrumentRequestDetails&&);
  ~GetDetailsForUpdateBnplPaymentInstrumentRequestDetails();

  enum class GetDetailsForUpdateBnplPaymentInstrumentType {
    // Type unknown.
    kUnknown = 0,

    // The user needs to accept the ToS for this instrument.
    kGetDetailsForAcceptTos = 1,

    kMaxValue = kGetDetailsForAcceptTos
  };

  // `app_locale` is the Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  // The billing customer number for the account this request is sent to.
  int64_t billing_customer_number = 0;
  // A vector of signals used to share client behavior with the Payments
  // server.
  std::vector<ClientBehaviorConstants> client_behavior_signals;
  // The platform identifier for the instrument being updated.
  std::string instrument_id;
  // The type of the GetDetailsForUpdateBnplPaymentInstrument request.
  GetDetailsForUpdateBnplPaymentInstrumentType type =
      GetDetailsForUpdateBnplPaymentInstrumentType::kUnknown;
  // The BNPL issuer ID this request is being sent for.
  std::string issuer_id;
};

// Information required to make a GetDetailsForUpdateCard request.
struct GetDetailsForUpdateCardRequestDetails {
  GetDetailsForUpdateCardRequestDetails();
  GetDetailsForUpdateCardRequestDetails(
      const GetDetailsForUpdateCardRequestDetails& other);
  GetDetailsForUpdateCardRequestDetails& operator=(
      const GetDetailsForUpdateCardRequestDetails& other);
  GetDetailsForUpdateCardRequestDetails(
      GetDetailsForUpdateCardRequestDetails&&);
  GetDetailsForUpdateCardRequestDetails& operator=(
      GetDetailsForUpdateCardRequestDetails&&);
  ~GetDetailsForUpdateCardRequestDetails();

  // The Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  // The billing customer number for the account this request is sent to.
  int64_t billing_customer_number = 0;
  // The platform identifier for the instrument being updated.
  int64_t instrument_id = 0;
};

// A collection of information required to create an update BNPL payment
// instrument request.
struct UpdateBnplPaymentInstrumentRequestDetails {
  UpdateBnplPaymentInstrumentRequestDetails();
  UpdateBnplPaymentInstrumentRequestDetails(
      const UpdateBnplPaymentInstrumentRequestDetails& other);
  UpdateBnplPaymentInstrumentRequestDetails& operator=(
      const UpdateBnplPaymentInstrumentRequestDetails& other);
  UpdateBnplPaymentInstrumentRequestDetails(
      UpdateBnplPaymentInstrumentRequestDetails&&);
  UpdateBnplPaymentInstrumentRequestDetails& operator=(
      UpdateBnplPaymentInstrumentRequestDetails&&);
  ~UpdateBnplPaymentInstrumentRequestDetails();

  enum class UpdateBnplPaymentInstrumentType {
    // Type unknown.
    kUnknown = 0,

    // The user has accepted the ToS, prompting this instrument update.
    kAcceptTos = 1,

    kMaxValue = kAcceptTos
  };

  // `app_locale` is the Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  // The billing customer number for the account this request is sent to.
  int64_t billing_customer_number = 0;
  // The ID of the BNPL partner to be linked. i.e. Affirm
  std::string issuer_id;
  // The platform identifier for the instrument being updated.
  std::string instrument_id;
  // An opaque token used to chain consecutive payments requests together.
  std::string context_token;
  // Client encoded risk data.
  std::string risk_data;
  // The type of the UpdateBnplPaymentInstrument request.
  UpdateBnplPaymentInstrumentType type =
      UpdateBnplPaymentInstrumentType::kUnknown;
};

// Information required to make an UpdateCard request.
struct UpdateCardRequestDetails {
  UpdateCardRequestDetails();
  UpdateCardRequestDetails(const UpdateCardRequestDetails& other);
  UpdateCardRequestDetails& operator=(const UpdateCardRequestDetails& other);
  UpdateCardRequestDetails(UpdateCardRequestDetails&&);
  UpdateCardRequestDetails& operator=(UpdateCardRequestDetails&&);
  ~UpdateCardRequestDetails();

  // The Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  // The billing customer number for the account this request is sent to.
  int64_t billing_customer_number = 0;
  // The platform identifier for the instrument being updated.
  int64_t instrument_id = 0;
  // The cardholder name provided by the user to update.
  std::u16string cardholder_name;
  // The CVC entered by the user to verify and update the card.
  std::u16string cvc;
  // An opaque token returned by the preflight request chaining this update.
  std::string context_token;
  // Client encoded risk data.
  std::string risk_data;
};

// Information required to make a GetWalletReminderNotice request.
struct GetWalletReminderNoticeRequestDetails {
  GetWalletReminderNoticeRequestDetails();
  GetWalletReminderNoticeRequestDetails(
      const GetWalletReminderNoticeRequestDetails& other);
  GetWalletReminderNoticeRequestDetails& operator=(
      const GetWalletReminderNoticeRequestDetails& other);
  GetWalletReminderNoticeRequestDetails(
      GetWalletReminderNoticeRequestDetails&&);
  GetWalletReminderNoticeRequestDetails& operator=(
      GetWalletReminderNoticeRequestDetails&&);
  ~GetWalletReminderNoticeRequestDetails();

  // `app_locale` is the Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  // The billing customer number for the account this request is sent to.
  int64_t billing_customer_number = 0;
  // The billable service number defined to distinguish this request.
  int billable_service_number = 0;
};

// Information retrieved from a GetWalletReminderNotice request.
struct GetWalletReminderNoticeResponseDetails {
  GetWalletReminderNoticeResponseDetails();
  GetWalletReminderNoticeResponseDetails(
      const GetWalletReminderNoticeResponseDetails& other);
  GetWalletReminderNoticeResponseDetails& operator=(
      const GetWalletReminderNoticeResponseDetails& other);
  GetWalletReminderNoticeResponseDetails(
      GetWalletReminderNoticeResponseDetails&&);
  GetWalletReminderNoticeResponseDetails& operator=(
      GetWalletReminderNoticeResponseDetails&&);
  ~GetWalletReminderNoticeResponseDetails();

  // Used to show the legal message.
  LegalMessageLines legal_message_lines;
  // An opaque token that will be sent back to the Payments server after the
  // user is shown the reminder.
  std::string acknowledgement_token;
  // Used to track if the user has already been shown the reminder.
  bool has_user_been_shown_reminder = false;
};

// Information required to make a RecordLegalReminderAcknowledgment request.
struct RecordLegalReminderAcknowledgmentRequestDetails {
  RecordLegalReminderAcknowledgmentRequestDetails();
  RecordLegalReminderAcknowledgmentRequestDetails(
      const RecordLegalReminderAcknowledgmentRequestDetails& other);
  RecordLegalReminderAcknowledgmentRequestDetails& operator=(
      const RecordLegalReminderAcknowledgmentRequestDetails& other);
  RecordLegalReminderAcknowledgmentRequestDetails(
      RecordLegalReminderAcknowledgmentRequestDetails&&);
  RecordLegalReminderAcknowledgmentRequestDetails& operator=(
      RecordLegalReminderAcknowledgmentRequestDetails&&);
  ~RecordLegalReminderAcknowledgmentRequestDetails();

  // Represents the feature recording the legal reminder acknowledgment. It
  // should stay consistent with the same enum in Google Payments server code.
  enum class FlowType {
    // Unknown (should not be used).
    kUnknown = 0,
    // The legal reminder flow was triggered by using a server card.
    kChromeDownstream = 1,
    // The legal reminder flow was triggered by using a Wallet pass.
    kWalletPass = 2,
    kMaxValue = kWalletPass,
  };

  // `app_locale` is the Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
  // The billing customer number for the account this request is sent to.
  int64_t billing_customer_number = 0;
  // The billable service number defined to distinguish this request.
  int billable_service_number = 0;
  // An opaque token that will be sent back to the Payments server after the
  // user is shown the reminder.
  std::string legal_message_token;
  // Represents the feature recording the legal reminder acknowledgment.
  FlowType flow_type = FlowType::kUnknown;
};

// Details for a request to retrieve the card credentials that Google Payments
// associated with an opaque token.
struct GetDataForAgentRequestDetails {
  GetDataForAgentRequestDetails();
  GetDataForAgentRequestDetails(const GetDataForAgentRequestDetails& other);
  GetDataForAgentRequestDetails& operator=(
      const GetDataForAgentRequestDetails& other);
  GetDataForAgentRequestDetails(GetDataForAgentRequestDetails&&);
  GetDataForAgentRequestDetails& operator=(GetDataForAgentRequestDetails&&);
  ~GetDataForAgentRequestDetails();

  // The single-use opaque token issued by Google Payments. Chrome must not
  // interpret or modify it.
  std::string opaque_token;
  // The Chrome locale.
  base::i18n::LanguageTag app_locale = base::i18n::GetKnownLanguageTag("und");
};

// The card credentials returned by a GetDataForAgent request.
struct GetDataForAgentResponseDetails {
  GetDataForAgentResponseDetails();
  GetDataForAgentResponseDetails(const GetDataForAgentResponseDetails& other);
  GetDataForAgentResponseDetails& operator=(
      const GetDataForAgentResponseDetails& other);
  GetDataForAgentResponseDetails(GetDataForAgentResponseDetails&&);
  GetDataForAgentResponseDetails& operator=(GetDataForAgentResponseDetails&&);
  ~GetDataForAgentResponseDetails();

  std::string card_number;
  // May be empty because Google Payments does not have a CVC for every card.
  std::string cvc;
  // The expiration month (1-12).
  int expiration_month = 0;
  // The four-digit expiration year.
  int expiration_year = 0;
};

}  // namespace autofill::payments

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_PAYMENTS_PAYMENTS_REQUEST_DETAILS_H_
