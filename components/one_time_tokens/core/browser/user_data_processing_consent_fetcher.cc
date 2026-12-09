// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/one_time_tokens/core/browser/user_data_processing_consent_fetcher.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "components/one_time_tokens/core/browser/fetch_user_data_processing_consent_response.pb.h"
#include "components/one_time_tokens/core/browser/one_time_token_log_sink.h"
#include "components/one_time_tokens/core/browser/one_time_token_service_constants.h"
#include "components/one_time_tokens/core/common/one_time_token_features.h"
#include "components/one_time_tokens/core/common/one_time_token_switches.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_access_token_fetcher.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

namespace one_time_tokens {

namespace {

namespace proto = ::google::internal::chrome::passwords::onetimetoken::v1;

ConsentState MapConsentState(proto::UserDataProcessingConsentState state) {
  switch (state) {
    case proto::USER_DATA_PROCESSING_CONSENT_STATE_UNDEFINED:
      return ConsentState::kUndefined;
    case proto::USER_DATA_PROCESSING_CONSENT_STATE_UNKNOWN:
      return ConsentState::kUnknown;
    case proto::USER_DATA_PROCESSING_CONSENT_STATE_ENABLED:
      return ConsentState::kEnabled;
    case proto::USER_DATA_PROCESSING_CONSENT_STATE_DISABLED:
      return ConsentState::kDisabled;
    default:
      return ConsentState::kUnknown;
  }
}

std::optional<UserDataProcessingConsentStates> ParseResponse(
    const std::string& response_body) {
  proto::FetchUserDataProcessingConsentResponse response;
  if (!response.ParseFromString(response_body)) {
    return std::nullopt;
  }
  return UserDataProcessingConsentStates{
      .comms_apps = MapConsentState(response.comms_apps()),
      .google_apps = MapConsentState(response.google_apps()),
  };
}

constexpr std::string_view kSuccessHistogram =
    "OneTimeTokens.Backend.FetchUserDataProcessingConsent.Success";

void RecordHttpResponseOrErrorCode(int response_or_error_code) {
  base::UmaHistogramSparse(
      "OneTimeTokens.Backend.FetchUserDataProcessingConsent."
      "HttpResponseOrErrorCode",
      response_or_error_code);
}

}  // namespace

UserDataProcessingConsentFetcher::UserDataProcessingConsentFetcher(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::IdentityManager& identity_manager,
    OneTimeTokenLogSink* log_sink)
    : url_loader_factory_(std::move(url_loader_factory)),
      identity_manager_(identity_manager),
      log_sink_(log_sink) {}

UserDataProcessingConsentFetcher::~UserDataProcessingConsentFetcher() = default;

void UserDataProcessingConsentFetcher::Start(Callback callback) {
  DCHECK(!callback_);
  LOG_OTT(log_sink_) << "Starting UserDataProcessingConsentFetcher";
  fetch_start_time_ = base::TimeTicks::Now();
  callback_ = std::move(callback);
  StartAccessTokenFetch();
}

void UserDataProcessingConsentFetcher::StartAccessTokenFetch() {
  access_token_fetcher_ =
      std::make_unique<signin::PrimaryAccountAccessTokenFetcher>(
          signin::OAuthConsumerId::kOneTimeTokenService, &*identity_manager_,
          base::BindOnce(
              &UserDataProcessingConsentFetcher::OnAccessTokenFetched,
              weakptr_factory_.GetWeakPtr(), base::TimeTicks::Now()),
          signin::PrimaryAccountAccessTokenFetcher::Mode::kWaitUntilAvailable,
          signin::ConsentLevel::kSignin);
}

void UserDataProcessingConsentFetcher::OnAccessTokenFetched(
    base::TimeTicks auth_start_time,
    GoogleServiceAuthError error,
    signin::AccessTokenInfo info) {
  base::UmaHistogramTimes(
      "OneTimeTokens.Backend.FetchUserDataProcessingConsent.AuthLatency",
      base::TimeTicks::Now() - auth_start_time);
  access_token_fetcher_.reset();
  if (error.state() == GoogleServiceAuthError::NONE) {
    LOG_OTT(log_sink_) << "Access token fetched successfully.";
    StartNetworkRequest(std::move(info));
    return;
  }
  LOG_OTT(log_sink_) << "Failed to fetch access token: " << error.ToString();
  CompleteWithError(UserDataProcessingConsentFetcherErrorCode::kAuthError);
}

void UserDataProcessingConsentFetcher::StartNetworkRequest(
    signin::AccessTokenInfo info) {
  auto resource_request = std::make_unique<network::ResourceRequest>();

  GURL url = GetOneTimeTokenServiceUrl(
      "v1/onetimetokens:fetchUserDataProcessingConsent");

  url = net::AppendQueryParameter(url, "alt", "proto");

  LOG_OTT(log_sink_) << "Sending consent request to: " << url.spec();

  resource_request->url = url;
  resource_request->method = "GET";
  resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  resource_request->headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                                      "Bearer " + info.token);
  resource_request->headers.SetHeader(net::HttpRequestHeaders::kAccept,
                                      "application/x-protobuf");
  // Set user-facing criticality header.
  resource_request->headers.SetHeader(
      kOneTimeTokenServiceCriticalityHeaderName,
      kOneTimeTokenServiceCriticalityHeaderValue);

  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation("fetch_user_data_processing_consent",
                                          R"(
        semantics {
          sender: "Gmail OTP filling by Gemini Live in Chrome."
          description:
            "Fetches the user's consent state to determine if Gemini Live is "
            "allowed to retrieve and fill One-Time Passwords (OTPs) from the "
            "user's Gmail."
          trigger:
            "When a one-time password (OTP) input field is detected on a "
            "form, and Chrome needs to verify if the user has consented to "
            "OTP data processing."
          data:
            "An OAuth2 access token used to authenticate the request. No other "
            "user data is sent."
          destination: GOOGLE_OWNED_SERVICE
          api_service_name: "onetimetoken.pa.googleapis.com"
          last_reviewed: "2026-08-04"
          internal {
            contacts {
              owners: "//components/one_time_tokens/OWNERS"
            }
          }
          user_data {
            type: ACCESS_TOKEN
          }
        }
        policy {
          cookies_allowed: NO
          setting:
            "This feature can be disabled by turning off Gemini in "
            "chrome://settings/ai/gemini."
          chrome_policy {
            GeminiActOnWebSettings {
              GeminiActOnWebSettings: 1
            }
          }
        })");

  simple_url_loader_ = network::SimpleURLLoader::Create(
      std::move(resource_request), traffic_annotation);

  simple_url_loader_->SetTimeoutDuration(
      features::kUserDataProcessingConsentFetchTimeoutParam.Get());
  simple_url_loader_->SetRetryOptions(
      2, network::SimpleURLLoader::RETRY_ON_NETWORK_CHANGE |
             network::SimpleURLLoader::RETRY_ON_5XX);

  simple_url_loader_->DownloadToString(
      url_loader_factory_.get(),
      base::BindOnce(&UserDataProcessingConsentFetcher::OnResponseBytesReceived,
                     weakptr_factory_.GetWeakPtr(), base::TimeTicks::Now()),
      network::SimpleURLLoader::kMaxBoundedStringDownloadSize);
}

void UserDataProcessingConsentFetcher::OnResponseBytesReceived(
    base::TimeTicks network_request_start_time,
    std::optional<std::string> response_body) {
  base::UmaHistogramTimes(
      "OneTimeTokens.Backend.FetchUserDataProcessingConsent.NetworkLatency",
      base::TimeTicks::Now() - network_request_start_time);

  const int net_error = simple_url_loader_->NetError();
  std::optional<int> response_code;
  if (simple_url_loader_->ResponseInfo() &&
      simple_url_loader_->ResponseInfo()->headers) {
    response_code =
        simple_url_loader_->ResponseInfo()->headers->response_code();
  }
  simple_url_loader_.reset();

  // Happy path: network succeeded with HTTP 200 and a response body.
  if (net_error == net::OK && response_code == net::HTTP_OK &&
      response_body.has_value()) {
    RecordHttpResponseOrErrorCode(net::HTTP_OK);
    if (std::optional<UserDataProcessingConsentStates> states =
            ParseResponse(*response_body)) {
      LOG_OTT(log_sink_) << "Consent request succeeded.";
      CompleteWithSuccess(std::move(*states));
    } else {
      LOG_OTT(log_sink_) << "Consent request failed: Invalid response body.";
      CompleteWithError(
          UserDataProcessingConsentFetcherErrorCode::kResponseParseError);
    }
    return;
  }

  HandleFailedResponse(net_error, response_code);
}

void UserDataProcessingConsentFetcher::HandleFailedResponse(
    int net_error,
    std::optional<int> response_code) {
  // Non-2xx HTTP responses fail with `ERR_HTTP_RESPONSE_CODE_FAILURE`, with the
  // status code available in `response_code`.
  if (net_error == net::ERR_HTTP_RESPONSE_CODE_FAILURE &&
      response_code.has_value()) {
    RecordHttpResponseOrErrorCode(*response_code);
    LOG_OTT(log_sink_) << "Consent request failed. Response code: "
                       << *response_code;
    CompleteWithError(UserDataProcessingConsentFetcherErrorCode::kHttpError);
    return;
  }

  if (net_error != net::OK) {
    RecordHttpResponseOrErrorCode(net_error);
    LOG_OTT(log_sink_) << "Consent request failed with net error: "
                       << net::ErrorToShortString(net_error);
    CompleteWithError(UserDataProcessingConsentFetcherErrorCode::kNetworkError);
    return;
  }

  // Unexpected non-200 2xx status (e.g. 204 No Content).
  if (response_code.has_value() && *response_code != net::HTTP_OK) {
    RecordHttpResponseOrErrorCode(*response_code);
    LOG_OTT(log_sink_) << "Consent request failed. Response code: "
                       << *response_code;
    CompleteWithError(UserDataProcessingConsentFetcherErrorCode::kHttpError);
    return;
  }

  RecordHttpResponseOrErrorCode(response_code.value_or(net::ERR_FAILED));
  LOG_OTT(log_sink_) << "Consent request failed: Missing response headers or "
                        "body.";
  CompleteWithError(UserDataProcessingConsentFetcherErrorCode::kNetworkError);
}

void UserDataProcessingConsentFetcher::CompleteWithSuccess(
    UserDataProcessingConsentStates states) {
  CHECK(!fetch_start_time_.is_null());
  base::UmaHistogramBoolean(kSuccessHistogram, true);
  base::UmaHistogramTimes(
      "OneTimeTokens.Backend.FetchUserDataProcessingConsent.SuccessLatency",
      base::TimeTicks::Now() - fetch_start_time_);
  std::move(callback_).Run(std::move(states));
}

void UserDataProcessingConsentFetcher::CompleteWithError(
    UserDataProcessingConsentFetcherErrorCode error_code) {
  CHECK(!fetch_start_time_.is_null());
  base::UmaHistogramBoolean(kSuccessHistogram, false);
  base::UmaHistogramTimes(
      "OneTimeTokens.Backend.FetchUserDataProcessingConsent.ErrorLatency",
      base::TimeTicks::Now() - fetch_start_time_);
  base::UmaHistogramEnumeration(
      "OneTimeTokens.Backend.FetchUserDataProcessingConsent.ErrorCode",
      error_code);
  std::move(callback_).Run(std::nullopt);
}

}  // namespace one_time_tokens
