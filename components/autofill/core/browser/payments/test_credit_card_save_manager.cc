// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/test_credit_card_save_manager.h"

#include <optional>

#include "components/autofill/core/browser/payments/test_payments_network_interface.h"

namespace autofill {

TestCreditCardSaveManager::TestCreditCardSaveManager(AutofillClient* client)
    : CreditCardSaveManager(client) {}

TestCreditCardSaveManager::~TestCreditCardSaveManager() = default;

bool TestCreditCardSaveManager::IsCreditCardUploadEnabled() {
  return credit_card_upload_enabled_;
}

void TestCreditCardSaveManager::SetCreditCardUploadEnabled(
    bool credit_card_upload_enabled) {
  credit_card_upload_enabled_ = credit_card_upload_enabled;
}

bool TestCreditCardSaveManager::CreditCardWasUploaded() {
  return credit_card_was_uploaded_;
}

bool TestCreditCardSaveManager::CvcLocalSaveStarted() {
  return cvc_local_save_started_;
}

bool TestCreditCardSaveManager::AttemptToOfferCvcLocalSave(
    const CreditCard& card) {
  cvc_local_save_started_ = true;
  return CreditCardSaveManager::AttemptToOfferCvcLocalSave(card);
}

bool TestCreditCardSaveManager::CvcUploadSaveStarted() {
  return cvc_upload_save_started_;
}

bool TestCreditCardSaveManager::AttemptToOfferCvcUploadSave(
    const CreditCard& card) {
  cvc_upload_save_started_ = true;
  return CreditCardSaveManager::AttemptToOfferCvcUploadSave(card);
}

bool TestCreditCardSaveManager::CardLocalSaveStarted() {
  return card_local_save_started_;
}

bool TestCreditCardSaveManager::AttemptToOfferCardLocalSave(
    const CreditCard& card,
    mojom::SubmissionSource submission_source) {
  card_local_save_started_ = true;
  return CreditCardSaveManager::AttemptToOfferCardLocalSave(card,
                                                            submission_source);
}

void TestCreditCardSaveManager::set_show_save_prompt(bool show_save_prompt) {
  show_save_prompt_ = show_save_prompt;
}

void TestCreditCardSaveManager::set_upload_request_card_number(
    const std::u16string& credit_card_number) {
  upload_request_.card.SetNumber(credit_card_number);
}

void TestCreditCardSaveManager::set_upload_request_card(
    const CreditCard& card) {
  upload_request_.card = std::move(card);
}

payments::UploadCardRequestDetails*
TestCreditCardSaveManager::upload_request() {
  return &upload_request_;
}

payments::UpdateCardRequestDetails*
TestCreditCardSaveManager::update_card_request_details() {
  return &update_card_request_details_;
}

bool TestCreditCardSaveManager::should_request_expiration_date_from_user() {
  return should_request_expiration_date_from_user_;
}

bool TestCreditCardSaveManager::should_request_name_from_user() {
  return should_request_name_from_user_;
}

void TestCreditCardSaveManager::InitVirtualCardEnroll(
    const CreditCard& credit_card,
    std::optional<payments::GetDetailsForEnrollmentResponseDetails>
        get_details_for_enrollment_response_details) {
  CreditCardSaveManager::InitVirtualCardEnroll(
      credit_card, std::move(get_details_for_enrollment_response_details));
}

void TestCreditCardSaveManager::OnDidUploadCard(
    payments::PaymentsAutofillClient::PaymentsRpcResult result,
    const payments::UploadCardResponseDetails& upload_card_response_details) {
  credit_card_was_uploaded_ = true;
  CreditCardSaveManager::OnDidUploadCard(result, upload_card_response_details);
}

}  // namespace autofill
