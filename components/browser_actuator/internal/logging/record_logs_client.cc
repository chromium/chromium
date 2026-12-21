// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_actuator/internal/logging/record_logs_client.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "components/browser_actuator/internal/features.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_access_token_fetcher.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/is_potentially_trustworthy.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "url/gurl.h"

namespace browser_actuator {

namespace {

constexpr int kMax5xxRetries = 3;

void RecordDropReason(FlowLoggingDropReason reason) {
  base::UmaHistogramEnumeration("Browser.Actuator.FlowLogging.DropReason",
                                reason);
}

}  // namespace

net::NetworkTrafficAnnotationTag GetFlowLoggingTrafficAnnotation() {
  return net::DefineNetworkTrafficAnnotation("browser_actuator_flow_logging",
                                             R"(
    semantics {
      sender: "Browser Actuator Flow Logging"
      description:
        "Uploads per-task execution flow telemetry (step types, timings, and "
        "non-content metadata) from Chrome to Google servers for browser "
        "actuation reliability and latency monitoring."
      trigger:
        "Triggered during a user-initiated, explicitly opted-in automated "
        "browser actuation task when recorded flow steps are flushed (for "
        "example, on pause, step-count threshold, or task completion/teardown). "
        "Does not run in the background for other users."
      data:
        "OAuth2 authentication token, random UUIDv4 request ID for retry "
        "deduplication, Chrome version string, ephemeral per-session transport "
        "session ID (used for server-side session ownership validation, not "
        "cross-session tracking), task ID, and structured flow step "
        "timings/metadata. No webpage URLs, DOM content, or screenshots are "
        "included."
      destination: GOOGLE_OWNED_SERVICE
      api_service_name: "autobrowse.pa.googleapis.com"
      internal {
        contacts {
          email: "chrome-agents-team@google.com"
        }
      }
      user_data {
        type: ACCESS_TOKEN
        type: USAGE_AND_PERFORMANCE_METRICS
      }
      last_reviewed: "2026-12-10"
    }
    policy {
      cookies_allowed: NO
      setting:
        "Users can disable these requests by turning off \"Help improve "
        "Chrome's features and performance\" in Chrome settings. Also gated "
        "by the browser actuation feature and enterprise policies "
        "(GenAiDefaultSettings / GeminiSettings). TODO(crbug.com/552478160) "
        "to create an explicit setting to toggle the browser actuator "
        "service."
      chrome_policy {
        MetricsReportingEnabled {
          policy_options {mode: MANDATORY}
          MetricsReportingEnabled: false
        }
        # TODO(crbug.com/552478160): Add a feature-specific enterprise policy
        # once implemented.
        GenAiDefaultSettings {
          GenAiDefaultSettings: 2
        }
        GeminiSettings {
          GeminiSettings: 1
        }
      }
    })");
}

struct RecordLogsClient::PendingRequest {
  PendingRequest(std::string serialized_request, RecordLogsCallback callback)
      : serialized_request(std::move(serialized_request)),
        start_time(base::TimeTicks::Now()),
        callback(std::move(callback)) {}
  ~PendingRequest() = default;

  std::string serialized_request;
  base::TimeTicks start_time;
  RecordLogsCallback callback;
  CoreAccountId access_token_account_id;
  std::string access_token;
  bool retried_auth_failure = false;
  std::unique_ptr<signin::PrimaryAccountAccessTokenFetcher> token_fetcher;
  std::unique_ptr<network::SimpleURLLoader> url_loader;
};

RecordLogsClient::RecordLogsClient(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::IdentityManager* identity_manager,
    GURL endpoint,
    net::NetworkTrafficAnnotationTag traffic_annotation)
    : url_loader_factory_(std::move(url_loader_factory)),
      identity_manager_(CHECK_DEREF(identity_manager)),
      endpoint_(std::move(endpoint)),
      traffic_annotation_(traffic_annotation) {}

RecordLogsClient::~RecordLogsClient() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void RecordLogsClient::RecordLogs(const RecordLogsRequest& request,
                                  RecordLogsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (std::optional<FlowLoggingDropReason> rejection =
          GetPreDispatchRejectionReason();
      rejection.has_value()) {
    RecordDropReason(*rejection);
    if (callback) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&RecordLogsClient::RunCallback,
                         weak_ptr_factory_.GetWeakPtr(), std::move(callback),
                         /*http_status_code=*/-1));
    }
    return;
  }

  std::string serialized_request = request.SerializeAsString();
  base::UmaHistogramCounts10M(
      "Browser.Actuator.FlowLogging.PayloadSize",
      base::saturated_cast<int>(serialized_request.size()));

  auto pending = std::make_unique<PendingRequest>(std::move(serialized_request),
                                                  std::move(callback));
  PendingRequest* pending_ptr = pending.get();
  pending_requests_.emplace(pending_ptr, std::move(pending));

  StartAccessTokenFetch(pending_ptr);
}

void RecordLogsClient::CancelPendingRequests() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pending_requests_.clear();
  weak_ptr_factory_.InvalidateWeakPtrs();
}

size_t RecordLogsClient::GetPendingRequestsCountForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return pending_requests_.size();
}

std::optional<FlowLoggingDropReason>
RecordLogsClient::GetPreDispatchRejectionReason() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!url_loader_factory_ || !endpoint_.is_valid() ||
      !net::IsUrlPotentiallyTrustworthy(endpoint_)) {
    return FlowLoggingDropReason::kInvalidEndpoint;
  }
  if (!identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return FlowLoggingDropReason::kNoAccount;
  }
  const size_t max_pending_requests =
      static_cast<size_t>(std::max(1, kFlowLoggingMaxPendingRequests.Get()));
  if (pending_requests_.size() >= max_pending_requests) {
    return FlowLoggingDropReason::kQueueFull;
  }
  return std::nullopt;
}

void RecordLogsClient::StartAccessTokenFetch(PendingRequest* pending) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pending->access_token_account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  pending->token_fetcher =
      std::make_unique<signin::PrimaryAccountAccessTokenFetcher>(
          signin::OAuthConsumerId::kBrowserActuator, &identity_manager_.get(),
          base::BindOnce(&RecordLogsClient::OnAccessTokenFetched,
                         weak_ptr_factory_.GetWeakPtr(), pending),
          signin::PrimaryAccountAccessTokenFetcher::Mode::kImmediate,
          signin::ConsentLevel::kSignin);
}

void RecordLogsClient::OnAccessTokenFetched(
    PendingRequest* pending,
    GoogleServiceAuthError error,
    signin::AccessTokenInfo access_token_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pending->token_fetcher.reset();

  if (error.state() != GoogleServiceAuthError::NONE ||
      pending->access_token_account_id.empty() ||
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin) !=
          pending->access_token_account_id) {
    CompleteRequest(pending, /*http_status_code=*/std::nullopt,
                    FlowLoggingDropReason::kAuthFailed);
    return;
  }

  pending->access_token = std::move(access_token_info.token);

  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = endpoint_;
  resource_request->method = net::HttpRequestHeaders::kPostMethod;
  resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  resource_request->redirect_mode = network::mojom::RedirectMode::kError;
  resource_request->headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization,
      base::StrCat({"Bearer ", pending->access_token}));

  pending->url_loader = network::SimpleURLLoader::Create(
      std::move(resource_request), traffic_annotation_);
  if (pending->retried_auth_failure) {
    pending->url_loader->AttachStringForUpload(
        std::move(pending->serialized_request), "application/x-protobuf");
  } else {
    pending->url_loader->AttachStringForUpload(pending->serialized_request,
                                               "application/x-protobuf");
  }
  pending->url_loader->SetRetryOptions(kMax5xxRetries,
                                       network::SimpleURLLoader::RETRY_ON_5XX);
  pending->url_loader->SetTimeoutDuration(
      std::max(base::Seconds(1), kFlowLoggingUploadTimeout.Get()));
  pending->url_loader->SetAllowHttpErrorResults(true);
  pending->url_loader->DownloadHeadersOnly(
      url_loader_factory_.get(),
      base::BindOnce(&RecordLogsClient::OnSimpleLoaderComplete,
                     weak_ptr_factory_.GetWeakPtr(), pending));
}

void RecordLogsClient::OnSimpleLoaderComplete(
    PendingRequest* pending,
    scoped_refptr<net::HttpResponseHeaders> headers) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const int net_error = pending->url_loader->NetError();
  std::optional<int> http_status_code;
  if (net_error == net::OK && headers) {
    http_status_code = headers->response_code();
  }

  if (http_status_code == net::HTTP_UNAUTHORIZED) {
    const CoreAccountId issuing_account_id = pending->access_token_account_id;
    pending->access_token_account_id = CoreAccountId();
    if (!pending->access_token.empty()) {
      identity_manager_->RemoveAccessTokenFromCache(
          issuing_account_id, signin::OAuthConsumerId::kBrowserActuator,
          pending->access_token);
      pending->access_token.clear();
    }
    if (!pending->retried_auth_failure && !issuing_account_id.empty() &&
        identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin) ==
            issuing_account_id) {
      pending->retried_auth_failure = true;
      pending->url_loader.reset();
      StartAccessTokenFetch(pending);
      return;
    }
  }

  std::optional<FlowLoggingDropReason> drop_reason;
  if (!http_status_code.has_value()) {
    drop_reason = net_error == net::ERR_TIMED_OUT
                      ? FlowLoggingDropReason::kTimeout
                      : FlowLoggingDropReason::kNetworkError;
  } else if (*http_status_code >= 400 && *http_status_code < 500) {
    drop_reason = FlowLoggingDropReason::kHttp4xx;
  } else if (*http_status_code >= 500 && *http_status_code < 600) {
    drop_reason = FlowLoggingDropReason::kHttp5xx;
  }

  CompleteRequest(pending, http_status_code, drop_reason);
}

void RecordLogsClient::CompleteRequest(
    PendingRequest* pending,
    std::optional<int> http_status_code,
    std::optional<FlowLoggingDropReason> drop_reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const base::TimeDelta latency = base::TimeTicks::Now() - pending->start_time;
  base::UmaHistogramMediumTimes("Browser.Actuator.FlowLogging.UploadLatency",
                                latency);
  if (http_status_code.has_value()) {
    base::UmaHistogramSparse("Browser.Actuator.FlowLogging.HttpStatus",
                             *http_status_code);
  }
  if (drop_reason.has_value()) {
    RecordDropReason(*drop_reason);
  }

  auto it = pending_requests_.find(pending);
  CHECK(it != pending_requests_.end());
  std::unique_ptr<PendingRequest> owned_pending = std::move(it->second);
  pending_requests_.erase(it);

  if (owned_pending->callback) {
    std::move(owned_pending->callback).Run(http_status_code.value_or(-1));
  }
}

void RecordLogsClient::RunCallback(RecordLogsCallback callback,
                                   int http_status_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::move(callback).Run(http_status_code);
}

}  // namespace browser_actuator
