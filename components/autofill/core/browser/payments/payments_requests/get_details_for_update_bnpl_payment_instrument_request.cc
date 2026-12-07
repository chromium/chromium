// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/payments_requests/get_details_for_update_bnpl_payment_instrument_request.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_request_details.h"
#include "components/autofill/core/browser/payments/payments_requests/payments_request.h"

namespace autofill::payments {

namespace {
const char kGetDetailsForUpdateBnplPaymentInstrumentRequestPath[] =
    "payments/apis/chromepaymentsservice/getdetailsforupdatepaymentinstrument";
}  // namespace

GetDetailsForUpdateBnplPaymentInstrumentRequest::
    GetDetailsForUpdateBnplPaymentInstrumentRequest(
        GetDetailsForUpdateBnplPaymentInstrumentRequestDetails request_details,
        bool full_sync_enabled,
        base::OnceCallback<void(PaymentsAutofillClient::PaymentsRpcResult,
                                std::string context_token,
                                LegalMessageLines)> callback)
    : request_details_(std::move(request_details)),
      full_sync_enabled_(full_sync_enabled),
      callback_(std::move(callback)) {}

GetDetailsForUpdateBnplPaymentInstrumentRequest::
    ~GetDetailsForUpdateBnplPaymentInstrumentRequest() = default;

std::string
GetDetailsForUpdateBnplPaymentInstrumentRequest::GetRequestUrlPath() {
  return kGetDetailsForUpdateBnplPaymentInstrumentRequestPath;
}

std::string
GetDetailsForUpdateBnplPaymentInstrumentRequest::GetRequestContentType() {
  return "application/json";
}

std::string
GetDetailsForUpdateBnplPaymentInstrumentRequest::GetRequestContent() {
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

  base::DictValue chrome_user_context = BuildChromeUserContext(
      request_details_.client_behavior_signals, full_sync_enabled_);
  request_dict.Set("chrome_user_context", std::move(chrome_user_context));

  request_dict.Set("instrument_id", request_details_.instrument_id);

  auto buy_now_pay_later_info =
      base::DictValue()
          .Set("type", std::to_underlying(request_details_.type))
          .Set("issuer_id", std::move(request_details_.issuer_id));
  request_dict.Set("buy_now_pay_later_info", std::move(buy_now_pay_later_info));

  return base::WriteJson(request_dict).value();
}

void GetDetailsForUpdateBnplPaymentInstrumentRequest::ParseResponse(
    const base::DictValue& response) {
  if (std::optional<std::string_view> context_token =
          response.FindStr("context_token")) {
    context_token_ = *context_token;
  }

  if (const base::DictValue* buy_now_pay_later_details_value =
          response.FindDict("buy_now_pay_later_details")) {
    if (const base::DictValue* legal_message_value =
            buy_now_pay_later_details_value->FindDict("legal_message")) {
      LegalMessageLine::Parse(*legal_message_value, &legal_message_,
                              /*escape_apostrophes=*/true);
    }
  }
}

bool GetDetailsForUpdateBnplPaymentInstrumentRequest::IsResponseComplete() {
  return !context_token_.empty() && !legal_message_.empty();
}

void GetDetailsForUpdateBnplPaymentInstrumentRequest::RespondToDelegate(
    PaymentsAutofillClient::PaymentsRpcResult result) {
  std::move(callback_).Run(result, std::move(context_token_),
                           std::move(legal_message_));
}

}  // namespace autofill::payments
