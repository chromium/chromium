// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/payments_requests/opt_change_request.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_request_details.h"
#include "components/autofill/core/browser/payments/payments_requests/payments_request.h"

namespace autofill::payments {

namespace {
const char kOptChangeRequestPath[] =
    "payments/apis/chromepaymentsservice/updateautofilluserpreference";
}  // namespace

OptChangeRequest::OptChangeRequest(
    const OptChangeRequestDetails& request_details,
    base::OnceCallback<void(PaymentsAutofillClient::PaymentsRpcResult,
                            OptChangeResponseDetails&)> callback,
    const bool full_sync_enabled)
    : request_details_(request_details),
      callback_(std::move(callback)),
      full_sync_enabled_(full_sync_enabled) {}

OptChangeRequest::~OptChangeRequest() = default;

std::string OptChangeRequest::GetRequestUrlPath() {
  return kOptChangeRequestPath;
}

std::string OptChangeRequest::GetRequestContentType() {
  return "application/json";
}

std::string OptChangeRequest::GetRequestContent() {
  base::DictValue request_dict;
  base::DictValue context;
  context.Set("language_code", request_details_.app_locale.tag_string());
  context.Set("billable_service", kUnmaskPaymentMethodBillableServiceNumber);
  request_dict.Set("context", std::move(context));

  request_dict.Set("chrome_user_context",
                   BuildChromeUserContext(/*client_behavior_signals=*/{},
                                          full_sync_enabled_));

  std::string reason;
  switch (request_details_.reason) {
    case OptChangeRequestDetails::Reason::kEnableFidoAuth:
      reason = "ENABLE_FIDO_AUTH";
      break;
    case OptChangeRequestDetails::Reason::kDisableFidoAuth:
      reason = "DISABLE_FIDO_AUTH";
      break;
    case OptChangeRequestDetails::Reason::kAddCardForFidoAuth:
      reason = "ADD_CARD_FOR_FIDO_AUTH";
      break;
    case OptChangeRequestDetails::Reason::kForceDisableMandatoryReauth:
      reason = "FORCE_DISABLE_MANDATORY_REAUTH";
      break;
    default:
      NOTREACHED();
  }
  request_dict.Set("reason", std::move(reason));

  if (request_details_.fido_authenticator_response.has_value()) {
    base::DictValue fido_authentication_info;

    fido_authentication_info.Set(
        "fido_authenticator_response",
        std::move(request_details_.fido_authenticator_response.value()));

    if (!request_details_.card_authorization_token.empty()) {
      fido_authentication_info.Set("card_authorization_token",
                                   request_details_.card_authorization_token);
    }

    request_dict.Set("fido_authentication_info",
                     std::move(fido_authentication_info));
  }

  std::string request_content = base::WriteJson(request_dict).value_or("");
  DVLOG(3) << "updateautofilluserpreference request body: " << request_content;
  return request_content;
}

void OptChangeRequest::ParseResponse(const base::DictValue& response) {
  const auto* fido_authentication_info =
      response.FindDict("fido_authentication_info");
  if (!fido_authentication_info)
    return;

  std::optional<std::string_view> user_status =
      fido_authentication_info->FindStr("user_status");
  if (user_status && *user_status != "UNKNOWN_USER_STATUS")
    response_details_.user_is_opted_in = (*user_status == "FIDO_AUTH_ENABLED");

  const auto* fido_creation_options =
      fido_authentication_info->FindDict("fido_creation_options");
  if (fido_creation_options)
    response_details_.fido_creation_options = fido_creation_options->Clone();

  const auto* fido_request_options =
      fido_authentication_info->FindDict("fido_request_options");
  if (fido_request_options)
    response_details_.fido_request_options = fido_request_options->Clone();
}

bool OptChangeRequest::IsResponseComplete() {
  return response_details_.user_is_opted_in.has_value();
}

void OptChangeRequest::RespondToDelegate(
    PaymentsAutofillClient::PaymentsRpcResult result) {
  std::move(callback_).Run(result, response_details_);
}

}  // namespace autofill::payments
