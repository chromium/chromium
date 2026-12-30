// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/common/service_worker/service_worker_resource_loader.h"

#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/trace_event/trace_event.h"
#include "content/common/features.h"
#include "content/public/common/content_features.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/cross_origin_resource_policy.h"
#include "services/network/public/cpp/document_isolation_policy.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/timing_allow_origin_parser.h"
#include "services/network/public/mojom/cross_origin_embedder_policy.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/service_worker_router_info.mojom-shared.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_response.mojom.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace content {

// static
bool ServiceWorkerResourceLoader::IsValidServiceWorkerResponse(
    network::mojom::RequestMode request_mode,
    network::mojom::RedirectMode redirect_mode,
    const blink::mojom::FetchAPIResponsePtr& response) {
  // This validation follows the Fetch spec.
  // 4.4 HTTP fetch, Step 3.5.6.
  // If one of the following is true
  // - response’s type is "error"
  // - request’s mode is "same-origin" and response’s type is "cors"
  // - request’s mode is not "no-cors" and response’s type is "opaque"
  // - request’s redirect mode is not "manual" and response’s type is
  //   "opaqueredirect"
  // - request’s redirect mode is not "follow" and response’s URL list has more
  //   than one item
  // then return a network error.
  // Note: Existing validation functions do not fully follow the spec.
  if (!response) {
    return true;
  }

  if (response->response_type == network::mojom::FetchResponseType::kError) {
    return false;
  }
  if (request_mode == network::mojom::RequestMode::kSameOrigin &&
      response->response_type == network::mojom::FetchResponseType::kCors) {
    return false;
  }
  if (request_mode != network::mojom::RequestMode::kNoCors &&
      response->response_type == network::mojom::FetchResponseType::kOpaque) {
    return false;
  }
  if (redirect_mode != network::mojom::RedirectMode::kManual &&
      response->response_type ==
          network::mojom::FetchResponseType::kOpaqueRedirect) {
    return false;
  }
  if (redirect_mode != network::mojom::RedirectMode::kFollow &&
      response->url_list.size() > 1) {
    return false;
  }

  return true;
}

// static
bool ServiceWorkerResourceLoader::PassesTimingAllowOriginCheck(
    const blink::mojom::FetchAPIResponse& response,
    const url::Origin& initiator) {
  for (const auto& [name, value] : response.headers) {
    if (base::EqualsCaseInsensitiveASCII(name, "Timing-Allow-Origin")) {
      return network::TimingAllowOriginCheck(
          network::ParseTimingAllowOrigin(value), initiator);
    }
  }
  if (response.parsed_headers) {
    return network::TimingAllowOriginCheck(
        response.parsed_headers->timing_allow_origin, initiator);
  }
  return false;
}

bool ServiceWorkerResourceLoader::IsValidStaticRouterResponse(
    const network::ResourceRequest& resource_request,
    const blink::mojom::FetchAPIResponsePtr& response,
    const network::CrossOriginEmbedderPolicy& cross_origin_embedder_policy,
    network::mojom::CrossOriginEmbedderPolicyReporter*
        cross_origin_embedder_policy_reporter,
    const network::DocumentIsolationPolicy& document_isolation_policy,
    network::mojom::DocumentIsolationPolicyReporter*
        document_isolation_policy_reporter) {
  bool is_valid = IsValidServiceWorkerResponse(
      resource_request.mode, resource_request.redirect_mode, response);

  if (is_valid && response) {
    // Header names are case-insensitive, and `response->headers` keeps the
    // casing they were received with (HTTP/2 and HTTP/3 always deliver them in
    // lowercase), so the name must be compared case-insensitively.
    std::optional<std::string> corp_header_value;
    for (const auto& [name, value] : response->headers) {
      if (base::EqualsCaseInsensitiveASCII(
              name, network::CrossOriginResourcePolicy::kHeaderName)) {
        corp_header_value = value;
        break;
      }
    }

    // Since the static router's cache source is handled by the browser process
    // on behalf of the service worker, we should perform the CORP check
    // here to ensure the security.
    // The check is performed against the client's COEP and DIP.
    CORPCheckResult result = CORPCheckResult::kSuccess;
    bool is_enabled = base::FeatureList::IsEnabled(
        features::kServiceWorkerStaticRouterCORPCheck);
    // If the url_list is empty, the response is synthesized in the service
    // worker (e.g. new Response("...")), so it's considered as same-origin.
    // Otherwise, the response may contain third-party data. We must use the
    // response's URL list for the CORP check instead of the request URL to
    // prevent a same-origin alias URL from bypassing the check.
    // This matches the behavior in CrossOriginResourcePolicyChecker::IsBlocked.
    if (response->url_list.empty()) {
      // Synthesized responses must not be opaque.
      CHECK_NE(response->response_type,
               network::mojom::FetchResponseType::kOpaque);
      CHECK_NE(response->response_type,
               network::mojom::FetchResponseType::kOpaqueRedirect);
    } else if (network::CrossOriginResourcePolicy::IsBlockedByHeaderValue(
                   response->url_list.back(), response->url_list.front(),
                   resource_request.request_initiator, corp_header_value,
                   resource_request.mode, resource_request.destination,
                   response->request_include_credentials,
                   cross_origin_embedder_policy,
                   is_enabled ? cross_origin_embedder_policy_reporter : nullptr,
                   document_isolation_policy,
                   is_enabled ? document_isolation_policy_reporter : nullptr)) {
      if (is_enabled) {
        is_valid = false;
        result = CORPCheckResult::kBlocked;
      } else {
        result = CORPCheckResult::kViolation;
      }
    }
    base::UmaHistogramEnumeration(
        base::StrCat({"ServiceWorker.StaticRouter.",
                      IsMainResourceLoader() ? "MainResource" : "Subresource",
                      ".CORPCheckResult"}),
        result);
  }

  base::UmaHistogramBoolean(
      base::StrCat({"ServiceWorker.StaticRouter.",
                    IsMainResourceLoader() ? "MainResource" : "Subresource",
                    ".ValidResponse"}),
      is_valid);
  return is_valid;
}

ServiceWorkerResourceLoader::ServiceWorkerResourceLoader() = default;
ServiceWorkerResourceLoader::~ServiceWorkerResourceLoader() = default;

bool ServiceWorkerResourceLoader::
    PrepareSubresourceRedirectWithoutServiceWorker() {
  return false;
}

void ServiceWorkerResourceLoader::SetCommitResponsibility(
    FetchResponseFrom fetch_response_from) {
  TRACE_EVENT(
      "ServiceWorker", "ServiceWorkerResourceLoader::SetCommitResponsibility",
      perfetto::Flow::FromPointer(this), "commit_responsibility_",
      commit_responsibility_, "fetch_response_from", fetch_response_from);
  switch (fetch_response_from) {
    case FetchResponseFrom::kNoResponseYet:
      NOTREACHED();
    case FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect:
      // kSubresourceLoaderIsHandlingRedirect is called only from subresources.
      CHECK(!IsMainResourceLoader());
      CHECK(commit_responsibility_ == FetchResponseFrom::kServiceWorker ||
            commit_responsibility_ == FetchResponseFrom::kWithoutServiceWorker);
      break;
    case FetchResponseFrom::kAutoPreloadHandlingFallback:
      CHECK(base::FeatureList::IsEnabled(features::kServiceWorkerAutoPreload));
      CHECK_EQ(commit_responsibility_, FetchResponseFrom::kServiceWorker);
      break;
    case FetchResponseFrom::kServiceWorker:
      if (IsMainResourceLoader()) {
        CHECK_EQ(commit_responsibility_, FetchResponseFrom::kNoResponseYet);
      } else {
        CHECK(commit_responsibility_ == FetchResponseFrom::kNoResponseYet ||
              commit_responsibility_ ==
                  FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect);
      }
      break;
    case FetchResponseFrom::kWithoutServiceWorker:
      if (IsMainResourceLoader()) {
        CHECK(commit_responsibility_ == FetchResponseFrom::kNoResponseYet ||
              commit_responsibility_ ==
                  FetchResponseFrom::kAutoPreloadHandlingFallback);
      } else {
        CHECK(commit_responsibility_ == FetchResponseFrom::kNoResponseYet ||
              commit_responsibility_ ==
                  FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect ||
              commit_responsibility_ ==
                  FetchResponseFrom::kAutoPreloadHandlingFallback);
      }
      break;
  }
  commit_responsibility_ = fetch_response_from;
}

void ServiceWorkerResourceLoader::RecordFetchResponseFrom() {
  CHECK(commit_responsibility_ == FetchResponseFrom::kServiceWorker ||
        commit_responsibility_ == FetchResponseFrom::kWithoutServiceWorker);
  if (IsMainResourceLoader()) {
    UMA_HISTOGRAM_ENUMERATION(
        "ServiceWorker.FetchEvent.MainResource.FetchResponseFrom",
        commit_responsibility_);
  } else {
    UMA_HISTOGRAM_ENUMERATION(
        "ServiceWorker.FetchEvent.Subresource.FetchResponseFrom",
        commit_responsibility_);
  }
}

void ServiceWorkerResourceLoader::SetDispatchedPreloadType(
    DispatchedPreloadType type) {
  if (!IsMainResourceLoader()) {
    CHECK_NE(type, DispatchedPreloadType::kNavigationPreload);
    CHECK_NE(type, DispatchedPreloadType::kAutoPreload);
  }
  dispatched_preload_type_ = type;
}

bool ServiceWorkerResourceLoader::ShouldRecordServiceWorkerFetchStart() {
  if (!matched_router_source_type_.has_value()) {
    return true;
  }

  switch (*matched_router_source_type_) {
    case network::mojom::ServiceWorkerRouterSourceType::kNetwork:
    case network::mojom::ServiceWorkerRouterSourceType::kCache:
    case network::mojom::ServiceWorkerRouterSourceType::kRaceNetworkAndCache:
      return false;
    case network::mojom::ServiceWorkerRouterSourceType::
        kRaceNetworkAndFetchEvent:
    case network::mojom::ServiceWorkerRouterSourceType::kFetchEvent:
      // These source should start ServiceWorker and trigger fetch-event.
      return true;
  }
}

bool ServiceWorkerResourceLoader::IsMatchedRouterSourceType(
    network::mojom::ServiceWorkerRouterSourceType type) {
  if (!matched_router_source_type_.has_value()) {
    return false;
  }

  return *matched_router_source_type_ == type;
}

}  // namespace content
