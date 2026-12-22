// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/devtools_url_loader_interceptor.h"

#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/base64.h"
#include "base/byte_size.h"
#include "base/compiler_specific.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/no_destructor.h"
#include "base/strings/pattern.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/unguessable_token.h"
#include "content/browser/devtools/devtools_instrumentation.h"
#include "content/browser/devtools/protocol/network.h"
#include "content/browser/devtools/protocol/network_handler.h"
#include "content/browser/devtools/request_body_collector.h"
#include "content/browser/loader/download_utils_impl.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/child_process_id_util.h"
#include "content/public/common/content_client.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "mojo/public/cpp/system/data_pipe_drainer.h"
#include "net/base/features.h"
#include "net/base/isolation_info.h"
#include "net/base/load_flags.h"
#include "net/base/mime_sniffer.h"
#include "net/base/schemeful_site.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_partition_key.h"
#include "net/cookies/cookie_partition_key_collection.h"
#include "net/cookies/cookie_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/url_request/redirect_info.h"
#include "net/url_request/redirect_util.h"
#include "net/url_request/referrer_policy.h"
#include "net/url_request/url_request_job.h"  // For static util methods.
#include "services/network/public/cpp/content_decoding_interceptor.h"
#include "services/network/public/cpp/cors/cors.h"
#include "services/network/public/cpp/header_util.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/record_ontransfersizeupdate_utils.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/encoded_body_length.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "third_party/blink/public/platform/resource_request_blocked_reason.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"

namespace content {

InterceptedRequestInfo::InterceptedRequestInfo() = default;

InterceptedRequestInfo::~InterceptedRequestInfo() = default;

DevToolsURLLoaderInterceptor::AuthChallengeResponse::AuthChallengeResponse(
    ResponseType response_type)
    : response_type(response_type) {
  CHECK_NE(kProvideCredentials, response_type, base::NotFatalUntil::M159);
}

DevToolsURLLoaderInterceptor::AuthChallengeResponse::AuthChallengeResponse(
    const std::u16string& username,
    const std::u16string& password)
    : response_type(kProvideCredentials), credentials(username, password) {}

DevToolsURLLoaderInterceptor::FilterEntry::FilterEntry(
    const base::UnguessableToken& target_id,
    std::vector<Pattern> patterns,
    RequestInterceptedCallback callback)
    : target_id(target_id),
      patterns(std::move(patterns)),
      callback(std::move(callback)) {}

DevToolsURLLoaderInterceptor::FilterEntry::FilterEntry(FilterEntry&&) = default;
DevToolsURLLoaderInterceptor::FilterEntry::~FilterEntry() = default;

DevToolsURLLoaderInterceptor::Modifications::Modifications() = default;

DevToolsURLLoaderInterceptor::Modifications::Modifications(
    net::Error error_reason)
    : error_reason(error_reason) {}

DevToolsURLLoaderInterceptor::Modifications::Modifications(
    scoped_refptr<net::HttpResponseHeaders> response_headers,
    scoped_refptr<base::RefCountedMemory> response_body)
    : response_headers(std::move(response_headers)),
      response_body(std::move(response_body)) {}

DevToolsURLLoaderInterceptor::Modifications::Modifications(
    std::unique_ptr<AuthChallengeResponse> auth_challenge_response)
    : auth_challenge_response(std::move(auth_challenge_response)) {}

DevToolsURLLoaderInterceptor::Modifications::Modifications(
    std::optional<std::string> modified_url,
    std::optional<std::string> modified_method,
    std::optional<protocol::Binary> modified_post_data,
    std::unique_ptr<HeadersVector> modified_headers,
    std::optional<bool> intercept_response)
    : modified_url(std::move(modified_url)),
      modified_method(std::move(modified_method)),
      modified_post_data(std::move(modified_post_data)),
      modified_headers(std::move(modified_headers)),
      intercept_response(std::move(intercept_response)) {}

DevToolsURLLoaderInterceptor::Modifications::Modifications(
    std::optional<net::Error> error_reason,
    scoped_refptr<net::HttpResponseHeaders> response_headers,
    scoped_refptr<base::RefCountedMemory> response_body,
    size_t body_offset,
    std::optional<std::string> modified_url,
    std::optional<std::string> modified_method,
    std::optional<protocol::Binary> modified_post_data,
    std::unique_ptr<HeadersVector> modified_headers,
    std::unique_ptr<AuthChallengeResponse> auth_challenge_response)
    : error_reason(std::move(error_reason)),
      response_headers(std::move(response_headers)),
      response_body(std::move(response_body)),
      body_offset(body_offset),
      modified_url(std::move(modified_url)),
      modified_method(std::move(modified_method)),
      modified_post_data(std::move(modified_post_data)),
      modified_headers(std::move(modified_headers)),
      auth_challenge_response(std::move(auth_challenge_response)) {}

DevToolsURLLoaderInterceptor::Modifications::~Modifications() = default;

DevToolsURLLoaderInterceptor::Pattern::~Pattern() = default;

DevToolsURLLoaderInterceptor::Pattern::Pattern(const Pattern& other) = default;

DevToolsURLLoaderInterceptor::Pattern::Pattern(
    const std::string& url_pattern,
    base::EnumSet<blink::mojom::ResourceType> resource_types,
    InterceptionStage interception_stage)
    : url_pattern(url_pattern),
      resource_types(resource_types),
      interception_stage(interception_stage) {}

bool DevToolsURLLoaderInterceptor::Pattern::Matches(
    const std::string& url,
    blink::mojom::ResourceType resource_type) const {
  if (!resource_types.empty() && !resource_types.Has(resource_type)) {
    return false;
  }
  return base::MatchPattern(url, url_pattern);
}

struct CreateLoaderParameters {
  CreateLoaderParameters(
      int32_t request_id,
      uint32_t options,
      network::ResourceRequest request,
      const DevToolsCookieContext& cookie_context,
      net::MutableNetworkTrafficAnnotationTag traffic_annotation)
      : request_id(request_id),
        options(options),
        request(request),
        cookie_context(cookie_context),
        traffic_annotation(traffic_annotation) {}

  const int32_t request_id;
  const uint32_t options;
  network::ResourceRequest request;
  const DevToolsCookieContext cookie_context;
  const net::MutableNetworkTrafficAnnotationTag traffic_annotation;
};

namespace {

using RequestInterceptedCallback =
    DevToolsURLLoaderInterceptor::RequestInterceptedCallback;
using ContinueInterceptedRequestCallback =
    DevToolsURLLoaderInterceptor::ContinueInterceptedRequestCallback;
using GetResponseBodyCallback =
    DevToolsURLLoaderInterceptor::GetResponseBodyForInterceptionCallback;
using TakeResponseBodyPipeCallback =
    DevToolsURLLoaderInterceptor::TakeResponseBodyPipeCallback;
using Modifications = DevToolsURLLoaderInterceptor::Modifications;
using InterceptionStage = DevToolsURLLoaderInterceptor::InterceptionStage;
using protocol::Response;
using network::mojom::CredentialsMode;
using network::mojom::FetchResponseType;

class BodyReader : public mojo::DataPipeDrainer::Client {
 public:
  explicit BodyReader(base::OnceClosure download_complete_callback)
      : download_complete_callback_(std::move(download_complete_callback)),
        body_(base::MakeRefCounted<base::RefCountedString>()) {}

  void StartReading(mojo::ScopedDataPipeConsumerHandle body);

  void AddCallback(std::unique_ptr<GetResponseBodyCallback> callback) {
    if (data_complete_) {
      CHECK(callbacks_.empty(), base::NotFatalUntil::M159);
      scoped_refptr<base::RefCountedString> encoded_body = encoded_body_;
      callback->sendSuccess(encoded_body->as_string(), true);
      return;
    }
    callbacks_.push_back(std::move(callback));
  }

  bool data_complete() const { return data_complete_; }

  scoped_refptr<base::RefCountedMemory> body() const {
    CHECK(data_complete_, base::NotFatalUntil::M159);
    return body_;
  }

  void CancelWithError(std::string error) {
    for (auto& cb : callbacks_)
      cb->sendFailure(Response::ServerError(error));
    callbacks_.clear();
  }

 private:
  void OnDataAvailable(base::span<const uint8_t> data) override {
    CHECK(!data_complete_, base::NotFatalUntil::M159);
    body_->as_string().append(base::as_string_view(data));
  }

  void OnDataComplete() override;

  std::unique_ptr<mojo::DataPipeDrainer> body_pipe_drainer_;
  std::vector<std::unique_ptr<GetResponseBodyCallback>> callbacks_;
  base::OnceClosure download_complete_callback_;
  scoped_refptr<base::RefCountedString> body_;
  scoped_refptr<base::RefCountedString> encoded_body_;
  bool data_complete_ = false;
};

void BodyReader::StartReading(mojo::ScopedDataPipeConsumerHandle body) {
  CHECK(!callbacks_.empty(), base::NotFatalUntil::M159);
  CHECK(!body_pipe_drainer_, base::NotFatalUntil::M159);
  CHECK(!data_complete_, base::NotFatalUntil::M159);

  body_pipe_drainer_ =
      std::make_unique<mojo::DataPipeDrainer>(this, std::move(body));
}

void BodyReader::OnDataComplete() {
  CHECK(!data_complete_, base::NotFatalUntil::M159);
  data_complete_ = true;
  body_pipe_drainer_.reset();
  // TODO(caseq): only encode if necessary.
  encoded_body_ =
      base::MakeRefCounted<base::RefCountedString>(base::Base64Encode(*body_));

  // A callback may destroy the job and this reader. Keep dispatch state local.
  scoped_refptr<base::RefCountedString> encoded_body = encoded_body_;
  auto callbacks = std::move(callbacks_);
  auto download_complete_callback = std::move(download_complete_callback_);
  for (auto& cb : callbacks) {
    cb->sendSuccess(encoded_body->as_string(), true);
  }
  std::move(download_complete_callback).Run();
}

struct ResponseMetadata {
  ResponseMetadata() = default;
  explicit ResponseMetadata(network::mojom::URLResponseHeadPtr head)
      : head(std::move(head)) {}

  network::mojom::URLResponseHeadPtr head =
      network::mojom::URLResponseHead::New();
  std::unique_ptr<net::RedirectInfo> redirect_info;
  std::optional<mojo_base::BigBuffer> cached_metadata;
  size_t encoded_length = 0;
  size_t transfer_size = 0;
};

// Returns the User-Agent that the network service sends for `request`: a
// CORS-exempt User-Agent, else a User-Agent header, else
// `content_user_agent`, in the order the network service merges them.
std::optional<std::string> GetEffectiveUserAgent(
    const network::ResourceRequest& request) {
  if (std::optional<std::string> user_agent =
          request.cors_exempt_headers.GetHeader(
              net::HttpRequestHeaders::kUserAgent)) {
    return user_agent;
  }
  if (std::optional<std::string> user_agent =
          request.headers.GetHeader(net::HttpRequestHeaders::kUserAgent)) {
    return user_agent;
  }
  return request.content_user_agent;
}

// Returns the key that `headers` uses for `name`, matched case-insensitively,
// or std::nullopt if absent.
std::optional<std::string_view> FindHeaderKey(
    const net::HttpRequestHeaders& headers LIFETIME_BOUND,
    std::string_view name) {
  for (const auto& header : headers.GetHeaderVector()) {
    if (base::EqualsCaseInsensitiveASCII(header.key, name)) {
      return header.key;
    }
  }
  return std::nullopt;
}

void RemoveUnsafeRequestHeadersOnRedirect(net::HttpRequestHeaders& headers) {
  // Mimic the behavior of URLLoader::OnReceivedRedirect. It has already
  // been called for the request and we just need to reflect the changes
  // on our side. It is ok to remove more headers than the network stack
  // did as RequestReceivedExtraInfo event will contain all the actual
  // headers.
  headers.RemoveHeader(net::HttpRequestHeaders::kCookie);
  const net::HttpRequestHeaders::HeaderVector request_headers =
      headers.GetHeaderVector();
  for (const auto& header : request_headers) {
    if (StartsWith(header.key, "sec-ch-",
                   base::CompareCase::INSENSITIVE_ASCII) ||
        StartsWith(header.key, "sec-fetch-",
                   base::CompareCase::INSENSITIVE_ASCII)) {
      headers.RemoveHeader(header.key);
    }
  }
}

class HeadersOverride {
 public:
  static std::unique_ptr<HeadersOverride> SaveAndOverride(
      network::ResourceRequest& request,
      DevToolsURLLoaderInterceptor::Modifications::HeadersVector
          modified_headers) {
    // `modified_headers` replace all of the request's headers, so the
    // constructor saves and clears `content_user_agent`: a User-Agent that is
    // not among them is not sent.
    std::unique_ptr<HeadersOverride> instance(new HeadersOverride(request));
    CHECK(request.headers.IsEmpty(), base::NotFatalUntil::M159);

    for (const auto& entry : modified_headers) {
      if (base::EqualsCaseInsensitiveASCII(entry.first,
                                           net::HttpRequestHeaders::kReferer)) {
        request.referrer = GURL(entry.second);
        request.referrer_policy = net::ReferrerPolicy::NEVER_CLEAR;
      } else {
        request.headers.SetHeader(entry.first, entry.second);
        if (base::EqualsCaseInsensitiveASCII(
                entry.first, net::HttpRequestHeaders::kCookie)) {
          instance->overridden_cookie_ = entry.second;
        }
      }
    }
    return instance;
  }

  static void Revert(std::unique_ptr<HeadersOverride> instance) {
    instance->request_->headers = std::move(instance->original_headers_);
    instance->request_->content_user_agent =
        std::move(instance->original_content_user_agent_);
    instance->request_->referrer = instance->original_referrer_;
    instance->request_->referrer_policy = instance->original_referrer_policy_;
    instance->overridden_cookie_.reset();
  }

  const std::optional<std::string>& overridden_cookie() const {
    return overridden_cookie_;
  }

  void RemoveUnsafeOriginalHeadersOnRedirect() {
    RemoveUnsafeRequestHeadersOnRedirect(original_headers_);
  }

  // Compute `remove_headers` and `modified_headers` that are needed
  // to turn `a` into `b`.
  static void ComputeModifications(const net::HttpRequestHeaders& a,
                                   const net::HttpRequestHeaders& b,
                                   std::vector<std::string>& removed_headers,
                                   net::HttpRequestHeaders& modified_headers) {
    CHECK(removed_headers.empty(), base::NotFatalUntil::M159);
    CHECK(modified_headers.IsEmpty(), base::NotFatalUntil::M159);

    std::map<std::string, std::string> old_headers;
    for (const auto& entry : a.GetHeaderVector())
      old_headers.insert({entry.key, entry.value});

    for (const auto& entry : b.GetHeaderVector()) {
      auto it = old_headers.find(entry.key);
      if (it == old_headers.end() || it->second != entry.value)
        modified_headers.SetHeader(entry.key, entry.value);
      if (it != old_headers.end())
        old_headers.erase(it);
    }
    for (const auto& entry : old_headers)
      removed_headers.push_back(entry.first);
  }

 private:
  explicit HeadersOverride(network::ResourceRequest& request)
      : request_(request),
        original_headers_(std::move(request.headers)),
        original_content_user_agent_(
            std::exchange(request.content_user_agent, std::nullopt)),
        original_referrer_(request.referrer),
        original_referrer_policy_(request.referrer_policy) {}

  const raw_ref<network::ResourceRequest> request_;
  net::HttpRequestHeaders original_headers_;
  std::optional<std::string> original_content_user_agent_;
  GURL original_referrer_;
  net::ReferrerPolicy original_referrer_policy_;
  std::optional<std::string> overridden_cookie_;
};

// A no-op implementation of network::mojom::TrustedHeaderClient.
//
// The kURLLoadOptionUseHeaderClient option requires that the URLLoader's
// header client receiver is bound to an implementation. If the receiver is
// dropped, the URLLoader's remote disconnects, causing the request to fail
// with net::ERR_FAILED.
//
// This class is used to fulfill that contract when no real interception is
// active, ensuring the pipe is safely terminated and the request can proceed.
class NoOpHeaderClient final : public network::mojom::TrustedHeaderClient {
 public:
  NoOpHeaderClient() = default;
  NoOpHeaderClient(const NoOpHeaderClient&) = delete;
  NoOpHeaderClient& operator=(const NoOpHeaderClient&) = delete;
  ~NoOpHeaderClient() override = default;

  void OnBeforeSendHeaders(const GURL& request_url,
                           const net::HttpRequestHeaders& headers,
                           OnBeforeSendHeadersCallback callback) override {
    std::move(callback).Run(net::OK, std::nullopt, std::nullopt);
  }

  void OnHeadersReceived(const std::string& headers,
                         const net::IPEndPoint& endpoint,
                         const std::optional<net::SSLInfo>& ssl_info,
                         OnHeadersReceivedCallback callback) override {
    std::move(callback).Run(net::OK, std::nullopt, std::nullopt);
  }
};

}  // namespace

class InterceptionJob : public network::mojom::URLLoaderClient,
                        public network::mojom::URLLoader,
                        public network::mojom::TrustedHeaderClient {
 public:
  const GlobalRequestID& global_req_id() const { return global_req_id_; }
  bool CanHandleAuth() const;

  InterceptionJob(
      DevToolsURLLoaderInterceptor* interceptor,
      int id_seq,
      const base::UnguessableToken& frame_token,
      int32_t process_id,
      const std::optional<std::string>& renderer_request_id,
      std::unique_ptr<CreateLoaderParameters> create_loader_params,
      bool is_download,
      mojo::PendingReceiver<network::mojom::URLLoader> loader_receiver,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> target_factory,
      mojo::PendingRemote<network::mojom::CookieManager> cookie_manager);

  InterceptionJob(const InterceptionJob&) = delete;
  InterceptionJob& operator=(const InterceptionJob&) = delete;

  void OnLoaderCreated(
      mojo::PendingReceiver<network::mojom::TrustedHeaderClient>
          header_client_receiver,
      mojo::PendingRemote<network::mojom::TrustedHeaderClient> header_client);

  void GetResponseBody(std::unique_ptr<GetResponseBodyCallback> callback);
  void TakeResponseBodyPipe(TakeResponseBodyPipeCallback callback);
  void ContinueInterceptedRequest(
      std::unique_ptr<Modifications> modifications,
      std::unique_ptr<ContinueInterceptedRequestCallback> callback);
  void Detach();
  void Shutdown();

  void OnAuthRequest(
      const net::AuthChallengeInfo& auth_info,
      DevToolsURLLoaderInterceptor::HandleAuthRequestCallback callback);

 private:
  // What ProcessFollowRedirect() needs to continue a redirect from the network
  // that the client follows.
  struct PendingRedirectState {
    // Header overrides are reverted before the redirect, so that
    // request paused event contains original headers. Previous headers
    // are used on resume to compute the difference for the network stack.
    net::HttpRequestHeaders headers_before_redirect;
    // The Origin header set by the caller (e.g., CorsURLLoader) for this
    // redirect hop, forwarded unchanged.
    std::optional<std::string> origin_header;
    // The CORS-exempt headers that the client set, forwarded unchanged.
    net::HttpRequestHeaders client_modified_cors_exempt_headers;
  };

  ~InterceptionJob() override {
    if (pending_auth_callback_) {
      std::move(pending_auth_callback_)
          .Run(/*use_fallback=*/true, std::nullopt);
    }
    if (!IsCorsPreflight()) {
      DevToolsURLLoaderInterceptor::UnregisterJob(this);
    }
  }

  bool IsCorsPreflight() const {
    return create_loader_params_->options &
           network::mojom::kURLLoadOptionAsCorsPreflight;
  }

  Response InnerContinueRequest(std::unique_ptr<Modifications> modifications);
  void ProcessFollowRedirect(PendingRedirectState redirect);
  // On a redirect, updates `headers_update_params` so that the network service
  // sends the User-Agent that the request now has, and records what it sends.
  // The header diff misses a change to or from `content_user_agent`, which the
  // network service turned into a User-Agent header when the request started.
  void SyncRedirectUserAgent(
      network::HttpRequestHeadersUpdateParams& headers_update_params);
  void ProcessAuthResponse(
      const DevToolsURLLoaderInterceptor::AuthChallengeResponse&
          auth_challenge_response);
  Response ProcessResponseOverride(
      scoped_refptr<net::HttpResponseHeaders> headers,
      scoped_refptr<base::RefCountedMemory> body,
      size_t response_body_offset);
  void ProcessRedirectByClient(const GURL& redirect_url);
  void ProcessSetCookies(const net::HttpResponseHeaders& response_headers,
                         base::OnceClosure callback);
  void SendResponse(scoped_refptr<base::RefCountedMemory> body, size_t offset);
  void ApplyModificationsToRequest(
      std::unique_ptr<Modifications> modifications);

  void StartRequest();
  void CancelRequest();
  void CompleteRequest(const network::URLLoaderCompletionStatus& status);

  std::unique_ptr<InterceptedRequestInfo> BuildRequestInfo(
      const network::mojom::URLResponseHeadPtr& head);
  void NotifyClient(std::unique_ptr<InterceptedRequestInfo> request_info);
  void FetchCookies(base::OnceClosure callback);
  void OnGotCookies(
      base::OnceClosure callback,
      const net::CookieAccessResultList& cookies_with_access_result,
      const net::CookieAccessResultList& excluded_cookies);
  void OnGotRequestBodies(base::OnceClosure callback,
                          std::vector<RequestBodyCollector::BodyEntry> bodies);
  void CompleteNotifyingClient(
      std::unique_ptr<InterceptedRequestInfo> request_info);

  void ResponseBodyComplete();
  void MaybeSendBufferedResponse();
  void ResumeClientIfLoading();

  bool ShouldBypassForResponse() const {
    if (state_ == State::kResponseTaken)
      return false;
    CHECK_EQ(!!response_metadata_, !!body_reader_, base::NotFatalUntil::M159);
    CHECK_EQ(state_, State::kResponseReceived, base::NotFatalUntil::M159);
    return !response_metadata_;
  }

  // network::mojom::URLLoader methods
  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>& new_url) override;
  void SetPriority(net::RequestPriority priority,
                   int32_t intra_priority_value) override;

  // network::mojom::URLLoaderClient methods
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override;
  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override;
  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override;
  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        OnUploadProgressCallback callback) override;
  void OnTransferSizeUpdated(int32_t transfer_size_diff) override;
  void OnComplete(const network::URLLoaderCompletionStatus& status) override;

  // network::mojom::TrustedHeaderClient methods
  void OnBeforeSendHeaders(const GURL& request_url,
                           const net::HttpRequestHeaders& headers,
                           OnBeforeSendHeadersCallback callback) override;
  void OnHeadersReceived(const std::string& headers,
                         const net::IPEndPoint& endpoint,
                         const std::optional<net::SSLInfo>& ssl_info,
                         OnHeadersReceivedCallback callback) override;

  void OnTargetHeaderClientDisconnect();
  void OnTargetHeaderClientBeforeSendHeadersComplete(
      const net::HttpRequestHeaders& original_headers,
      OnBeforeSendHeadersCallback original_callback,
      int result_from_target,
      const std::optional<net::HttpRequestHeaders>& headers_from_target,
      std::optional<base::DictValue> extended_net_log_events);

  void StartLoadingResponseBody(mojo::ScopedDataPipeConsumerHandle body);

  bool CanGetResponseBody(std::string* error_reason);
  bool StartJobAndMaybeNotify();

  void UpdateCORSFlag();
  network::mojom::FetchResponseType CalculateResponseTainting();
  network::ResourceRequest GetResourceRequestForCookies();

  perfetto::NamedTrack GetNamedTrack() const {
    return perfetto::NamedTrack("InterceptionJob",
                                static_cast<uint64_t>(id_seq_));
  }

  const int id_seq_;
  const GlobalRequestID global_req_id_;
  const base::UnguessableToken frame_token_;
  const bool report_upload_;

  raw_ptr<DevToolsURLLoaderInterceptor> interceptor_;
  DevToolsURLLoaderInterceptor::InterceptionStages stages_;

  std::unique_ptr<CreateLoaderParameters> create_loader_params_;
  const bool is_download_;

  mojo::Receiver<network::mojom::URLLoaderClient> client_receiver_{this};
  mojo::Receiver<network::mojom::URLLoader> loader_receiver_{this};
  mojo::Receiver<network::mojom::TrustedHeaderClient> header_client_receiver_{
      this};

  mojo::Remote<network::mojom::URLLoaderClient> client_;
  mojo::Remote<network::mojom::URLLoader> loader_;
  mojo::Remote<network::mojom::URLLoaderFactory> target_factory_;
  mojo::Remote<network::mojom::CookieManager> cookie_manager_;
  mojo::Remote<network::mojom::TrustedHeaderClient> header_client_;

  enum State {
    kNotStarted,
    kRequestSent,
    kRedirectReceived,
    kFollowRedirect,
    kAuthRequired,
    kResponseReceived,
    kResponseTaken,
  };

  // Tracks how far along we are in notifying the client about an intercepted
  // request and waiting for it to resolve it.
  enum class ResolutionState {
    kNone,
    kPreparingData,
    kWaitingForClient,
  };

  State state_ = kNotStarted;
  base::TimeTicks start_ticks_;
  base::Time start_time_;

  ResolutionState waiting_for_resolution_ = ResolutionState::kNone;
  int redirect_count_ = 0;
  bool tainted_origin_ = false;
  bool fetch_cors_flag_ = false;
  std::string current_id_;
  std::string redirected_request_id_;

  std::unique_ptr<BodyReader> body_reader_;
  std::unique_ptr<ResponseMetadata> response_metadata_;
  // Set only once completion is received or a replacement response is ready.
  std::optional<network::URLLoaderCompletionStatus> completion_status_;
  std::vector<net::SourceStreamType> client_side_content_decoding_types_;
  mojo::ScopedDataPipeConsumerHandle body_;

  std::optional<std::pair<net::RequestPriority, int32_t>> priority_;
  DevToolsURLLoaderInterceptor::HandleAuthRequestCallback
      pending_auth_callback_;
  TakeResponseBodyPipeCallback pending_response_body_pipe_callback_;

  const std::optional<std::string> renderer_request_id_;

  // List of URLs that have been redirected through. The last member is the
  // current request URL. Tracked for the purpose of computing the proper
  // SameSite cookies to return, which depends on the redirect chain.
  std::vector<GURL> url_chain_;
  // In case headers are overridden, keep the original and restore them
  // upon a redirect, so that overrides don't stick across redirects.
  std::unique_ptr<HeadersOverride> headers_override_;
  // Set from when the client follows a redirect from the network until
  // ProcessFollowRedirect() uses it or the request is cancelled. DevTools may
  // continue the redirect while being notified that it is paused.
  std::optional<PendingRedirectState> pending_redirect_;
  // The User-Agent that the network service sends for this request, as of
  // the last time this job started it or followed a redirect for it.
  std::optional<std::string> network_user_agent_;

  // These two are needed to build a Request and are prepared as needed when
  // sending Request for the first time. Both need to be cleared upon redirect.
  std::vector<RequestBodyCollector::BodyEntry> request_bodies_;
  std::optional<std::string> request_cookies_;

  // This is only for retaining the body collector for the duration of its
  // work (and properly cancelling it if the job gets prematurely destroyed).
  std::unique_ptr<RequestBodyCollector> request_body_collector_;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<InterceptionJob> weak_ptr_factory_{this};
};

bool InterceptionJob::CanHandleAuth() const {
  return state_ == kRequestSent && stages_.Has(InterceptionStage::kRequest) &&
         interceptor_ && interceptor_->handle_auth_;
}

void DevToolsURLLoaderInterceptor::CreateJob(
    const base::UnguessableToken& frame_token,
    int32_t process_id,
    bool is_download,
    const std::optional<std::string>& renderer_request_id,
    std::unique_ptr<CreateLoaderParameters> create_params,
    mojo::PendingReceiver<network::mojom::URLLoader> loader_receiver,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    mojo::PendingRemote<network::mojom::URLLoaderFactory> target_factory,
    mojo::PendingRemote<network::mojom::CookieManager> cookie_manager) {
  CHECK(!frame_token.is_empty(), base::NotFatalUntil::M159);

  static int last_id = 0;

  // This class will manage its own life time to match the loader client.
  new InterceptionJob(
      this, ++last_id, frame_token, process_id, renderer_request_id,
      std::move(create_params), is_download, std::move(loader_receiver),
      std::move(client), std::move(target_factory), std::move(cookie_manager));
}

DevToolsURLLoaderInterceptor::InterceptionStages
DevToolsURLLoaderInterceptor::GetInterceptionStages(
    const GURL& url,
    blink::mojom::ResourceType resource_type) const {
  DevToolsURLLoaderInterceptor::InterceptionStages stages;
  std::string unused;
  std::string url_str = protocol::NetworkHandler::ExtractFragment(url, &unused);
  for (const auto& pattern : patterns_) {
    if (pattern.Matches(url_str, resource_type))
      stages.Put(pattern.interception_stage);
  }
  return stages;
}

class DevToolsURLLoaderFactoryProxy
    : public network::mojom::URLLoaderFactory,
      public network::mojom::TrustedURLLoaderHeaderClient {
 public:
  DevToolsURLLoaderFactoryProxy(
      const base::UnguessableToken& frame_token,
      int32_t process_id,
      bool is_download,
      const DevToolsCookieContext& cookie_context,
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> loader_receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory>
          target_factory_remote,
      mojo::PendingReceiver<network::mojom::TrustedURLLoaderHeaderClient>
          header_client_receiver,
      mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>
          target_header_client_remote,
      mojo::PendingRemote<network::mojom::CookieManager> cookie_manager,
      base::WeakPtr<DevToolsURLLoaderInterceptor> interceptor);
  ~DevToolsURLLoaderFactoryProxy() override;

 private:
  // network::mojom::URLLoaderFactory implementation
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override;
  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
      override;

  // network::mojom::TrustedURLLoaderHeaderClient:
  void OnLoaderCreated(
      int32_t request_id,
      mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver)
      override;
  void OnLoaderForCorsPreflightCreated(
      const network::ResourceRequest& request,
      mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver)
      override;
  void OnLoaderFailedWithRemoteEndpoint(
      int32_t request_id,
      const net::IPEndPoint& remote_endpoint) override;

  void OnProxyBindingError();
  void OnTargetFactoryError();
  void OnTargetHeaderClientError();

  const base::UnguessableToken frame_token_;
  const int32_t process_id_;
  const bool is_download_;
  const DevToolsCookieContext cookie_context_;

  mojo::Remote<network::mojom::URLLoaderFactory> target_factory_;
  mojo::Remote<network::mojom::TrustedURLLoaderHeaderClient>
      target_url_loader_header_client_;
  mojo::Receiver<network::mojom::TrustedURLLoaderHeaderClient>
      url_loader_header_client_receiver_{this};
  mojo::Remote<network::mojom::CookieManager> cookie_manager_;
  base::WeakPtr<DevToolsURLLoaderInterceptor> interceptor_;
  mojo::ReceiverSet<network::mojom::URLLoaderFactory> receivers_;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<DevToolsURLLoaderFactoryProxy> weak_ptr_factory_{this};
};

// This class owns itself and will delete self when any mojo
// connection is broken.
DevToolsURLLoaderFactoryProxy::DevToolsURLLoaderFactoryProxy(
    const base::UnguessableToken& frame_token,
    int32_t process_id,
    bool is_download,
    const DevToolsCookieContext& cookie_context,
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> loader_receiver,
    mojo::PendingRemote<network::mojom::URLLoaderFactory> target_factory_remote,
    mojo::PendingReceiver<network::mojom::TrustedURLLoaderHeaderClient>
        header_client_receiver,
    mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>
        target_header_client_remote,
    mojo::PendingRemote<network::mojom::CookieManager> cookie_manager,
    base::WeakPtr<DevToolsURLLoaderInterceptor> interceptor)
    : frame_token_(frame_token),
      process_id_(process_id),
      is_download_(is_download),
      cookie_context_(cookie_context),
      target_factory_(std::move(target_factory_remote)),
      interceptor_(std::move(interceptor)) {
  target_factory_.set_disconnect_handler(
      base::BindOnce(&DevToolsURLLoaderFactoryProxy::OnTargetFactoryError,
                     base::Unretained(this)));

  receivers_.Add(this, std::move(loader_receiver));
  receivers_.set_disconnect_handler(
      base::BindRepeating(&DevToolsURLLoaderFactoryProxy::OnProxyBindingError,
                          base::Unretained(this)));

  if (header_client_receiver) {
    url_loader_header_client_receiver_.Bind(std::move(header_client_receiver));
  }
  if (target_header_client_remote) {
    target_url_loader_header_client_.Bind(
        std::move(target_header_client_remote));

    // Use a WeakPtr for safety. The disconnection of this ancillary header
    // client pipe is a separate asynchronous event from the disconnection of
    // the main factory pipe that controls this proxy's lifetime.
    target_url_loader_header_client_.set_disconnect_handler(base::BindOnce(
        &DevToolsURLLoaderFactoryProxy::OnTargetHeaderClientError,
        weak_ptr_factory_.GetWeakPtr()));
  }

  cookie_manager_.Bind(std::move(cookie_manager));
  cookie_manager_.set_disconnect_handler(
      base::BindOnce(&DevToolsURLLoaderFactoryProxy::OnTargetFactoryError,
                     base::Unretained(this)));
}

DevToolsURLLoaderFactoryProxy::~DevToolsURLLoaderFactoryProxy() = default;

void DevToolsURLLoaderFactoryProxy::CreateLoaderAndStart(
    mojo::PendingReceiver<network::mojom::URLLoader> loader,
    int32_t request_id,
    uint32_t options,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  DevToolsURLLoaderInterceptor* interceptor = interceptor_.get();
  if (!interceptor) {
    target_factory_->CreateLoaderAndStart(std::move(loader), request_id,
                                          options, request, std::move(client),
                                          traffic_annotation);
    return;
  }

  if (process_id_ <= 0 && request_id == 0) {
    // Browser-initiated loaders that do not track request IDs (such as
    // ResourceDownloader for downloads) pass `request_id = 0`. Assign a unique
    // browser-initiated ID so concurrent requests can be independently
    // intercepted and have their network callbacks (e.g. auth challenges and
    // header client events) routed without colliding on GlobalRequestID(0, 0).
    request_id = GlobalRequestID::MakeBrowserInitiated().request_id;
  }

  GlobalRequestID global_req_id(ToOriginatingProcessIdUnsafe(process_id_),
                                request_id);
  // CORS preflights reuse the request ID of the request they precede. On a
  // redirect, the network service sends the preflight for the new URL while the
  // original request is still in flight (crbug.com/570354835), so preflights
  // are exempt from collision handling. This holds even if a renderer sets
  // kURLLoadOptionAsCorsPreflight itself, which it can on non-network factories
  // that have no CorsURLLoaderFactory in front: preflight jobs are never
  // indexed by GlobalRequestID or registered for auth routing, so they cannot
  // displace or impersonate another job.
  const bool is_cors_preflight =
      options & network::mojom::kURLLoadOptionAsCorsPreflight;
  if (InterceptionJob* existing_job =
          is_cors_preflight ? nullptr
                            : interceptor->FindJobByGlobalId(global_req_id)) {
    // A collision occurs in two scenarios:
    // 1. Legitimate restarts: An in-flight request is restarted with the same
    //    request ID (e.g. navigation restarts reusing `global_request_id_` on
    //    Accept-CH, cross-scheme redirects, or Service Worker fallback, or
    //    Blink subresource restarts) while the previous loader's Mojo
    //    disconnection is still in flight across IPC.
    // 2. Attack vector (crbug.com/497350668): A compromised renderer attempts
    //    to reuse an in-flight request ID (e.g. guessing the negative ID of a
    //    browser-initiated worker script fetch) to hijack authentication
    //    challenges and misdirect credentials to an attacker server.
    //
    // Browser-initiated requests without an ID (`request_id == 0`, such as
    // downloads) were assigned a unique ID above, so remaining collisions on
    // `process_id_ <= 0` are restarts of a trusted browser-assigned ID.
    // Preserving `request_id` ensures client-side proxies (such as extensions'
    // WebRequestProxyingURLLoaderFactory) and LoginTabHelper can match
    // OnLoaderCreated, OnLoaderFailedWithRemoteEndpoint, and auth callbacks
    // against the original ID.
    //
    // In both cases, shutting down the obsolete job safely handles the
    // collision: for restarts, it allows the new loader to proceed cleanly
    // under the original ID; for attacks, it destroys the victim job, cancels
    // its pending auth callbacks, and prevents credential theft.
    existing_job->Shutdown();
  }

  if (request.url.SchemeIs(url::kDataScheme)) {
    target_factory_->CreateLoaderAndStart(std::move(loader), request_id,
                                          options, request, std::move(client),
                                          traffic_annotation);
    return;
  }
  auto creation_params = std::make_unique<CreateLoaderParameters>(
      request_id, options, request, cookie_context_, traffic_annotation);
  mojo::PendingRemote<network::mojom::URLLoaderFactory> factory_clone;
  target_factory_->Clone(factory_clone.InitWithNewPipeAndPassReceiver());
  mojo::PendingRemote<network::mojom::CookieManager> cookie_manager_clone;
  cookie_manager_->CloneInterface(
      cookie_manager_clone.InitWithNewPipeAndPassReceiver());
  interceptor->CreateJob(
      frame_token_, process_id_, is_download_, request.devtools_request_id,
      std::move(creation_params), std::move(loader), std::move(client),
      std::move(factory_clone), std::move(cookie_manager_clone));
}

void DevToolsURLLoaderFactoryProxy::Clone(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  receivers_.Add(this, std::move(receiver));
}

void DevToolsURLLoaderFactoryProxy::OnLoaderCreated(
    int32_t request_id,
    mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver) {
  DevToolsURLLoaderInterceptor* interceptor = interceptor_.get();
  if (interceptor) {
    GlobalRequestID global_req_id(ToOriginatingProcessIdUnsafe(process_id_),
                                  request_id);
    if (InterceptionJob* job = interceptor->FindJobByGlobalId(global_req_id)) {
      // An InterceptionJob exists for this request, so establish the
      // per-request proxy chain. A new pipe is created for the downstream
      // client (if any). The job's receiver and the new target remote are then
      // passed to the job for binding.
      mojo::PendingRemote<network::mojom::TrustedHeaderClient>
          target_header_client;
      if (target_url_loader_header_client_) {
        target_url_loader_header_client_->OnLoaderCreated(
            request_id, target_header_client.InitWithNewPipeAndPassReceiver());
      }
      job->OnLoaderCreated(std::move(receiver),
                           std::move(target_header_client));
      return;
    }
  }

  // Fallback path when interception is disabled (e.g., via Fetch.disable)
  // or a job was not found. The request should proceed as if DevTools was
  // not attached, by forwarding the header client call transparently.
  if (target_url_loader_header_client_) {
    target_url_loader_header_client_->OnLoaderCreated(request_id,
                                                      std::move(receiver));
  } else {
    // There is no downstream client. To prevent the request from failing with
    // net::ERR_FAILED due to a disconnected header client pipe, bind the
    // receiver to a self-owned no-op implementation. This safely terminates the
    // channel and allows the request to proceed unmodified.
    mojo::MakeSelfOwnedReceiver(std::make_unique<NoOpHeaderClient>(),
                                std::move(receiver));
  }
}

void DevToolsURLLoaderFactoryProxy::OnLoaderForCorsPreflightCreated(
    const network::ResourceRequest& request,
    mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver) {
  // CORS preflight requests are handled by the browser and are not currently
  // intercepted by the DevTools Fetch API. The call must be forwarded or
  // handled to maintain the integrity of the header client channel.
  if (target_url_loader_header_client_) {
    target_url_loader_header_client_->OnLoaderForCorsPreflightCreated(
        request, std::move(receiver));
  } else {
    // There is no downstream client. To prevent the preflight request from
    // failing with net::ERR_FAILED due to a disconnected pipe, the receiver
    // must be bound. A self-owned no-op implementation fulfills this contract
    // and allows the preflight to proceed unmodified.
    mojo::MakeSelfOwnedReceiver(std::make_unique<NoOpHeaderClient>(),
                                std::move(receiver));
  }
}

void DevToolsURLLoaderFactoryProxy::OnLoaderFailedWithRemoteEndpoint(
    int32_t request_id,
    const net::IPEndPoint& remote_endpoint) {
  if (target_url_loader_header_client_) {
    target_url_loader_header_client_->OnLoaderFailedWithRemoteEndpoint(
        request_id, remote_endpoint);
  }
}

void DevToolsURLLoaderFactoryProxy::OnTargetFactoryError() {
  delete this;
}

void DevToolsURLLoaderFactoryProxy::OnProxyBindingError() {
  if (receivers_.empty())
    delete this;
}

void DevToolsURLLoaderFactoryProxy::OnTargetHeaderClientError() {
  // The downstream header client factory has disconnected.
  // The remote is reset to prevent further calls. This proxy is not
  // destroyed here, as its lifecycle is tied to the main URLLoaderFactory
  // pipe (`target_factory_`).
  target_url_loader_header_client_.reset();
}

namespace {

// Tracks active InterceptionJobs per GlobalRequestID across all interceptors.
// When DevTools interceptors are daisy-chained (e.g. nested targets or
// sessions), each proxy creates an InterceptionJob in sequence from outermost
// (client-facing) to innermost (network-facing). Storing them in creation order
// forms an outer-to-inner stack. Accessed exclusively on the UI thread.
using JobStack = std::vector<raw_ptr<InterceptionJob>>;

std::map<GlobalRequestID, JobStack>& GetInFlightJobStackMap() {
  static base::NoDestructor<std::map<GlobalRequestID, JobStack>> inst;
  return *inst;
}

}  // namespace

// static
void DevToolsURLLoaderInterceptor::RegisterJob(InterceptionJob* job) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  GetInFlightJobStackMap()[job->global_req_id()].push_back(job);
}

// static
void DevToolsURLLoaderInterceptor::UnregisterJob(InterceptionJob* job) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  auto& map = GetInFlightJobStackMap();
  auto it = map.find(job->global_req_id());
  if (it == map.end()) {
    return;
  }
  std::erase(it->second, job);
  if (it->second.empty()) {
    map.erase(it);
  }
}

// static
void DevToolsURLLoaderInterceptor::HandleAuthRequest(
    GlobalRequestID req_id,
    const net::AuthChallengeInfo& auth_info,
    HandleAuthRequestCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  auto& map = GetInFlightJobStackMap();
  auto it = map.find(req_id);
  if (it != map.end()) {
    // Traverse the stack from innermost (closest to the network) to outermost.
    // The innermost interceptor directly initiated the network request that
    // received the HTTP 401/407 challenge, so it takes precedence to handle
    // authentication. If it did not opt into handling auth, the challenge
    // bubbles outward.
    for (InterceptionJob* job : std::views::reverse(it->second)) {
      if (job->CanHandleAuth()) {
        job->OnAuthRequest(auth_info, std::move(callback));
        return;
      }
    }
  }
  std::move(callback).Run(true, std::nullopt);
}

DevToolsURLLoaderInterceptor::DevToolsURLLoaderInterceptor(
    RequestInterceptedCallback callback,
    CheckCookieAccessCallback cookie_access_callback)
    : request_intercepted_callback_(std::move(callback)),
      cookie_access_callback_(std::move(cookie_access_callback)),
      weak_factory_(this) {}

DevToolsURLLoaderInterceptor::~DevToolsURLLoaderInterceptor() {
  jobs_by_global_req_id_.clear();
  auto jobs = std::move(jobs_);
  for (auto const& entry : jobs) {
    entry.second->Detach();
  }
}

void DevToolsURLLoaderInterceptor::SetPatterns(
    std::vector<DevToolsURLLoaderInterceptor::Pattern> patterns,
    bool handle_auth) {
  patterns_ = std::move(patterns);
  handle_auth_ = handle_auth;
  CHECK(patterns_.size() || !handle_auth, base::NotFatalUntil::M159);
}

void DevToolsURLLoaderInterceptor::GetResponseBody(
    const std::string& interception_id,
    std::unique_ptr<GetResponseBodyCallback> callback) {
  if (InterceptionJob* job = FindJob(interception_id, &callback))
    job->GetResponseBody(std::move(callback));
}

void DevToolsURLLoaderInterceptor::TakeResponseBodyPipe(
    const std::string& interception_id,
    DevToolsURLLoaderInterceptor::TakeResponseBodyPipeCallback callback) {
  auto it = jobs_.find(interception_id);
  if (it == jobs_.end()) {
    std::move(callback).Run(
        protocol::Response::InvalidParams("Invalid InterceptionId."),
        mojo::ScopedDataPipeConsumerHandle(), std::string());
    return;
  }
  it->second->TakeResponseBodyPipe(std::move(callback));
}

void DevToolsURLLoaderInterceptor::ContinueInterceptedRequest(
    const std::string& interception_id,
    std::unique_ptr<Modifications> modifications,
    std::unique_ptr<ContinueInterceptedRequestCallback> callback) {
  if (InterceptionJob* job = FindJob(interception_id, &callback)) {
    job->ContinueInterceptedRequest(std::move(modifications),
                                    std::move(callback));
  }
}

bool DevToolsURLLoaderInterceptor::CreateProxyForInterception(
    int process_id,
    StoragePartition* storage_partition,
    const base::UnguessableToken& frame_token,
    bool is_navigation,
    bool is_download,
    const DevToolsCookieContext& cookie_context,
    network::mojom::URLLoaderFactoryOverride* intercepting_factory,
    mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
        header_client) {
  CHECK(storage_partition, base::NotFatalUntil::M159);

  if (patterns_.empty())
    return false;

  // If we're the first interceptor to install an override, make a
  // remote/receiver pair, then handle this similarly to appending
  // a proxy to existing override.
  if (!intercepting_factory->overriding_factory) {
    CHECK(!intercepting_factory->overridden_factory_receiver,
          base::NotFatalUntil::M159);
    intercepting_factory->overridden_factory_receiver =
        intercepting_factory->overriding_factory
            .InitWithNewPipeAndPassReceiver();
  }
  mojo::PendingRemote<network::mojom::URLLoaderFactory> target_remote;
  auto overridden_factory_receiver =
      target_remote.InitWithNewPipeAndPassReceiver();
  mojo::PendingRemote<network::mojom::CookieManager> cookie_manager;

  mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>
      target_header_client;
  mojo::PendingReceiver<network::mojom::TrustedURLLoaderHeaderClient>
      header_client_receiver;

  // Intercept the TrustedURLLoaderHeaderClient channel to act as a proxy.
  // The original `header_client` remote, which points to the downstream
  // client, is moved to become the proxy's target. The caller's `header_client`
  // is then replaced with a new remote that points to this proxy's receiver,
  // effectively inserting DevTools into the chain.
  if (header_client) {
    target_header_client = std::move(*header_client);
    *header_client = header_client_receiver.InitWithNewPipeAndPassRemote();
  }

  // TODO(crbug.com/40276949): Using 0 as the process id for navigations
  // can lead to collisions between multiple navigations/service workers main
  // script fetch. It should be replaced by the more robust
  // GlobalRequestID::MakeBrowserInitiated().
  int process_id_override = process_id;
  if (is_navigation)
    process_id_override = 0;

  storage_partition->GetNetworkContext()->GetCookieManager(
      cookie_manager.InitWithNewPipeAndPassReceiver());
  new DevToolsURLLoaderFactoryProxy(
      frame_token, process_id_override, is_download, cookie_context,
      std::move(intercepting_factory->overridden_factory_receiver),
      std::move(target_remote), std::move(header_client_receiver),
      std::move(target_header_client), std::move(cookie_manager),
      weak_factory_.GetWeakPtr());
  intercepting_factory->overridden_factory_receiver =
      std::move(overridden_factory_receiver);
  return true;
}

InterceptionJob::InterceptionJob(
    DevToolsURLLoaderInterceptor* interceptor,
    int id_seq,
    const base::UnguessableToken& frame_token,
    int process_id,
    const std::optional<std::string>& renderer_request_id,
    std::unique_ptr<CreateLoaderParameters> create_loader_params,
    bool is_download,
    mojo::PendingReceiver<network::mojom::URLLoader> loader_receiver,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    mojo::PendingRemote<network::mojom::URLLoaderFactory> target_factory,
    mojo::PendingRemote<network::mojom::CookieManager> cookie_manager)
    : id_seq_(id_seq),
      global_req_id_(ToOriginatingProcessIdUnsafe(process_id),
                     create_loader_params->request_id),
      frame_token_(frame_token),
      report_upload_(!!create_loader_params->request.request_body),
      interceptor_(interceptor),
      create_loader_params_(std::move(create_loader_params)),
      is_download_(is_download),
      client_(std::move(client)),
      target_factory_(std::move(target_factory)),
      cookie_manager_(std::move(cookie_manager)),
      renderer_request_id_(renderer_request_id) {
  loader_receiver_.Bind(std::move(loader_receiver));
  loader_receiver_.set_disconnect_handler(
      base::BindOnce(&InterceptionJob::Shutdown, base::Unretained(this)));

  // An auth challenge for the shared request ID belongs to the request the
  // preflight precedes, so preflights are kept out of auth routing.
  if (!IsCorsPreflight()) {
    DevToolsURLLoaderInterceptor::RegisterJob(this);
  }

  url_chain_.push_back(create_loader_params_->request.url);

  if (StartJobAndMaybeNotify())
    return;

  StartRequest();
}

bool InterceptionJob::StartJobAndMaybeNotify() {
  UpdateCORSFlag();
  start_ticks_ = base::TimeTicks::Now();
  start_time_ = base::Time::Now();

  current_id_ =
      base::StringPrintf("interception-job-%d.%d", id_seq_, redirect_count_);
  interceptor_->AddJob(current_id_, this);
  // A preflight shares the request ID of the in-flight request it precedes, so
  // indexing it would hide that request from collision handling.
  if (!IsCorsPreflight()) {
    interceptor_->IndexJobByGlobalId(global_req_id_, this);
  }

  const network::ResourceRequest& request = create_loader_params_->request;
  stages_ = interceptor_->GetInterceptionStages(
      request.url,
      static_cast<blink::mojom::ResourceType>(request.resource_type));

  if (!stages_.Has(InterceptionStage::kRequest)) {
    return false;
  }

  if (state_ == State::kRedirectReceived)
    state_ = State::kFollowRedirect;
  else
    CHECK_EQ(State::kNotStarted, state_, base::NotFatalUntil::M159);
  NotifyClient(BuildRequestInfo(nullptr));
  return true;
}

// FIXME(caseq): The logic in the three methods below is borrowed from
// CorsURLLoader as a matter of a quick and mergeable fix for crbug.com/1022173.
// This logic should be unified with CorsURLLoader.
network::mojom::FetchResponseType InterceptionJob::CalculateResponseTainting() {
  if (fetch_cors_flag_)
    return FetchResponseType::kCors;
  if (create_loader_params_->request.mode ==
          network::mojom::RequestMode::kNoCors &&
      tainted_origin_) {
    return FetchResponseType::kOpaque;
  }
  return FetchResponseType::kBasic;
}

network::ResourceRequest InterceptionJob::GetResourceRequestForCookies() {
  FetchResponseType response_tainting =
      fetch_cors_flag_ ? FetchResponseType::kCors : FetchResponseType::kBasic;

  network::ResourceRequest result = create_loader_params_->request;
  result.credentials_mode =
      network::cors::CalculateCredentialsFlag(
          create_loader_params_->request.credentials_mode, response_tainting)
          ? CredentialsMode::kInclude
          : CredentialsMode::kOmit;
  return result;
}

void InterceptionJob::UpdateCORSFlag() {
  if (fetch_cors_flag_)
    return;

  const network::ResourceRequest& request = create_loader_params_->request;
  fetch_cors_flag_ = network::cors::ShouldCheckCors(
      request.url, request.request_initiator, request.mode);
}

bool InterceptionJob::CanGetResponseBody(std::string* error_reason) {
  if (!stages_.Has(InterceptionStage::kResponse)) {
    *error_reason =
        "Can only get response body on HeadersReceived pattern matched "
        "requests.";
    return false;
  }
  if (state_ != State::kResponseReceived ||
      waiting_for_resolution_ != ResolutionState::kWaitingForClient) {
    *error_reason =
        "Can only get response body on requests captured after headers "
        "received.";
    return false;
  }
  return true;
}

void InterceptionJob::GetResponseBody(
    std::unique_ptr<GetResponseBodyCallback> callback) {
  std::string error_reason;
  if (!CanGetResponseBody(&error_reason)) {
    callback->sendFailure(Response::ServerError(std::move(error_reason)));
    return;
  }
  bool body_reader_created = !body_reader_;
  if (!body_reader_) {
    body_reader_ = std::make_unique<BodyReader>(
        base::BindOnce(&InterceptionJob::ResponseBodyComplete,
                       weak_ptr_factory_.GetWeakPtr()));
    ResumeClientIfLoading();
  }
  body_reader_->AddCallback(std::move(callback));
  // Needs to happen after |AddCallback| to avoid a DCHECK.
  if (body_reader_created && body_)
    StartLoadingResponseBody(std::move(body_));
}

void InterceptionJob::TakeResponseBodyPipe(
    TakeResponseBodyPipeCallback callback) {
  std::string error_reason;
  if (!CanGetResponseBody(&error_reason)) {
    std::move(callback).Run(Response::ServerError(std::move(error_reason)),
                            mojo::ScopedDataPipeConsumerHandle(),
                            std::string());
    return;
  }
  if (body_reader_) {
    std::move(callback).Run(
        Response::ServerError(
            "Response body is already being read by getResponseBody"),
        mojo::ScopedDataPipeConsumerHandle(), std::string());
    return;
  }
  CHECK_EQ(state_, State::kResponseReceived, base::NotFatalUntil::M159);
  CHECK(!!response_metadata_, base::NotFatalUntil::M159);
  state_ = State::kResponseTaken;
  pending_response_body_pipe_callback_ = std::move(callback);
  ResumeClientIfLoading();
  if (body_)
    StartLoadingResponseBody(std::move(body_));
}

void InterceptionJob::ContinueInterceptedRequest(
    std::unique_ptr<Modifications> modifications,
    std::unique_ptr<ContinueInterceptedRequestCallback> callback) {
  Response response = InnerContinueRequest(std::move(modifications));
  // |this| may be destroyed at this point.
  if (response.IsSuccess())
    callback->sendSuccess();
  else
    callback->sendFailure(std::move(response));
}

void InterceptionJob::Detach() {
  stages_.Clear();
  interceptor_ = nullptr;
  if (waiting_for_resolution_ == ResolutionState::kNone) {
    return;
  }
  if (state_ == State::kAuthRequired) {
    state_ = State::kRequestSent;
    waiting_for_resolution_ = ResolutionState::kNone;
    // Corresponds to the TRACE_EVENT_BEGIN in NotifyClient.
    TRACE_EVENT_END("devtools", GetNamedTrack());
    std::move(pending_auth_callback_).Run(true, std::nullopt);
    return;
  }
  InnerContinueRequest(std::make_unique<Modifications>());
}

Response InterceptionJob::InnerContinueRequest(
    std::unique_ptr<Modifications> modifications) {
  if (waiting_for_resolution_ == ResolutionState::kNone) {
    return Response::ServerError(
        "Invalid state for continueInterceptedRequest");
  }
  waiting_for_resolution_ = ResolutionState::kNone;
  // Corresponds to the TRACE_EVENT_BEGIN in NotifyClient.
  TRACE_EVENT_END("devtools", GetNamedTrack());
  if (modifications->intercept_response.has_value()) {
    stages_.PutOrRemove(InterceptionStage::kResponse,
                        modifications->intercept_response.value());
  }

  if (state_ == State::kAuthRequired) {
    if (!modifications->auth_challenge_response)
      return Response::InvalidParams("authChallengeResponse required.");
    ProcessAuthResponse(*modifications->auth_challenge_response);
    return Response::Success();
  }
  if (modifications->auth_challenge_response)
    return Response::InvalidParams("authChallengeResponse not expected.");

  if (modifications->error_reason) {
    network::URLLoaderCompletionStatus status(
        modifications->error_reason.value());
    status.completion_time = base::TimeTicks::Now();
    if (modifications->error_reason == net::ERR_BLOCKED_BY_CLIENT) {
      // So we know that these modifications originated from devtools
      // (also known as inspector), and can therefore annotate the
      // request. We only do this for one specific error code thus
      // far, to minimize risk of breaking other usages.
      status.extended_error_code =
          static_cast<int>(blink::ResourceRequestBlockedReason::kInspector);
    }
    CompleteRequest(status);
    return Response::Success();
  }

  if (modifications->response_headers || modifications->response_body) {
    // If only intercepted response headers are overridden continue with
    // normal load of the original response body.
    if (response_metadata_ && !modifications->response_body) {
      network::mojom::URLResponseHeadPtr& head = response_metadata_->head;
      head->headers = std::move(modifications->response_headers);
      // TODO(caseq): we're cheating here a bit, raw_headers() have \0's
      // where real headers would have \r\n, but the sizes here
      // probably don't have to be exact.
      size_t headers_size = head->headers->raw_headers().size();
      head->encoded_data_length = headers_size;
    } else {
      return ProcessResponseOverride(std::move(modifications->response_headers),
                                     std::move(modifications->response_body),
                                     modifications->body_offset);
    }
  }

  if (state_ == State::kFollowRedirect) {
    if (!modifications->modified_url.has_value()) {
      // TODO(caseq): report error if other modifications are present.

      // At this point we already reverted headers to the original state.
      if (modifications->modified_headers) {
        headers_override_ = HeadersOverride::SaveAndOverride(
            create_loader_params_->request,
            std::move(*modifications->modified_headers));
      }

      CHECK(pending_redirect_);
      ProcessFollowRedirect(*std::exchange(pending_redirect_, std::nullopt));
      return Response::Success();
    }
    CancelRequest();
    // Fall through to the generic logic of re-starting the request
    // at the bottom of the method.
  }
  if (state_ == State::kRedirectReceived) {
    // TODO(caseq): report error if other modifications are present.
    if (modifications->modified_url.has_value()) {
      std::string location = modifications->modified_url.value();
      CancelRequest();
      response_metadata_->head->headers->SetHeader("location", location);
      GURL redirect_url = create_loader_params_->request.url.Resolve(location);
      if (!redirect_url.is_valid())
        return Response::ServerError("Invalid modified URL");
      ProcessRedirectByClient(redirect_url);
      return Response::Success();
    }
    client_->OnReceiveRedirect(*response_metadata_->redirect_info,
                               std::move(response_metadata_->head));
    return Response::Success();
  }

  if (body_reader_) {
    MaybeSendBufferedResponse();

    // Body EOF and upstream completion can arrive in either order.
    return Response::Success();
  }

  if (response_metadata_) {
    if (state_ == State::kResponseTaken) {
      return Response::InvalidParams(
          "Unable to continue request as is after body is taken");
    }
    // TODO(caseq): report error if other modifications are present.
    if (completion_status_ && completion_status_->error_code != net::OK) {
      CompleteRequest(*completion_status_);
      return Response::Success();
    }
    CHECK_EQ(State::kResponseReceived, state_, base::NotFatalUntil::M159);
    CHECK(!body_reader_, base::NotFatalUntil::M159);
    client_->OnReceiveResponse(std::move(response_metadata_->head),
                               std::move(body_),
                               std::move(response_metadata_->cached_metadata));
    response_metadata_.reset();
    if (completion_status_) {
      CompleteRequest(*completion_status_);
      return Response::Success();
    }
    ResumeClientIfLoading();
    return Response::Success();
  }

  CHECK_EQ(State::kNotStarted, state_, base::NotFatalUntil::M159);
  ApplyModificationsToRequest(std::move(modifications));
  StartRequest();
  return Response::Success();
}

void InterceptionJob::ProcessFollowRedirect(PendingRedirectState redirect) {
  network::HttpRequestHeadersUpdateParams headers_update_params;
  HeadersOverride::ComputeModifications(redirect.headers_before_redirect,
                                        create_loader_params_->request.headers,
                                        headers_update_params.removed_headers,
                                        headers_update_params.modified_headers);
  headers_update_params.modified_cors_exempt_headers =
      std::move(redirect.client_modified_cors_exempt_headers);
  SyncRedirectUserAgent(headers_update_params);
  // Exclude browser-synthesized Origin changes from client modifications to
  // prevent triggering the network service's invalid-argument redirect check,
  // but preserve any Origin explicitly supplied by the caller (e.g.,
  // CorsURLLoader on cross-origin redirect).
  headers_update_params.modified_headers.RemoveHeader(
      net::HttpRequestHeaders::kOrigin);
  if (redirect.origin_header) {
    headers_update_params.modified_headers.SetHeader(
        net::HttpRequestHeaders::kOrigin, std::move(*redirect.origin_header));
  }
  loader_->FollowRedirect(std::move(headers_update_params), std::nullopt);
  state_ = State::kRequestSent;
}

void InterceptionJob::SyncRedirectUserAgent(
    network::HttpRequestHeadersUpdateParams& headers_update_params) {
  if (!base::FeatureList::IsEnabled(
          net::features::kAllowUserAgentHeaderFromScript)) {
    // Without the feature there is no `content_user_agent`, so the header
    // diff covers every User-Agent change.
    return;
  }
  std::optional<std::string> wanted =
      GetEffectiveUserAgent(create_loader_params_->request);

  // Rewrite the User-Agent when it changes, and to move a CORS-exempt
  // User-Agent out of `modified_headers`, which CorsURLLoader rejects.
  if (network_user_agent_ != wanted ||
      headers_update_params.modified_headers.HasHeader(
          net::HttpRequestHeaders::kUserAgent)) {
    // CorsURLLoader matches `modified_cors_exempt_headers` keys against the
    // embedder's `cors_exempt_header_list` by exact case, so keep the casing
    // that the request uses.
    const network::ResourceRequest& request = create_loader_params_->request;
    const std::optional<std::string_view> cors_exempt_key = FindHeaderKey(
        request.cors_exempt_headers, net::HttpRequestHeaders::kUserAgent);
    const std::string_view key =
        cors_exempt_key ? *cors_exempt_key
                        : FindHeaderKey(request.headers,
                                        net::HttpRequestHeaders::kUserAgent)
                              .value_or(net::HttpRequestHeaders::kUserAgent);
    headers_update_params.RemoveHeader(key);
    if (wanted) {
      if (cors_exempt_key) {
        headers_update_params.SetCorsExemptHeader(key, *wanted);
      } else {
        headers_update_params.SetHeader(key, *wanted);
      }
    }
  }
  if (wanted) {
    // A User-Agent that the redirect removes but that the request still has
    // is sent, as in CorsURLLoader. The removal would also drop a CORS-exempt
    // User-Agent that the network service keeps.
    std::erase_if(headers_update_params.removed_headers,
                  [](const std::string& name) {
                    return base::EqualsCaseInsensitiveASCII(
                        name, net::HttpRequestHeaders::kUserAgent);
                  });
  }
  network_user_agent_ = std::move(wanted);
}

void InterceptionJob::ApplyModificationsToRequest(
    std::unique_ptr<Modifications> modifications) {
  network::ResourceRequest* request = &create_loader_params_->request;

  // Note this redirect is not visible to the page by design. If they want a
  // visible redirect they can mock a response with a 302.
  if (modifications->modified_url.has_value()) {
    CHECK_EQ(url_chain_.back(), request->url, base::NotFatalUntil::M159);
    const GURL original_url = request->url;
    const GURL new_url(modifications->modified_url.value());
    const url::Origin original_origin = url::Origin::Create(original_url);
    const url::Origin new_origin = url::Origin::Create(new_url);
    request->url = new_url;
    url_chain_.back() = new_url;
    if (global_req_id_.child_id && !global_req_id_.child_id.is_browser() &&
        request->devtools_request_id.has_value() && original_url != new_url) {
      protocol::NetworkHandler::RecordUrlOverride(
          ToChildProcessId(global_req_id_.child_id.renderer_process_id()),
          *request->devtools_request_id, original_url, new_url);
    }

    // A direct origin comparison is used instead of
    // `net::SchemefulSite::IsSameSite`. `IsSameSite` considers different ports
    // on localhost as same-site, which conflicts with the stricter,
    // origin-based Referrer-Policy check performed later in
    // `URLRequest::StartJob`. This mismatch would cause the `NetworkDelegate`
    // to block the request via
    // `CancelURLRequestWithPolicyViolatingReferrerHeader`, leading to an
    // `ERR_BLOCKED_BY_CLIENT` failure. Using an origin-based check here aligns
    // the logic and prevents this error.
    if (original_origin != new_origin) {
      GURL new_referrer = net::URLRequestJob::ComputeReferrerForPolicy(
          request->referrer_policy, request->referrer, new_url,
          /* same_origin_out_for_metrics*/ nullptr);
      // net/ has a similar check but would block a request with wrong referrer,
      // so help clients a bit.
      if (new_referrer != request->referrer) {
        request->referrer = {};
      }
      request->site_for_cookies = net::SiteForCookies::FromUrl(new_url);
      if (request->trusted_params) {
        request->trusted_params->isolation_info = {};
      }
    }
  }

  if (modifications->modified_method.has_value()) {
    request->method = modifications->modified_method.value();
  }

  if (modifications->modified_post_data.has_value()) {
    const auto& post_data = modifications->modified_post_data.value();
    request->request_body =
        network::ResourceRequestBody::CreateFromCopyOfBytes(post_data);
    request_bodies_.clear();
  }

  if (modifications->modified_headers) {
    CHECK(!headers_override_, base::NotFatalUntil::M159);
    headers_override_ = HeadersOverride::SaveAndOverride(
        *request, std::move(*modifications->modified_headers));
  }
}

void InterceptionJob::ProcessAuthResponse(
    const DevToolsURLLoaderInterceptor::AuthChallengeResponse& response) {
  CHECK_EQ(kAuthRequired, state_, base::NotFatalUntil::M159);
  switch (response.response_type) {
    case DevToolsURLLoaderInterceptor::AuthChallengeResponse::kDefault:
      std::move(pending_auth_callback_).Run(true, std::nullopt);
      break;
    case DevToolsURLLoaderInterceptor::AuthChallengeResponse::kCancelAuth:
      std::move(pending_auth_callback_).Run(false, std::nullopt);
      break;
    case DevToolsURLLoaderInterceptor::AuthChallengeResponse::
        kProvideCredentials:
      std::move(pending_auth_callback_).Run(false, response.credentials);
      break;
  }
  state_ = kRequestSent;
}

Response InterceptionJob::ProcessResponseOverride(
    scoped_refptr<net::HttpResponseHeaders> headers,
    scoped_refptr<base::RefCountedMemory> body,
    size_t response_body_offset) {
  CancelRequest();

  // If a network response was already recorded for this request (for example
  // Fetch.fulfillRequest at the response stage), remove it from the response
  // store so the synthetic response does not inherit the replaced load's
  // connection and security metadata.
  const network::ResourceRequest& request = create_loader_params_->request;
  if (global_req_id_.child_id && !global_req_id_.child_id.is_browser() &&
      request.devtools_request_id.has_value()) {
    protocol::NetworkHandler::RemoveResponseRecord(
        ToChildProcessId(global_req_id_.child_id.renderer_process_id()),
        *request.devtools_request_id, request.url);
  }

  CHECK_LE(response_body_offset, body ? body->size() : 0,
           base::NotFatalUntil::M159);
  size_t body_size = body ? body->size() - response_body_offset : 0;
  response_metadata_ = std::make_unique<ResponseMetadata>();
  network::mojom::URLResponseHeadPtr& head = response_metadata_->head;

  head->request_time = start_time_;
  head->response_time = base::Time::Now();

  // TODO(caseq): we're only doing this because some clients expect load timing
  // to be present with mocked responses. Consider removing this.
  const base::TimeTicks now_ticks = base::TimeTicks::Now();
  head->load_timing.request_start_time = start_time_;
  head->load_timing.request_start = start_ticks_;
  head->load_timing.receive_headers_end = now_ticks;

  static const char kDummyHeaders[] = "HTTP/1.1 200 OK\0\0";
  head->headers = std::move(headers);
  if (!head->headers) {
    head->headers =
        base::MakeRefCounted<net::HttpResponseHeaders>(kDummyHeaders);
  }
  head->headers->GetMimeTypeAndCharset(&head->mime_type, &head->charset);
  const GURL& url = create_loader_params_->request.url;
  if (create_loader_params_->options &
      network::mojom::kURLLoadOptionSniffMimeType) {
    if (body_size && network::ShouldSniffContent(url, *head)) {
      size_t bytes_to_sniff =
          std::min(body_size, static_cast<size_t>(net::kMaxBytesToSniff));
      const std::string hint = head->mime_type;
      net::SniffMimeType(base::as_string_view(*body).substr(
                             response_body_offset, bytes_to_sniff),
                         url, hint, net::ForceSniffFileUrlsForHtml::kDisabled,
                         &head->mime_type);
      head->did_mime_sniff = true;
    } else if (head->mime_type.empty()) {
      head->mime_type.assign("text/plain");
    }
  }
  // TODO(caseq): we're cheating here a bit, raw_headers() have \0's
  // where real headers would have \r\n, but the sizes here
  // probably don't have to be exact.
  size_t headers_size = head->headers->raw_headers().size();
  head->content_length = body_size;
  head->encoded_data_length = headers_size;
  head->encoded_body_length = network::mojom::EncodedBodyLength::New(0u);
  head->request_start = start_ticks_;
  head->response_start = now_ticks;

  response_metadata_->transfer_size = body_size;

  completion_status_.emplace();
  completion_status_->completion_time = base::TimeTicks::Now();
  completion_status_->encoded_data_length =
      base::ByteSize(headers_size) + base::ByteSize(body_size);
  completion_status_->encoded_body_length = base::ByteSize(body_size);
  completion_status_->decoded_body_length = base::ByteSize(body_size);

  base::OnceClosure continue_after_cookies_set;
  std::string location;
  if (head->headers->IsRedirect(&location)) {
    GURL redirect_url = url.Resolve(location);
    if (redirect_url.is_valid()) {
      continue_after_cookies_set =
          base::BindOnce(&InterceptionJob::ProcessRedirectByClient,
                         base::Unretained(this), std::move(redirect_url));
    }
  }
  if (!continue_after_cookies_set) {
    continue_after_cookies_set =
        base::BindOnce(&InterceptionJob::SendResponse, base::Unretained(this),
                       std::move(body), response_body_offset);
  }
  ProcessSetCookies(*head->headers, std::move(continue_after_cookies_set));

  return Response::Success();
}

void InterceptionJob::ProcessSetCookies(const net::HttpResponseHeaders& headers,
                                        base::OnceClosure callback) {
  if (!GetResourceRequestForCookies().SavesCookies()) {
    std::move(callback).Run();
    return;
  }

  std::vector<std::unique_ptr<net::CanonicalCookie>> cookies;
  std::optional<base::Time> server_time = headers.GetDateValue();
  base::Time now = base::Time::Now();

  const std::string_view name("Set-Cookie");
  std::string cookie_line;
  size_t iter = 0;
  while (headers.EnumerateHeader(&iter, name, &cookie_line)) {
    std::unique_ptr<net::CanonicalCookie> cookie = net::CanonicalCookie::Create(
        create_loader_params_->request.url, cookie_line, now, server_time,
        std::nullopt, net::CookieSourceType::kOther,
        /*status=*/nullptr);
    if (cookie)
      cookies.emplace_back(std::move(cookie));
  }

  net::CookieOptions options;
  options.set_include_httponly();
  url::Origin top_frame_origin =
      create_loader_params_->request.trusted_params.has_value() &&
              create_loader_params_->request.trusted_params->isolation_info
                  .top_frame_origin()
                  .has_value()
          ? *create_loader_params_->request.trusted_params->isolation_info
                 .top_frame_origin()
          : url::Origin();
  bool should_treat_as_first_party =
      GetContentClient()
          ->browser()
          ->ShouldIgnoreSameSiteCookieRestrictionsWhenTopLevel(
              top_frame_origin, url_chain_.back());
  CHECK_EQ(create_loader_params_->request.url, url_chain_.back(),
           base::NotFatalUntil::M159);
  bool is_main_frame_navigation =
      create_loader_params_->request.trusted_params.has_value() &&
      create_loader_params_->request.trusted_params->isolation_info
              .request_type() == net::IsolationInfo::RequestType::kMainFrame;
  options.set_same_site_cookie_context(
      net::cookie_util::ComputeSameSiteContextForResponse(
          url_chain_, create_loader_params_->request.site_for_cookies,
          create_loader_params_->request.request_initiator,
          is_main_frame_navigation, should_treat_as_first_party));

  // |this| might be deleted here if |cookies| is empty!
  auto on_cookie_set = base::BindRepeating(
      [](base::RepeatingClosure closure, net::CookieAccessResult) {
        closure.Run();
      },
      base::BarrierClosure(cookies.size(), std::move(callback)));
  for (auto& cookie : cookies) {
    if (interceptor_ && interceptor_->cookie_access_callback_ &&
        !interceptor_->cookie_access_callback_.Run(*cookie)) {
      on_cookie_set.Run(net::CookieAccessResult());
      continue;
    }
    cookie_manager_->SetCanonicalCookie(
        *cookie, create_loader_params_->request.url, options, on_cookie_set);
  }
}

void InterceptionJob::ProcessRedirectByClient(const GURL& redirect_url) {
  CHECK(redirect_url.is_valid(), base::NotFatalUntil::M159);

  const net::HttpResponseHeaders& headers = *response_metadata_->head->headers;
  const network::ResourceRequest& request = create_loader_params_->request;

  auto first_party_url_policy =
      request.update_first_party_url_on_redirect
          ? net::RedirectInfo::FirstPartyURLPolicy::UPDATE_URL_ON_REDIRECT
          : net::RedirectInfo::FirstPartyURLPolicy::NEVER_CHANGE_URL;

  response_metadata_->redirect_info = std::make_unique<net::RedirectInfo>(
      net::RedirectInfo::ComputeRedirectInfo(
          request.method, request.url, request.site_for_cookies,
          first_party_url_policy, request.referrer_policy,
          request.referrer.spec(), request.request_initiator,
          headers.response_code(), redirect_url,
          net::RedirectUtil::GetReferrerPolicyHeader(&headers),
          false /* insecure_scheme_was_upgraded */, true /* copy_fragment */));

  client_->OnReceiveRedirect(*response_metadata_->redirect_info,
                             std::move(response_metadata_->head));
}

void InterceptionJob::SendResponse(scoped_refptr<base::RefCountedMemory> body,
                                   size_t offset) {
  CHECK(completion_status_, base::NotFatalUntil::M162);
  if (!completion_status_) {
    return;
  }
  base::span<const uint8_t> bytes_to_write;
  if (body) {
    bytes_to_write = base::as_byte_span(*body).subspan(offset);
  }
  // We shouldn't be able to transfer a string that big over the protocol,
  // but just in case...
  CHECK_LE(bytes_to_write.size(), UINT32_MAX)
      << "Response bodies larger than " << UINT32_MAX << " are not supported";
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  mojo::ScopedDataPipeProducerHandle producer_handle;
  CHECK_EQ(mojo::CreateDataPipe(bytes_to_write.size(), producer_handle,
                                consumer_handle),
           MOJO_RESULT_OK);

  if (body) {
    size_t actually_written_bytes = 0;
    MojoResult res = producer_handle->WriteData(
        bytes_to_write, MOJO_WRITE_DATA_FLAG_NONE, actually_written_bytes);
    CHECK_EQ(0u, res, base::NotFatalUntil::M159);
    CHECK_EQ(actually_written_bytes, bytes_to_write.size(),
             base::NotFatalUntil::M159);
  }
  response_metadata_->head->client_side_content_decoding_types.clear();
  client_->OnReceiveResponse(std::move(response_metadata_->head),
                             std::move(consumer_handle),
                             std::move(response_metadata_->cached_metadata));

  if (response_metadata_->transfer_size)
    client_->OnTransferSizeUpdated(response_metadata_->transfer_size);
  CompleteRequest(*completion_status_);
}

void InterceptionJob::ResponseBodyComplete() {
  MaybeSendBufferedResponse();
}

void InterceptionJob::MaybeSendBufferedResponse() {
  if (!body_reader_ || !body_reader_->data_complete() || !completion_status_ ||
      waiting_for_resolution_ != ResolutionState::kNone) {
    return;
  }
  SendResponse(body_reader_->body(), 0);
}

void InterceptionJob::ResumeClientIfLoading() {
  if (completion_status_) {
    return;
  }
  CHECK(client_receiver_.is_bound(), base::NotFatalUntil::M162);
  if (!client_receiver_.is_bound()) {
    return;
  }
  client_receiver_.Resume();
}

void InterceptionJob::StartRequest() {
  CHECK_EQ(State::kNotStarted, state_, base::NotFatalUntil::M159);
  CHECK(!response_metadata_, base::NotFatalUntil::M159);
  completion_status_.reset();

  state_ = State::kRequestSent;

  uint32_t options = create_loader_params_->options;
  // Always enable the header client for intercepted requests. Ensures the
  // header client channel is always available, making the cookie override logic
  // robust across redirects.
  options |= network::mojom::kURLLoadOptionUseHeaderClient;

  target_factory_->CreateLoaderAndStart(
      loader_.BindNewPipeAndPassReceiver(), create_loader_params_->request_id,
      options, create_loader_params_->request,
      client_receiver_.BindNewPipeAndPassRemote(),
      create_loader_params_->traffic_annotation);
  if (base::FeatureList::IsEnabled(
          net::features::kAllowUserAgentHeaderFromScript)) {
    network_user_agent_ = GetEffectiveUserAgent(create_loader_params_->request);
  }
  client_receiver_.set_disconnect_handler(
      base::BindOnce(&InterceptionJob::Shutdown, base::Unretained(this)));

  if (priority_)
    loader_->SetPriority(priority_->first, priority_->second);
}

void InterceptionJob::CancelRequest() {
  completion_status_.reset();
  pending_redirect_.reset();
  network_user_agent_.reset();
  if (state_ == State::kNotStarted)
    return;
  client_receiver_.reset();
  body_.reset();
  loader_.reset();
  if (body_reader_) {
    body_reader_->CancelWithError(
        "Another command has cancelled the fetch request");
    body_reader_.reset();
  }
  state_ = State::kNotStarted;
}

std::unique_ptr<InterceptedRequestInfo> InterceptionJob::BuildRequestInfo(
    const network::mojom::URLResponseHeadPtr& head) {
  auto result = std::make_unique<InterceptedRequestInfo>();
  result->interception_id = current_id_;
  if (renderer_request_id_.has_value())
    result->renderer_request_id = renderer_request_id_.value();
  result->frame_id = frame_token_;
  blink::mojom::ResourceType resource_type =
      static_cast<blink::mojom::ResourceType>(
          create_loader_params_->request.resource_type);
  result->resource_type = resource_type;
  result->is_navigation =
      resource_type == blink::mojom::ResourceType::kMainFrame ||
      resource_type == blink::mojom::ResourceType::kSubFrame;

  if (head && head->headers)
    result->response_headers = head->headers;
  if (!redirected_request_id_.empty())
    result->redirected_request_id = redirected_request_id_;
  return result;
}

void InterceptionJob::FetchCookies(base::OnceClosure callback) {
  net::CookieOptions options;
  options.set_include_httponly();
  options.set_do_not_update_access_time();

  const network::ResourceRequest& request = create_loader_params_->request;
  CHECK_EQ(request.url, url_chain_.back(), base::NotFatalUntil::M159);

  // Factory isolation info takes precedence (e.g. for shared workers).
  // Only trusted factories can use per-request isolation info. Non-network
  // factories may receive renderer requests without going through CORS.
  const DevToolsCookieContext& context = create_loader_params_->cookie_context;
  const net::IsolationInfo& isolation_info =
      context.is_trusted && context.isolation_info.IsEmpty() &&
              request.trusted_params
          ? request.trusted_params->isolation_info
          : context.isolation_info;
  const url::Origin top_frame_origin =
      isolation_info.top_frame_origin().value_or(url::Origin());
  bool should_treat_as_first_party =
      GetContentClient()
          ->browser()
          ->ShouldIgnoreSameSiteCookieRestrictionsWhenTopLevel(top_frame_origin,
                                                               request.url);
  const bool is_main_frame_navigation = isolation_info.IsMainFrameRequest();
  options.set_same_site_cookie_context(
      net::cookie_util::ComputeSameSiteContextForRequest(
          request.method, url_chain_, request.site_for_cookies,
          request.request_initiator, is_main_frame_navigation,
          should_treat_as_first_party,
          request.destination ==
              network::mojom::RequestDestination::kWebIdentity));

  const std::optional<net::CookiePartitionKey> partition_key =
      net::CookiePartitionKey::FromNetworkIsolationKey(
          isolation_info.network_isolation_key(),
          isolation_info.site_for_cookies(), net::SchemefulSite(request.url),
          is_main_frame_navigation);
  if (context.force_disable_partitioned_cookies &&
      net::CookiePartitionKey::HasNonce(partition_key)) {
    // Nonced requests cannot use unpartitioned cookies either. GetCookieList
    // bypasses the network delegate, so an empty collection would allow them.
    OnGotCookies(std::move(callback), {}, {});
    return;
  }
  cookie_manager_->GetCookieList(
      request.url, options,
      context.force_disable_partitioned_cookies
          ? net::CookiePartitionKeyCollection()
          : net::CookiePartitionKeyCollection(partition_key),
      base::BindOnce(&InterceptionJob::OnGotCookies,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void InterceptionJob::NotifyClient(
    std::unique_ptr<InterceptedRequestInfo> request_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(ResolutionState::kNone, waiting_for_resolution_,
           base::NotFatalUntil::M159);
  waiting_for_resolution_ = ResolutionState::kPreparingData;
  TRACE_EVENT_BEGIN("devtools", "Fetch.requestPaused", GetNamedTrack());

  const network::ResourceRequest request = GetResourceRequestForCookies();

  const bool have_cookies = !!request_cookies_;
  const bool want_cookies = request.SendsCookies();
  CHECK(!have_cookies || want_cookies);

  const bool have_request_bodies = !request_bodies_.empty();
  const bool want_request_bodies = !!request.request_body;
  CHECK(!have_request_bodies || want_request_bodies);

  const int pending_callback_count =
      (have_cookies == want_cookies ? 0 : 1) +
      (have_request_bodies == want_request_bodies ? 0 : 1);

  if (pending_callback_count == 0) {
    CompleteNotifyingClient(std::move(request_info));
    return;
  }

  const auto weak_this = weak_ptr_factory_.GetWeakPtr();
  base::RepeatingClosure closure =
      BarrierClosure(pending_callback_count,
                     base::BindOnce(&InterceptionJob::CompleteNotifyingClient,
                                    weak_this, std::move(request_info)));
  if (have_cookies != want_cookies) {
    FetchCookies(closure);
  }
  if (have_request_bodies != want_request_bodies) {
    CHECK(!request_body_collector_);
    auto collector = RequestBodyCollector::Collect(
        *request.request_body,
        base::BindOnce(&InterceptionJob::OnGotRequestBodies, weak_this,
                       closure));
    // Collect can notify synchronously, allowing continuation to delete the
    // job.
    if (!collector || !weak_this) {
      return;
    }
    request_body_collector_ = std::move(collector);
  }
}

void InterceptionJob::OnGotCookies(
    base::OnceClosure callback,
    const net::CookieAccessResultList& cookies_with_access_result,
    const net::CookieAccessResultList& excluded_cookies) {
  request_cookies_.emplace(
      cookies_with_access_result.empty()
          ? std::string()
          : net::CanonicalCookie::BuildCookieLine(cookies_with_access_result));
  std::move(callback).Run();
}

void InterceptionJob::OnGotRequestBodies(
    base::OnceClosure callback,
    std::vector<RequestBodyCollector::BodyEntry> bodies) {
  request_bodies_ = std::move(bodies);
  request_body_collector_.reset();
  std::move(callback).Run();
}

void InterceptionJob::CompleteNotifyingClient(
    std::unique_ptr<InterceptedRequestInfo> request_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // The request may have been resolved, e.g. from Detach().
  if (waiting_for_resolution_ != ResolutionState::kPreparingData ||
      !interceptor_) {
    return;
  }
  request_info->network_request =
      protocol::NetworkHandler::CreateRequestFromResourceRequest(
          create_loader_params_->request,
          request_cookies_.value_or(std::string()), request_bodies_);

  waiting_for_resolution_ = ResolutionState::kWaitingForClient;
  interceptor_->request_intercepted_callback_.Run(std::move(request_info));
}

void InterceptionJob::CompleteRequest(
    const network::URLLoaderCompletionStatus& status) {
  client_->OnComplete(status);
  Shutdown();
}

void InterceptionJob::Shutdown() {
  if (waiting_for_resolution_ != ResolutionState::kNone) {
    // Corresponds to the TRACE_EVENT_BEGIN in NotifyClient.
    TRACE_EVENT_END("devtools", GetNamedTrack());
  }
  if (interceptor_)
    interceptor_->RemoveJob(global_req_id_, current_id_, this);
  delete this;
}

// URLLoader methods
void InterceptionJob::FollowRedirect(
    network::HttpRequestHeadersUpdateParams headers_update_params,
    const std::optional<GURL>& new_url) {
  DCHECK(!new_url.has_value()) << "Redirect with modified url was not "
                                  "supported yet. crbug.com/845683";
  CHECK_EQ(ResolutionState::kNone, waiting_for_resolution_,
           base::NotFatalUntil::M159);

  network::ResourceRequest* request = &create_loader_params_->request;
  const net::RedirectInfo& info = *response_metadata_->redirect_info;
  if (request->request_initiator &&
      (!url::IsSameOriginWith(info.new_url, request->url) &&
       !request->request_initiator->IsSameOriginWith(request->url))) {
    tainted_origin_ = true;
  }

  // Save previous headers and revert to the original ones before applying
  // any client changes.
  if (state_ == State::kRedirectReceived) {
    pending_redirect_ = PendingRedirectState{
        .headers_before_redirect = create_loader_params_->request.headers,
        .origin_header = headers_update_params.modified_headers.GetHeader(
            net::HttpRequestHeaders::kOrigin),
        .client_modified_cors_exempt_headers =
            headers_update_params.modified_cors_exempt_headers,
    };
  }
  if (headers_override_) {
    // Always revert to the first request in the chain.
    HeadersOverride::Revert(std::move(headers_override_));
  }

  bool clear_body = false;
  // Reflect changes to the request that the network service will make on
  // FollowRedirect.
  net::RedirectUtil::UpdateHttpRequest(request->url, request->method, info,
                                       headers_update_params.removed_headers,
                                       headers_update_params.modified_headers,
                                       &request->headers, &clear_body);
  // As in the network service, removals come before modifications.
  for (const std::string& name : headers_update_params.removed_headers) {
    request->cors_exempt_headers.RemoveHeader(name);
  }
  request->cors_exempt_headers.MergeFrom(
      headers_update_params.modified_cors_exempt_headers);
  // As in CorsURLLoader::FollowRedirect(), a User-Agent that the redirect
  // removes must not come back from `content_user_agent`, unless the redirect
  // also sets one.
  if (network::ContainsHeaderName(headers_update_params.removed_headers,
                                  net::HttpRequestHeaders::kUserAgent) &&
      !headers_update_params.modified_headers.HasHeader(
          net::HttpRequestHeaders::kUserAgent) &&
      !headers_update_params.modified_cors_exempt_headers.HasHeader(
          net::HttpRequestHeaders::kUserAgent)) {
    request->content_user_agent.reset();
  }

  if (clear_body) {
    request->request_body = nullptr;
    request_bodies_.clear();
  }
  request_cookies_.reset();

  request->UpdateOnRedirect(info);
  response_metadata_.reset();

  UpdateCORSFlag();

  url_chain_.push_back(create_loader_params_->request.url);

  if (interceptor_) {
    redirected_request_id_ = current_id_;
    // Pretend that each redirect hop is a new request -- this is for
    // compatibilty with URLRequestJob-based interception implementation.
    interceptor_->RemoveJob(global_req_id_, current_id_, this);
    redirect_count_++;
    if (StartJobAndMaybeNotify())
      return;
  }
  if (state_ == State::kRedirectReceived) {
    CHECK(pending_redirect_);
    ProcessFollowRedirect(*std::exchange(pending_redirect_, std::nullopt));
    return;
  }

  CHECK_EQ(State::kNotStarted, state_, base::NotFatalUntil::M159);
  StartRequest();
}

void InterceptionJob::SetPriority(net::RequestPriority priority,
                                  int32_t intra_priority_value) {
  priority_ = std::make_pair(priority, intra_priority_value);

  if (loader_)
    loader_->SetPriority(priority, intra_priority_value);
}

// URLLoaderClient methods
void InterceptionJob::OnReceiveEarlyHints(
    network::mojom::EarlyHintsPtr early_hints) {
  client_->OnReceiveEarlyHints(std::move(early_hints));
}

void InterceptionJob::OnReceiveResponse(
    network::mojom::URLResponseHeadPtr head,
    mojo::ScopedDataPipeConsumerHandle body,
    std::optional<mojo_base::BigBuffer> cached_metadata) {
  state_ = State::kResponseReceived;
  CHECK(!response_metadata_, base::NotFatalUntil::M159);
  if (!stages_.Has(InterceptionStage::kResponse)) {
    client_->OnReceiveResponse(std::move(head), std::move(body),
                               std::move(cached_metadata));
    return;
  }
  client_receiver_.Pause();
  body_ = std::move(body);
  client_side_content_decoding_types_ =
      head->client_side_content_decoding_types;

  auto request_info = BuildRequestInfo(head);
  const network::ResourceRequest& request = create_loader_params_->request;
  request_info->is_download =
      request_info->is_navigation &&
      (is_download_ ||
       download_utils::IsDownload(/*browser_context=*/nullptr, request.url,
                                  head->headers.get(), head->mime_type));

  response_metadata_ = std::make_unique<ResponseMetadata>(std::move(head));
  response_metadata_->cached_metadata = std::move(cached_metadata);

  NotifyClient(std::move(request_info));
}

void InterceptionJob::OnReceiveRedirect(
    const net::RedirectInfo& redirect_info,
    network::mojom::URLResponseHeadPtr head) {
  CHECK_EQ(State::kRequestSent, state_, base::NotFatalUntil::M159);
  state_ = State::kRedirectReceived;
  response_metadata_ = std::make_unique<ResponseMetadata>(head.Clone());
  response_metadata_->redirect_info =
      std::make_unique<net::RedirectInfo>(redirect_info);

  // Delete some headers to sync the request with what the network
  // service already did.
  RemoveUnsafeRequestHeadersOnRedirect(create_loader_params_->request.headers);
  if (headers_override_) {
    headers_override_->RemoveUnsafeOriginalHeadersOnRedirect();
  }

  if (!stages_.Has(InterceptionStage::kResponse)) {
    client_->OnReceiveRedirect(redirect_info, std::move(head));
    return;
  }

  std::unique_ptr<InterceptedRequestInfo> request_info = BuildRequestInfo(head);
  request_info->redirect_url = redirect_info.new_url.spec();
  NotifyClient(std::move(request_info));
}

void InterceptionJob::OnUploadProgress(int64_t current_position,
                                       int64_t total_size,
                                       OnUploadProgressCallback callback) {
  if (!report_upload_)
    return;
  client_->OnUploadProgress(current_position, total_size, std::move(callback));
}

void InterceptionJob::OnTransferSizeUpdated(int32_t transfer_size_diff) {
  network::RecordOnTransferSizeUpdatedUMA(
      network::OnTransferSizeUpdatedFrom::kInterceptionJob);
  if (ShouldBypassForResponse())
    client_->OnTransferSizeUpdated(transfer_size_diff);
  else
    response_metadata_->transfer_size += transfer_size_diff;
}

void InterceptionJob::StartLoadingResponseBody(
    mojo::ScopedDataPipeConsumerHandle body) {
  if (!client_side_content_decoding_types_.empty()) {
    network::ContentDecodingInterceptor::DecodeOnNetworkService(
        *GetNetworkService(), client_side_content_decoding_types_, body,
        network::ContentDecodingInterceptor::ClientType::kDevTools,
        base::DoNothing());
  }
  if (pending_response_body_pipe_callback_) {
    CHECK_EQ(State::kResponseTaken, state_, base::NotFatalUntil::M159);
    CHECK(!body_reader_, base::NotFatalUntil::M159);
    std::move(pending_response_body_pipe_callback_)
        .Run(Response::Success(), std::move(body),
             response_metadata_->head->mime_type);
    return;
  }
  CHECK_EQ(State::kResponseReceived, state_, base::NotFatalUntil::M159);
  CHECK(!ShouldBypassForResponse(), base::NotFatalUntil::M159);
  body_reader_->StartReading(std::move(body));
}

void InterceptionJob::OnComplete(
    const network::URLLoaderCompletionStatus& status) {
  CHECK(!completion_status_, base::NotFatalUntil::M162);
  completion_status_ = status;
  // No need to listen to the channel any more, so just reset it, so if the pipe
  // is closed by the other end, |shutdown| isn't run.
  client_receiver_.reset();
  loader_.reset();

  if (!response_metadata_) {
    // If we haven't seen response and get an error completion,
    // treat it as a response and intercept (provided response are
    // being intercepted).
    if (!stages_.Has(InterceptionStage::kResponse) || !status.error_code) {
      CompleteRequest(status);
      return;
    }
    response_metadata_ = std::make_unique<ResponseMetadata>();
    auto request_info = BuildRequestInfo(nullptr);
    request_info->response_error_code = status.error_code;
    NotifyClient(std::move(request_info));
    return;
  }
  // Keep completion until DevTools resolves the interception. A buffered
  // response also needs body EOF before it can be forwarded.
  DCHECK(state_ == State::kResponseReceived || state_ == State::kResponseTaken)
      << "Unexpected state " << static_cast<int>(state_);
  // Continuing before body EOF is handled by MaybeSendBufferedResponse().
  // TODO(crbug.com/560017318): Consider making this remaining invariant a
  // CHECK.
  DCHECK(waiting_for_resolution_ != ResolutionState::kNone || body_reader_);
  MaybeSendBufferedResponse();
}

void InterceptionJob::OnLoaderCreated(
    mojo::PendingReceiver<network::mojom::TrustedHeaderClient>
        header_client_receiver,
    mojo::PendingRemote<network::mojom::TrustedHeaderClient> header_client) {
  header_client_receiver_.reset();
  header_client_receiver_.Bind(std::move(header_client_receiver));
  if (header_client) {
    header_client_.reset();
    header_client_.Bind(std::move(header_client));

    // Use a WeakPtr for safety. A race is possible where the main request is
    // completed or cancelled (destroying this job) before the disconnect
    // handler for this separate pipe has a chance to run.
    header_client_.set_disconnect_handler(
        base::BindOnce(&InterceptionJob::OnTargetHeaderClientDisconnect,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

void InterceptionJob::OnTargetHeaderClientDisconnect() {
  // The downstream per-request client has disconnected. Forwarding
  // OnBeforeSendHeaders events to it is no longer possible. The remote is
  // simply reset, as the job's lifecycle is bound to the main URLLoader
  // and URLLoaderClient pipes.
  header_client_.reset();
}

void InterceptionJob::OnBeforeSendHeaders(
    const GURL& request_url,
    const net::HttpRequestHeaders& headers,
    OnBeforeSendHeadersCallback callback) {
  if (header_client_) {
    // Use a WeakPtr for safety. The InterceptionJob can be destroyed if the
    // main request is cancelled while waiting for this asynchronous callback
    // from the downstream client.
    OnBeforeSendHeadersCallback wrapped_callback = base::BindOnce(
        &InterceptionJob::OnTargetHeaderClientBeforeSendHeadersComplete,
        weak_ptr_factory_.GetWeakPtr(), headers, std::move(callback));
    header_client_->OnBeforeSendHeaders(request_url, headers,
                                        std::move(wrapped_callback));
    return;
  }

  if (!headers_override_ ||
      !headers_override_->overridden_cookie().has_value()) {
    std::move(callback).Run(net::OK, headers, std::nullopt);
    return;
  }

  // A targeted override is applied for the Cookie header only. Other headers
  // from the DevTools `continueRequest` command are not reapplied at this
  // stage. Modifications to general headers are correctly propagated through
  // the network stack. The Cookie header is a unique exception, as the network
  // stack unconditionally overwrites it with values from the browser's cookie
  // store. This late-stage override ensures the DevTools-provided cookie value
  // has the final authority.
  net::HttpRequestHeaders final_headers = headers;
  final_headers.SetHeader(net::HttpRequestHeaders::kCookie,
                          headers_override_->overridden_cookie().value());
  std::move(callback).Run(net::OK, final_headers, std::nullopt);
}

void InterceptionJob::OnHeadersReceived(
    const std::string& headers,
    const net::IPEndPoint& endpoint,
    const std::optional<net::SSLInfo>& ssl_info,
    OnHeadersReceivedCallback callback) {
  // If a downstream client exists, delegate the responsibility of handling the
  // event and invoking the callback entirely to it.
  if (header_client_) {
    header_client_->OnHeadersReceived(headers, endpoint, ssl_info,
                                      std::move(callback));
    return;
  }

  // If there is no downstream client, this job is responsible for un-pausing
  // the request.
  std::move(callback).Run(net::OK, std::nullopt, std::nullopt);
}

void InterceptionJob::OnTargetHeaderClientBeforeSendHeadersComplete(
    const net::HttpRequestHeaders& original_headers,
    OnBeforeSendHeadersCallback original_callback,
    int result_from_target,
    const std::optional<net::HttpRequestHeaders>& headers_from_target,
    std::optional<base::DictValue> extended_net_log_events) {
  // If the downstream client (e.g., an extension) blocked or cancelled the
  // request, we must respect that decision and forward the result immediately.
  if (result_from_target != net::OK) {
    std::move(original_callback)
        .Run(result_from_target, headers_from_target, std::nullopt);
    return;
  }

  if (!headers_override_ ||
      !headers_override_->overridden_cookie().has_value()) {
    std::move(original_callback)
        .Run(result_from_target, headers_from_target, std::nullopt);
    return;
  }

  // A targeted override is applied for the Cookie header only. Other headers
  // from the DevTools `continueRequest` command are not reapplied at this
  // stage. Modifications to general headers are correctly propagated through
  // the network stack. The Cookie header is a unique exception, as the network
  // stack unconditionally overwrites it with values from the browser's cookie
  // store. This late-stage override ensures the DevTools-provided cookie value
  // has the final authority.
  net::HttpRequestHeaders final_headers =
      headers_from_target.value_or(original_headers);
  final_headers.SetHeader(net::HttpRequestHeaders::kCookie,
                          headers_override_->overridden_cookie().value());
  std::move(original_callback)
      .Run(result_from_target, final_headers, std::nullopt);
}

void InterceptionJob::OnAuthRequest(
    const net::AuthChallengeInfo& auth_info,
    DevToolsURLLoaderInterceptor::HandleAuthRequestCallback callback) {
  CHECK_EQ(kRequestSent, state_, base::NotFatalUntil::M159);
  CHECK(pending_auth_callback_.is_null(), base::NotFatalUntil::M159);
  CHECK_EQ(ResolutionState::kNone, waiting_for_resolution_,
           base::NotFatalUntil::M159);
  CHECK(CanHandleAuth(), base::NotFatalUntil::M160);

  state_ = State::kAuthRequired;
  auto request_info = BuildRequestInfo(nullptr);
  request_info->auth_challenge =
      std::make_unique<net::AuthChallengeInfo>(auth_info);
  pending_auth_callback_ = std::move(callback);
  NotifyClient(std::move(request_info));
}

}  // namespace content
