// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/personal_context/core/network/personal_context_fetcher.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/personal_context/core/context_memory_error.h"
#include "components/personal_context/core/context_memory_features.h"
#include "components/personal_context/proto/context_memory_service.pb.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/primary_account_access_token_fetcher.h"
#include "components/variations/net/variations_http_headers.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "url/gurl.h"

namespace personal_context {

namespace {

constexpr char kAuthorizationBearerPrefix[] = "Bearer ";
constexpr char kFetchContextMethod[] = ":fetchContext";
constexpr char kFetchPiiEntitiesMethod[] = ":fetchPiiEntities";
constexpr char kGoogleAPITypeName[] = "type.googleapis.com/";
constexpr char kHttpPostMethod[] = "POST";
constexpr char kMutateContextMethod[] = ":mutateContext";
constexpr char kRequestContentType[] = "application/x-protobuf";
constexpr char kServerTimeoutHeader[] = "X-Server-Timeout";

net::NetworkTrafficAnnotationTag GetNetworkTrafficAnnotation(
    proto::ContextMemoryFeature feature) {
  switch (feature) {
    case proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL:
      return net::DefineNetworkTrafficAnnotation("ambient_autofill_request", R"(
          semantics {
            sender: "Ambient Autofill"
            description:
              "Fetches ambient autofill suggestions from the Context Memory "
              "Service. This is used to provide autofill suggestions (such as "
              "passports, driver's licenses, flight reservations, etc.) based "
              "on the user's personal context and the current webpage's domain."
            trigger:
              "User interacts with a form field that supports ambient autofill."
            destination: GOOGLE_OWNED_SERVICE
            api_service_name: "contextmemoryservice.pa.googleapis.com"
            data:
              "The domain of the current webpage and the requested entity "
              "types."
            user_data {
              type: ACCESS_TOKEN
              type: SENSITIVE_URL
            }
            last_reviewed: "2026-05-26"
            internal {
              contacts {
                email: "1p-integrations-autofill@google.com"
              }
            }
          }
          policy {
            cookies_allowed: NO
            setting:
              "Users can enable or disable Autofill AI in Chrome settings "
              "under 'Autofill Settings' -> 'Enhanced Autofill'."
            chrome_policy {
              AutofillAddressEnabled {
                  policy_options {mode: MANDATORY}
                  AutofillAddressEnabled: false
              }
            }
          }
        )");
    case proto::CONTEXT_MEMORY_FEATURE_AT_MEMORY:
      // TODO(crbug.com/515050857): fill out at-memory traffic annotation
      // details.
      return MISSING_TRAFFIC_ANNOTATION;
    case proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS:
      // TODO(crbug.com/523284957): fill out auto-todos traffic annotation
      // details.
      return MISSING_TRAFFIC_ANNOTATION;
    case proto::CONTEXT_MEMORY_FEATURE_SMART_SEARCH:
      // TODO(crbug.com/552048073): fill out smart-search traffic annotation
      // details.
      return MISSING_TRAFFIC_ANNOTATION;
    case proto::CONTEXT_MEMORY_FEATURE_KNOWLEDGE_VAULT:
      // TODO(crbug.com/586561306): fill out knowledge-vault traffic annotation
      // details.
      return MISSING_TRAFFIC_ANNOTATION;
    case proto::CONTEXT_MEMORY_FEATURE_PROJECT_RESUME:
      // TODO(crbug.com/586561306): fill out project-resume traffic annotation
      // details.
      return MISSING_TRAFFIC_ANNOTATION;
    case proto::CONTEXT_MEMORY_FEATURE_UNSPECIFIED:
    default:
      NOTREACHED();
  }
}

void RecordFetchContextErrorStatusHistogram(
    proto::ContextMemoryFeature feature,
    ContextMemoryError::ExecutionError error) {
  base::UmaHistogramEnumeration(
      base::StrCat({"PersonalContext.FetchContext.ErrorStatus.",
                    GetStringNameForContextMemoryFeature(feature)}),
      error);
}

void RecordFetchPiiEntitiesErrorStatusHistogram(
    proto::ContextMemoryFeature feature,
    ContextMemoryError::ExecutionError error) {
  base::UmaHistogramEnumeration(
      base::StrCat({"PersonalContext.FetchPiiEntities.ErrorStatus.",
                    GetStringNameForContextMemoryFeature(feature)}),
      error);
}

void RecordMutateContextErrorStatusHistogram(
    proto::ContextMemoryFeature feature,
    ContextMemoryError::ExecutionError error) {
  base::UmaHistogramEnumeration(
      base::StrCat({"PersonalContext.MutateContext.ErrorStatus.",
                    GetStringNameForContextMemoryFeature(feature)}),
      error);
}

proto::Any BuildAnyMetadata(
    const google::protobuf::MessageLite& request_metadata) {
  proto::Any any_metadata;
  any_metadata.set_type_url(
      base::StrCat({kGoogleAPITypeName, request_metadata.GetTypeName()}));
  CHECK(request_metadata.SerializeToString(any_metadata.mutable_value()));
  return any_metadata;
}

void OnAccessTokenRequestCompleted(
    std::unique_ptr<signin::PrimaryAccountAccessTokenFetcher>,
    base::OnceCallback<void(std::string_view)> callback,
    GoogleServiceAuthError error,
    signin::AccessTokenInfo access_token_info) {
  if (error.state() != GoogleServiceAuthError::NONE) {
    std::move(callback).Run(std::string_view());
    return;
  }
  std::move(callback).Run(access_token_info.token);
}

void HandleTokenRequestFlow(
    signin::IdentityManager* identity_manager,
    signin::OAuthConsumerId oauth_consumer_id,
    base::OnceCallback<void(std::string_view)> callback) {
  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    std::move(callback).Run(std::string_view());
    return;
  }
  auto access_token_fetcher =
      std::make_unique<signin::PrimaryAccountAccessTokenFetcher>(
          oauth_consumer_id, identity_manager,
          signin::PrimaryAccountAccessTokenFetcher::Mode::kImmediate,
          signin::ConsentLevel::kSignin);
  auto* access_token_fetcher_ptr = access_token_fetcher.get();
  access_token_fetcher_ptr->Start(
      base::BindOnce(&OnAccessTokenRequestCompleted,
                     std::move(access_token_fetcher), std::move(callback)));
}

}  // namespace

// static
proto::FetchContextRequest PersonalContextFetcher::ToFetchContextRequest(
    proto::ContextMemoryFeature feature,
    const google::protobuf::MessageLite& request_metadata) {
  proto::FetchContextRequest request;
  request.set_feature(feature);
  *request.mutable_request_metadata() = BuildAnyMetadata(request_metadata);
  return request;
}

// static
proto::MutateContextRequest PersonalContextFetcher::ToMutateContextRequest(
    proto::ContextMemoryFeature feature,
    const google::protobuf::MessageLite& request_metadata) {
  proto::MutateContextRequest request;
  request.set_feature(feature);
  *request.mutable_request_metadata() = BuildAnyMetadata(request_metadata);
  return request;
}

PersonalContextFetcher::PersonalContextFetcher(
    proto::ContextMemoryFeature feature,
    signin::IdentityManager* identity_manager,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    GURL memory_service_url)
    : identity_manager_(identity_manager),
      url_loader_factory_(std::move(url_loader_factory)),
      memory_service_url_(std::move(memory_service_url)),
      feature_(feature) {}

PersonalContextFetcher::~PersonalContextFetcher() {
  RunErrorCallback(ContextMemoryError::FromExecutionError(
      ContextMemoryError::ExecutionError::kCancelled));
}

void PersonalContextFetcher::RunErrorCallback(ContextMemoryError error) {
  std::visit(
      absl::Overload{
          [&](FetchContextResponseCallback& callback) {
            if (callback) {
              RecordFetchContextErrorStatusHistogram(feature_, error.error());
              std::move(callback).Run(base::unexpected(error));
            }
          },
          [&](FetchPiiEntitiesResponseCallback& callback) {
            if (callback) {
              RecordFetchPiiEntitiesErrorStatusHistogram(feature_,
                                                         error.error());
              std::move(callback).Run(base::unexpected(error));
            }
          },
          [&](MutateContextResponseCallback& callback) {
            if (callback) {
              RecordMutateContextErrorStatusHistogram(feature_, error.error());
              std::move(callback).Run(base::unexpected(error));
            }
          },
          [](std::monostate) {},
      },
      callback_);
}

template <typename RequestProto, typename CallbackType>
void PersonalContextFetcher::Fetch(const RequestProto& request,
                                   std::string_view rpc_method,
                                   std::optional<base::TimeDelta> timeout,
                                   CallbackType callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Only one fetch request can be in progress at a time.
  if (!std::holds_alternative<std::monostate>(callback_)) {
    std::move(callback).Run(
        base::unexpected(ContextMemoryError::FromExecutionError(
            ContextMemoryError::ExecutionError::kGenericFailure)));
    return;
  }

  callback_ = std::move(callback);

  std::string serialized_request;
  request.SerializeToString(&serialized_request);

  GURL endpoint_url(base::StrCat({memory_service_url_.spec(), rpc_method}));

  HandleTokenRequestFlow(
      identity_manager_, signin::OAuthConsumerId::kContextMemoryService,
      base::BindOnce(&PersonalContextFetcher::OnAccessTokenReceived,
                     weak_ptr_factory_.GetWeakPtr(), std::move(endpoint_url),
                     std::move(serialized_request), timeout));
}

void PersonalContextFetcher::FetchContext(
    const google::protobuf::MessageLite& request_metadata,
    std::optional<base::TimeDelta> timeout,
    FetchContextResponseCallback callback) {
  Fetch(ToFetchContextRequest(feature_, request_metadata), kFetchContextMethod,
        timeout, std::move(callback));
}

void PersonalContextFetcher::FetchPiiEntities(
    const proto::FetchPiiEntitiesRequest& request,
    std::optional<base::TimeDelta> timeout,
    FetchPiiEntitiesResponseCallback callback) {
  Fetch(request, kFetchPiiEntitiesMethod, timeout, std::move(callback));
}

void PersonalContextFetcher::MutateContext(
    const google::protobuf::MessageLite& request_metadata,
    std::optional<base::TimeDelta> timeout,
    MutateContextResponseCallback callback) {
  Fetch(ToMutateContextRequest(feature_, request_metadata),
        kMutateContextMethod, timeout, std::move(callback));
}

void PersonalContextFetcher::OnAccessTokenReceived(
    GURL endpoint_url,
    std::string serialized_request,
    std::optional<base::TimeDelta> timeout,
    std::string_view access_token) {
  if (access_token.empty()) {
    RunErrorCallback(ContextMemoryError::FromExecutionError(
        ContextMemoryError::ExecutionError::kPermissionDenied));
    return;
  }

  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = endpoint_url;

  resource_request->headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization,
      base::StrCat({kAuthorizationBearerPrefix, access_token}));
  if (timeout && timeout->is_positive()) {
    resource_request->headers.SetHeader(
        kServerTimeoutHeader, base::NumberToString(timeout->InSeconds()));
  }

  resource_request->method = kHttpPostMethod;
  resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;

  active_url_loader_ = variations::CreateSimpleURLLoaderWithVariationsHeader(
      std::move(resource_request), variations::InIncognito::kNo,
      variations::SignedIn::kYes, GetNetworkTrafficAnnotation(feature_));

  if (timeout && timeout->is_positive()) {
    active_url_loader_->SetTimeoutDuration(*timeout);
  }

  active_url_loader_->AttachStringForUpload(std::move(serialized_request),
                                            kRequestContentType);

  active_url_loader_->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      url_loader_factory_.get(),
      base::BindOnce(&PersonalContextFetcher::OnURLLoadComplete,
                     weak_ptr_factory_.GetWeakPtr()));
}

void PersonalContextFetcher::OnURLLoadComplete(
    std::optional<std::string> response_body) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto net_error = active_url_loader_->NetError();
  int response_code = -1;
  if (active_url_loader_->ResponseInfo() &&
      active_url_loader_->ResponseInfo()->headers) {
    response_code =
        active_url_loader_->ResponseInfo()->headers->response_code();
  }

  active_url_loader_.reset();

  if (net_error != net::OK || response_code != net::HTTP_OK) {
    RunErrorCallback(
        ContextMemoryError::FromHttpStatusCode(static_cast<net::HttpStatusCode>(
            response_code > 0 ? response_code
                              : net::HTTP_INTERNAL_SERVER_ERROR)));
    return;
  }

  std::visit(
      absl::Overload{
          [&](FetchContextResponseCallback& callback) {
            if (!callback) {
              return;
            }
            proto::FetchContextResponse fetch_response;
            if (!response_body ||
                !fetch_response.ParseFromString(*response_body)) {
              RunErrorCallback(ContextMemoryError::FromExecutionError(
                  ContextMemoryError::ExecutionError::kGenericFailure));
              return;
            }
            std::move(callback).Run(base::ok(fetch_response));
          },
          [&](FetchPiiEntitiesResponseCallback& callback) {
            if (!callback) {
              return;
            }
            proto::FetchPiiEntitiesResponse pii_response;
            if (!response_body ||
                !pii_response.ParseFromString(*response_body)) {
              RunErrorCallback(ContextMemoryError::FromExecutionError(
                  ContextMemoryError::ExecutionError::kGenericFailure));
              return;
            }
            std::move(callback).Run(base::ok(pii_response));
          },
          [&](MutateContextResponseCallback& callback) {
            if (!callback) {
              return;
            }
            proto::MutateContextResponse mutate_response;
            if (!response_body ||
                !mutate_response.ParseFromString(*response_body)) {
              RunErrorCallback(ContextMemoryError::FromExecutionError(
                  ContextMemoryError::ExecutionError::kResponseParseError));
              return;
            }
            std::move(callback).Run(base::ok(std::move(mutate_response)));
          },
          [](std::monostate) {},
      },
      callback_);
}
}  // namespace personal_context
