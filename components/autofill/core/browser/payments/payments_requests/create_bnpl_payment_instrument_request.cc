// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/payments_requests/create_bnpl_payment_instrument_request.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_request_details.h"
#include "components/autofill/core/browser/payments/payments_requests/payments_request.h"

namespace autofill::payments {

namespace {
const char kCreateBnplPaymentInstrumentRequestPath[] =
    "payments/apis-secure/chromepaymentsservice/createpaymentinstrument";
}  // namespace

CreateBnplPaymentInstrumentRequest::CreateBnplPaymentInstrumentRequest(
    CreateBnplPaymentInstrumentRequestDetails request_details,
    bool full_sync_enabled,
    base::OnceCallback<void(PaymentsAutofillClient::PaymentsRpcResult,
                            std::string instrument_id)> callback)
    : request_details_(request_details),
      full_sync_enabled_(full_sync_enabled),
      callback_(std::move(callback)) {}

CreateBnplPaymentInstrumentRequest::~CreateBnplPaymentInstrumentRequest() =
    default;

std::string CreateBnplPaymentInstrumentRequest::GetRequestUrlPath() {
  return kCreateBnplPaymentInstrumentRequestPath;
}

std::string CreateBnplPaymentInstrumentRequest::GetRequestContentType() {
  return "application/json";
}

std::string CreateBnplPaymentInstrumentRequest::GetRequestContent() {
  base::DictValue request_dict;
  base::DictValue context;
  context.Set("language_code", request_details_.app_locale.tag_string());
  context.Set("billable_service", kUploadPaymentMethodBillableServiceNumber);
  if (request_details_.billing_customer_number != 0) {
    context.Set("customer_context",
                BuildCustomerContextDictionary(
                    request_details_.billing_customer_number));
  }
  request_dict.Set("context", std::move(context));
  request_dict.Set("chrome_user_context",
                   BuildChromeUserContext(/*client_behavior_signals=*/{},
                                          full_sync_enabled_));

  base::DictValue buy_now_pay_later_info;
  buy_now_pay_later_info.Set("issuer_id", request_details_.issuer_id);
  request_dict.Set("buy_now_pay_later_info", std::move(buy_now_pay_later_info));

  request_dict.Set("context_token", request_details_.context_token);
  request_dict.Set("risk_data_encoded",
                   BuildRiskDictionary(request_details_.risk_data));

  return base::WriteJson(request_dict).value();
}

void CreateBnplPaymentInstrumentRequest::ParseResponse(
    const base::DictValue& response) {
  if (const base::DictValue* buy_now_pay_later_info =
          response.FindDict("buy_now_pay_later_info")) {
    if (std::optional<std::string_view> instrument_id =
            buy_now_pay_later_info->FindStr("instrument_id")) {
      instrument_id_ = *instrument_id;
    }
  }
}

bool CreateBnplPaymentInstrumentRequest::IsResponseComplete() {
  return !instrument_id_.empty();
}

void CreateBnplPaymentInstrumentRequest::RespondToDelegate(
    PaymentsAutofillClient::PaymentsRpcResult result) {
  std::move(callback_).Run(result, std::move(instrument_id_));
}

}  // namespace autofill::payments
