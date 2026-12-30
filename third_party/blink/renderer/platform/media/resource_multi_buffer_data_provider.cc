// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/media/resource_multi_buffer_data_provider.h"

#include <stddef.h>

#include <algorithm>
#include <utility>

#include "base/feature_list.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/notimplemented.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "media/base/media_switches.h"
#include "net/base/net_errors.h"
#include "net/http/http_byte_range.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_util.h"
#include "services/network/public/cpp/cors/cors.h"
#include "services/network/public/mojom/cors.mojom-blink.h"
#include "services/network/public/mojom/fetch_api.mojom-blink.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/public/platform/web_network_state_notifier.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/public/platform/web_url_error.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/public/web/web_associated_url_loader.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/media/cache_util.h"
#include "third_party/blink/renderer/platform/media/resource_fetch_context.h"
#include "third_party/blink/renderer/platform/media/url_index.h"
#include "third_party/blink/renderer/platform/network/http_names.h"
#include "third_party/blink/renderer/platform/network/http_parsers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

ResourceMultiBufferDataProvider::RedirectState GetInitialRedirectState(
    const UrlData& url_data) {
  return {
      .max_origin_relation =
          net::GetOriginRelation(GURL(url_data.request_url()),
                                 url_data.security_origin()->ToUrlOrigin()),
      .service_worker_mode = url_data.service_worker_mode(),
  };
}

bool HasNonIdentityContentEncoding(const WebURLResponse& response) {
  const std::string content_encoding =
      response.HttpHeaderField("Content-Encoding").Utf8();
  net::HttpUtil::ValuesIterator it(content_encoding, ',');
  while (it.GetNext()) {
    if (!base::EqualsCaseInsensitiveASCII(it.value(), "identity")) {
      return true;
    }
  }
  return false;
}

bool IsCompatibleEncodedOkLength(const UrlData& url_data,
                                 int64_t content_length) {
  if (url_data.encoded_content_length() != kPositionNotSpecified) {
    return url_data.encoded_content_length() == content_length;
  }
  return url_data.length() == kPositionNotSpecified;
}

bool IsRedirectError(int reason) {
  return reason == net::ERR_TOO_MANY_REDIRECTS ||
         reason == net::ERR_INVALID_REDIRECT ||
         reason == net::ERR_UNSAFE_REDIRECT;
}

bool IsInvalidTargetUrlError(int reason) {
  return reason == net::ERR_INVALID_URL ||
         reason == net::ERR_DISALLOWED_URL_SCHEME ||
         reason == net::ERR_UNKNOWN_URL_SCHEME ||
         reason == net::ERR_UNSAFE_PORT;
}

bool IsSameOriginWithFrame(const KURL& url,
                           const SecurityOrigin& security_origin) {
  return !url.IsEmpty() &&
         security_origin.IsSameOriginWith(SecurityOrigin::Create(url).get());
}

// Returns true if `url` is same-origin with `security_origin`, or is an HTTP
// URL on the same host that mixed-content autoupgrade could upgrade to an HTTPS
// `security_origin`.
bool IsSameOriginOrHttpsUpgradeToFrame(const KURL& url,
                                       const SecurityOrigin& security_origin) {
  if (IsSameOriginWithFrame(url, security_origin)) {
    return true;
  }
  if (!url.ProtocolIs("http") || security_origin.IsOpaque() ||
      security_origin.Protocol() != "https" ||
      url.Host() != security_origin.Host()) {
    return false;
  }
  KURL upgraded(url);
  upgraded.SetProtocol("https");
  return security_origin.IsSameOriginWith(
      SecurityOrigin::Create(upgraded).get());
}

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(MediaMultiBufferServiceWorkerResponseType)
enum class MultiBufferServiceWorkerResponseType {
  kNonOpaque = 0,
  kOpaqueInitialDirect = 1,
  kOpaqueInitialRedirected = 2,
  kOpaqueInitialUnverified = 3,
  kOpaqueFollowUp = 4,
  kMaxValue = kOpaqueFollowUp,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/media/enums.xml:MediaMultiBufferServiceWorkerResponseType)

bool FollowedHiddenServiceWorkerRedirect(
    const WebURLResponse& response,
    const ResourceMultiBufferDataProvider::RedirectState& redirect_state) {
  return (response.WasFetchedViaServiceWorker() &&
          response.ToResourceResponse().UrlListViaServiceWorker().size() > 1) ||
         (redirect_state.had_service_worker_redirect &&
          redirect_state.had_non_service_worker_redirect);
}

MultiBufferServiceWorkerResponseType ClassifyMultiBufferServiceWorkerResponse(
    const WebURLResponse& response,
    const ResourceMultiBufferDataProvider::RedirectState& redirect_state,
    bool is_cors_cross_origin,
    bool is_follow_up) {
  if (!is_cors_cross_origin) {
    return MultiBufferServiceWorkerResponseType::kNonOpaque;
  }
  if (is_follow_up) {
    return MultiBufferServiceWorkerResponseType::kOpaqueFollowUp;
  }
  if (response.WasFetchedViaServiceWorker() &&
      (!response.HasRangeRequested() ||
       response.GetServiceWorkerResponseSource() ==
           network::mojom::FetchResponseSource::kCacheStorage)) {
    return MultiBufferServiceWorkerResponseType::kOpaqueInitialUnverified;
  }
  if (FollowedHiddenServiceWorkerRedirect(response, redirect_state)) {
    return MultiBufferServiceWorkerResponseType::kOpaqueInitialRedirected;
  }
  return MultiBufferServiceWorkerResponseType::kOpaqueInitialDirect;
}

// An unmodified `fetch(event.request)` passthrough inside a service worker
// preserves the privileged no-CORS `Range` header set by `Start()`, so
// `response.HasRangeRequested()` is true and `GetServiceWorkerResponseSource()`
// is `kNetwork` or `kHttpCache` (or `kUnspecified` when a `RaceNetworkRequest`
// wins the race, since it forwards the browser's unmodified network response
// directly with `was_fetched_via_service_worker = true`). Any `RequestInit`
// modification (such as changing `credentials`, `method`, `body`, `headers`,
// `cache`, or `referrerPolicy`) or header mutation strips `Range` per the Fetch
// spec (and constructed `new Response()` responses also leave
// `HasRangeRequested()` false). `CacheStorage` responses (`kCacheStorage`) may
// persist `HasRangeRequested() == true` from an earlier load, so they are
// always treated as unverified because they cannot be verified to match the
// live request's parameters.
//
// Likewise, an opaque response involving a service worker that followed a
// redirect outside the service worker's synthetic redirect (either a
// server-side redirect inside `fetch(event.request)` where the service worker
// URL list has more than one entry, or a non-service-worker HTTP redirect
// following a service worker `Response.redirect()`) pins a hidden post-redirect
// URL in `UrlData::data_origin_`. Treat it as unverified (single-stream-only)
// while `kDisallowRedirectedOpaqueServiceWorkerMediaRanges` (and
// `media::kDisallowMixedOpaqueMediaResponses`) are enabled so a service worker
// cannot use `UrlData::CanAcceptDataFrom()`'s exact-URL comparison as an
// equality oracle on the hidden redirect target (crbug.com/600680942).
bool IsUnverifiedOpaqueServiceWorkerResponse(
    const WebURLResponse& response,
    bool is_cors_cross_origin,
    const ResourceMultiBufferDataProvider::RedirectState& redirect_state) {
  if (!is_cors_cross_origin) {
    return false;
  }
  const bool was_fetched_via_service_worker =
      response.WasFetchedViaServiceWorker();
  if (!was_fetched_via_service_worker &&
      !redirect_state.had_service_worker_redirect) {
    return false;
  }
  if (was_fetched_via_service_worker &&
      (!response.HasRangeRequested() ||
       response.GetServiceWorkerResponseSource() ==
           network::mojom::FetchResponseSource::kCacheStorage)) {
    return base::FeatureList::IsEnabled(
        media::kDisallowMixedOpaqueMediaResponses);
  }
  if (!FollowedHiddenServiceWorkerRedirect(response, redirect_state)) {
    return false;
  }
  return base::FeatureList::IsEnabled(
             kDisallowRedirectedOpaqueServiceWorkerMediaRanges) &&
         base::FeatureList::IsEnabled(
             media::kDisallowMixedOpaqueMediaResponses);
}

// Unverified opaque service worker responses are only allowed as a single
// initial stream from byte 0; any follow-up or spliced response must be
// rejected before length checks (crbug.com/587488702, crbug.com/594611406).
bool IsDisallowedOpaqueServiceWorkerFollowUp(
    const UrlData& old_url_data,
    const UrlData& destination_url_data,
    bool is_unverified_response,
    int64_t byte_pos,
    bool has_buffered_data) {
  if (!is_unverified_response &&
      !old_url_data.HasUnverifiedOpaqueServiceWorkerResponse() &&
      !destination_url_data.HasUnverifiedOpaqueServiceWorkerResponse()) {
    return false;
  }
  if (byte_pos <= 0 && !has_buffered_data &&
      !old_url_data.data_origin().has_value() &&
      !destination_url_data.data_origin().has_value()) {
    return false;
  }
  return base::FeatureList::IsEnabled(
      media::kDisallowMixedOpaqueMediaResponses);
}

}  // namespace

// Defers Accept-Encoding injection to the network layer for media range
// requests so service workers run before the user-agent header is added.
// TODO(crbug.com/510987448): Remove this kill switch after the new behavior has
// shipped to stable without regressions.
BASE_FEATURE(kDeferMediaAcceptEncodingInjection,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Requires single-stream loading (disallowing follow-up range requests) for
// opaque cross-origin media responses involving a Service Worker that followed
// a hidden redirect (crbug.com/600680942).
// TODO(crbug.com/600680942): Remove this kill switch after the new behavior has
// shipped to stable without regressions.
BASE_FEATURE(kDisallowRedirectedOpaqueServiceWorkerMediaRanges,
             base::FEATURE_ENABLED_BY_DEFAULT);

// The number of milliseconds to wait before retrying a failed load.
const int kLoaderFailedRetryDelayMs = 250;

// Each retry, add this many MS to the delay.
// total delay is:
// (kLoaderPartialRetryDelayMs +
//  kAdditionalDelayPerRetryMs * (kMaxRetries - 1) / 2) * kMaxretries = 29250 ms
const int kAdditionalDelayPerRetryMs = 50;

// The number of milliseconds to wait before retrying when the server
// decides to not give us all the data at once.
const int kLoaderPartialRetryDelayMs = 25;

const int kHttpOK = 200;
const int kHttpPartialContent = 206;
const int kHttpRangeNotSatisfiable = 416;

ResourceMultiBufferDataProvider::ResourceMultiBufferDataProvider(
    UrlData* url_data,
    MultiBufferBlockId pos,
    bool is_client_audio_element,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner)
    : pos_(pos),
      url_data_(url_data),
      retries_(0),
      cors_mode_(url_data->cors_mode()),
      redirect_state_(GetInitialRedirectState(*url_data)),
      is_client_audio_element_(is_client_audio_element),
      task_runner_(std::move(task_runner)) {
  DCHECK(url_data_) << " pos = " << pos;
  DCHECK_GE(pos, 0);
}

ResourceMultiBufferDataProvider::~ResourceMultiBufferDataProvider() {
  base::UmaHistogramCustomCounts(
      "Media.Network.TotalBytesReceived.SRC",
      base::saturated_cast<int>(total_bytes_received_), 1024, 1073741824, 100);
}

void ResourceMultiBufferDataProvider::Start() {
  DVLOG(1) << __func__ << " @ " << byte_pos();
  redirect_state_ = GetInitialRedirectState(*url_data_);
  received_data_ = false;

  if (url_data_->length() > 0 && byte_pos() >= url_data_->length()) {
    task_runner_->PostTask(
        FROM_HERE, blink::BindOnce(&ResourceMultiBufferDataProvider::Terminate,
                                   weak_factory_.GetWeakPtr()));
    return;
  }

  // Unverified opaque service worker responses are only permitted as a single
  // initial stream from byte 0 (see `IsDisallowedOpaqueServiceWorkerFollowUp`).
  // Fail before creating a URL loader so no follow-up `Range` request can reach
  // a service worker and expose buffered or seek offsets (crbug.com/599756713).
  if (url_data_->HasUnverifiedOpaqueServiceWorkerResponse() &&
      base::FeatureList::IsEnabled(media::kDisallowMixedOpaqueMediaResponses)) {
    task_runner_->PostTask(FROM_HERE,
                           blink::BindOnce(&UrlData::Fail, url_data_));
    return;
  }

  if (url_data_->frame_origin_policy() ==
          media::DataSource::FrameOriginPolicy::kBlock &&
      IsSameOriginOrHttpsUpgradeToFrame(url_data_->request_url(),
                                        *url_data_->security_origin())) {
    task_runner_->PostTask(FROM_HERE,
                           blink::BindOnce(&UrlData::Fail, url_data_));
    return;
  }

  // Prepare the request.
  WebURLRequest request(url_data_->request_url());
  if (url_data_->service_worker_mode() == UrlData::ServiceWorkerMode::kSkip) {
    request.SetSkipServiceWorker(true);
  }
  request.SetRequestContext(is_client_audio_element_
                                ? mojom::blink::RequestContextType::AUDIO
                                : mojom::blink::RequestContextType::VIDEO);
  request.SetRequestDestination(
      is_client_audio_element_
          ? network::mojom::blink::RequestDestination::kAudio
          : network::mojom::blink::RequestDestination::kVideo);

  request.SetHttpHeaderField(
      WebString::FromUtf8(net::HttpRequestHeaders::kRange),
      WebString::FromUtf8(
          net::HttpByteRange::RightUnbounded(byte_pos()).GetHeaderValue()));

  // We would like to send an if-match header with the request to
  // tell the remote server that we really can't handle files other
  // than the one we already started playing. Unfortunately, doing
  // so will disable the http cache, and possibly other proxies
  // along the way. See crbug.com/41185060 and crbug.com/41300485 for more
  // information.

  if (url_data_->encoding_mode() ==
      media::DataSource::EncodingMode::kAllowGzip) {
    // Override range requests' default identity encoding for manifests or
    // when explicitly requested.
    request.SetHttpHeaderField(
        WebString::FromUtf8(net::HttpRequestHeaders::kAcceptEncoding),
        WebString("gzip, identity;q=1, *;q=0"));
  } else if (!base::FeatureList::IsEnabled(
                 kDeferMediaAcceptEncodingInjection)) {
    request.SetHttpHeaderField(
        WebString::FromUtf8(net::HttpRequestHeaders::kAcceptEncoding),
        WebString("identity;q=1, *;q=0"));
  }

  // Start resource loading.
  WebAssociatedURLLoaderOptions options;
  if (url_data_->cors_mode() != UrlData::CORS_UNSPECIFIED) {
    options.expose_all_response_headers = true;
    // The author header set is empty, no preflight should go ahead.
    options.preflight_policy =
        network::mojom::blink::CorsPreflightPolicy::kPreventPreflight;

    request.SetMode(network::mojom::blink::RequestMode::kCors);
    if (url_data_->cors_mode() != UrlData::CORS_USE_CREDENTIALS) {
      request.SetCredentialsMode(
          network::mojom::blink::CredentialsMode::kSameOrigin);
    }
  }

  if (url_data_->HasFailed()) {
    task_runner_->PostTask(FROM_HERE,
                           blink::BindOnce(&UrlData::Fail, url_data_));
    return;
  }

  active_loader_ =
      url_data_->url_index()->fetch_context()->CreateUrlLoader(options);
  active_loader_->LoadAsynchronously(request, this);
}

/////////////////////////////////////////////////////////////////////////////
// MultiBuffer::DataProvider implementation.
MultiBufferBlockId ResourceMultiBufferDataProvider::Tell() const {
  return pos_;
}

bool ResourceMultiBufferDataProvider::Available() const {
  if (fifo_.empty())
    return false;
  if (fifo_.back()->end_of_stream())
    return true;
  if (fifo_.front()->size() == static_cast<size_t>(block_size())) {
    return true;
  }
  return false;
}

int64_t ResourceMultiBufferDataProvider::AvailableBytes() const {
  int64_t bytes = 0;
  for (const auto& i : fifo_) {
    if (i->end_of_stream())
      break;
    bytes += i->size();
  }
  return bytes;
}

scoped_refptr<media::DataBuffer> ResourceMultiBufferDataProvider::Read() {
  DCHECK(Available());
  scoped_refptr<media::DataBuffer> ret = fifo_.front();
  fifo_.pop_front();
  ++pos_;
  return ret;
}

void ResourceMultiBufferDataProvider::SetDeferred(bool deferred) {
  if (active_loader_) {
    active_loader_->SetDefersLoading(deferred);
  }
}

/////////////////////////////////////////////////////////////////////////////
// WebAssociatedURLLoaderClient implementation.

bool ResourceMultiBufferDataProvider::WillFollowRedirect(
    const WebURL& new_url,
    const WebURLResponse& redirect_response) {
  DVLOG(1) << "willFollowRedirect";
  if (url_data_->HasFailed()) {
    FailForInvalidResponse(/*cross_origin_failure=*/false);
    return false;  // "this" may be deleted now.
  }

  // An unverified opaque service worker response is only allowed as a single
  // initial stream from byte 0. Reject any follow-up redirect on an already
  // unverified `url_data_`, as well as any follow-up redirect on an opaque
  // `url_data_` that combines a service worker redirect with a
  // non-service-worker redirect, before inspecting
  // `has_cross_origin_redirect()` or issuing a request to `new_url`.
  const bool has_buffered_data = HasBufferedData();
  const bool is_follow_up = byte_pos() > 0 || has_buffered_data ||
                            url_data_->data_origin().has_value();
  if (is_follow_up) {
    const bool will_have_mixed_service_worker_redirect =
        redirect_response.WasFetchedViaServiceWorker()
            ? redirect_state_.had_non_service_worker_redirect
            : redirect_state_.had_service_worker_redirect;
    const bool is_disallowed_mixed_redirect =
        !url_data_->HasUnverifiedOpaqueServiceWorkerResponse() &&
        url_data_->is_cors_cross_origin() &&
        will_have_mixed_service_worker_redirect &&
        base::FeatureList::IsEnabled(
            kDisallowRedirectedOpaqueServiceWorkerMediaRanges);
    if (IsDisallowedOpaqueServiceWorkerFollowUp(
            *url_data_, *url_data_, is_disallowed_mixed_redirect, byte_pos(),
            has_buffered_data)) {
      FailForInvalidResponse(/*cross_origin_failure=*/true);
      return false;  // "this" may be deleted now.
    }
  }

  // Note: Initial `data:` media loads bypass MultiBuffer (handled directly by
  // `media::MemoryDataSource` and `media::HlsDataSourceProviderImpl`), and
  // `//net` blocks network HTTP redirects to `data:` URLs in
  // `URLRequestJob::CanFollowRedirect()`. However, `new_url` can still be a
  // `data:` URL here via extension `declarativeNetRequest` / `webRequest`
  // redirect rules (e.g., MV3 content blockers rewriting media requests to
  // blank `data:` payloads; see crbug.com/587484147) or Service Worker
  // synthetic redirects (`Response.redirect('data:...', 302)`).
  const KURL& previous_url = redirect_state_.redirects_to.IsEmpty()
                                 ? url_data_->request_url()
                                 : redirect_state_.redirects_to;
  const auto frame_origin_policy = url_data_->frame_origin_policy();
  if (frame_origin_policy != media::DataSource::FrameOriginPolicy::kAllow &&
      IsSameOriginOrHttpsUpgradeToFrame(new_url,
                                        *url_data_->security_origin())) {
    if (frame_origin_policy == media::DataSource::FrameOriginPolicy::kBlock ||
        redirect_state_.has_cross_origin_redirect ||
        !IsSameOriginWithFrame(previous_url, *url_data_->security_origin())) {
      active_loader_.reset();
      url_data_->Fail();
      return false;  // "this" may be deleted now.
    }
  }
  if (!SecurityOrigin::AreSameOrigin(previous_url, new_url)) {
    // This test is vital for security! In no-cors mode, if `url_data_` did not
    // follow a cross-origin redirect on its initial response and already has a
    // pinned `data_origin()` or buffered data, reject any subsequent
    // cross-origin redirect immediately before following it or updating
    // `valid_until_`.
    if (cors_mode_ == UrlData::CORS_UNSPECIFIED &&
        !url_data_->has_cross_origin_redirect() &&
        (url_data_->data_origin().has_value() || HasBufferedData())) {
      active_loader_.reset();
      url_data_->Fail();
      return false;  // "this" may be deleted now.
    }
    redirect_state_.has_cross_origin_redirect = true;
  }

  redirect_state_.redirects_to = new_url;
  redirect_state_.max_origin_relation = std::max(
      redirect_state_.max_origin_relation,
      net::GetOriginRelation(GURL(redirect_state_.redirects_to),
                             url_data_->security_origin()->ToUrlOrigin()));
  // Matching `ResourceLoader::WillFollowRedirect`, bypass Service Workers on
  // retargeted follow-up range requests once any redirect hop was not
  // generated by a Service Worker, while still allowing Service Workers to
  // intercept synthetic offline redirects (`Response.redirect(...)`). Gated on
  // `kDisallowMixedOpaqueMediaResponses` so Finch can roll back Service Worker
  // range-request changes together if needed.
  if (base::FeatureList::IsEnabled(media::kDisallowMixedOpaqueMediaResponses)) {
    if (redirect_response.WasFetchedViaServiceWorker()) {
      redirect_state_.had_service_worker_redirect = true;
    } else {
      redirect_state_.had_non_service_worker_redirect = true;
      redirect_state_.service_worker_mode = UrlData::ServiceWorkerMode::kSkip;
    }
  }

  url_data_->set_valid_until(base::Time::Now() +
                             GetCacheValidUntil(redirect_response));
  return true;
}

void ResourceMultiBufferDataProvider::DidSendData(
    uint64_t bytes_sent,
    uint64_t total_bytes_to_be_sent) {
  NOTIMPLEMENTED();
}

void ResourceMultiBufferDataProvider::DidReceiveResponse(
    const WebURLResponse& response) {
#if DCHECK_IS_ON()
  std::string version;
  switch (response.HttpVersion()) {
    case WebURLResponse::kHTTPVersion_0_9:
      version = "0.9";
      break;
    case WebURLResponse::kHTTPVersion_1_0:
      version = "1.0";
      break;
    case WebURLResponse::kHTTPVersion_1_1:
      version = "1.1";
      break;
    case WebURLResponse::kHTTPVersion_2_0:
      version = "2.1";
      break;
    case WebURLResponse::kHTTPVersionUnknown:
      version = "unknown";
      break;
  }
  DVLOG(1) << "didReceiveResponse: HTTP/" << version << " "
           << response.HttpStatusCode();
#endif
  DCHECK(active_loader_);

  if (url_data_->HasFailed()) {
    FailForInvalidResponse(/*cross_origin_failure=*/false);
    return;  // "this" may be deleted now.
  }

  // Keep a reference to `url_data_` across `GetByUrl()` and `TryInsert()`. If
  // `UrlIndex` holds the sole reference to `url_data_` and `TryInsert()`
  // replaces it with a new `UrlData` for the same key, `url_data_` (which owns
  // `this` via `multibuffer()`) would otherwise be destroyed before ownership
  // of `this` is transferred below.
  scoped_refptr<UrlData> old_url_data(url_data_.get());
  scoped_refptr<UrlData> destination_url_data(url_data_.get());

  // Get the response URL and opacity before selecting `destination_url_data`
  // since a service worker redirect (`Response.redirect(...)`) whose final
  // response is an opaque service worker response must stay unindexed rather
  // than looking up or mutating a shared `UrlIndex` entry. Normally we would
  // just use ResponseUrl(), but ResourceMultiBufferDataProvider disallows
  // mixing constructed responses (new Response()) and native server responses,
  // even if they have the same response URL.
  const bool was_fetched_via_service_worker =
      response.WasFetchedViaServiceWorker();
  const KURL hop_request_url = redirect_state_.redirects_to.IsEmpty()
                                   ? old_url_data->request_url()
                                   : redirect_state_.redirects_to;
  bool is_service_worker_substituted =
      redirect_state_.had_service_worker_redirect;
  const bool is_basic_or_default_response =
      response.GetType() == network::mojom::FetchResponseType::kBasic ||
      response.GetType() == network::mojom::FetchResponseType::kDefault;
  bool has_trusted_service_worker_url_list = false;
  KURL response_url;
  if (was_fetched_via_service_worker) {
    was_fetched_via_service_worker_ = true;
    if (response.HasUrlListViaServiceWorker()) {
      const KURL sw_response_url = response.ResponseUrl();
      // A `kBasic` or `kDefault` service worker response is either same-origin
      // or a synthetic `new Response()`. Passing a synthetic `new Response()`
      // through `fetch(cross_origin_url)` (and Cache Storage) copies the
      // request URL onto its URL list even though the service worker authored
      // the bytes. Ignore cross-origin URLs on such responses (treating them
      // like a direct `new Response()` with a null `KURL()`) so they cannot
      // claim a cross-origin `data_origin_` (crbug.com/597761671).
      if (is_basic_or_default_response && sw_response_url.IsValid() &&
          !old_url_data->security_origin()->IsSameOriginWith(
              SecurityOrigin::Create(sw_response_url).get())) {
        is_service_worker_substituted = true;
      } else {
        has_trusted_service_worker_url_list = true;
        response_url = sw_response_url;
        if (!EqualIgnoringFragmentIdentifier(
                KURL(response.InitialUrlViaServiceWorker()), hop_request_url)) {
          is_service_worker_substituted = true;
        }
      }
    } else {
      is_service_worker_substituted = true;
    }
  } else {
    response_url = response.ResponseUrl();
  }
  // Treat a request whose redirect chain included a Service Worker hop as
  // Service-Worker-involved even if the final response came from the network,
  // so a Service Worker cannot splice a different same-origin URL via a
  // mid-stream `Response.redirect()` that falls back to the network
  // (crbug.com/592649364). Keep `was_fetched_via_service_worker` separate for
  // extracting `response_url` via `HasUrlListViaServiceWorker()`.
  const bool has_service_worker_involvement =
      was_fetched_via_service_worker ||
      redirect_state_.had_service_worker_redirect;
  const bool is_opaque_response =
      network::cors::IsCorsCrossOriginResponseType(response.GetType());

  const auto frame_origin_policy = old_url_data->frame_origin_policy();
  if (frame_origin_policy != media::DataSource::FrameOriginPolicy::kAllow &&
      IsSameOriginWithFrame(response_url, *old_url_data->security_origin())) {
    const bool block_response =
        frame_origin_policy == media::DataSource::FrameOriginPolicy::kBlock ||
        redirect_state_.has_cross_origin_redirect ||
        !IsSameOriginOrHttpsUpgradeToFrame(old_url_data->request_url(),
                                           *old_url_data->security_origin());
    if (block_response) {
      FailForInvalidResponse(/*cross_origin_failure=*/false);
      return;  // "this" may be deleted now.
    }
  }

  const bool had_redirect = !redirect_state_.redirects_to.IsEmpty();
  if (had_redirect) {
    const KURL redirects_to = std::move(redirect_state_.redirects_to);
    redirect_state_.redirects_to = KURL();
    const net::OriginRelation final_relation = net::GetOriginRelation(
        GURL(redirects_to), url_data_->security_origin()->ToUrlOrigin());
    const bool is_opaque_service_worker_redirect =
        has_service_worker_involvement &&
        (is_opaque_response || (cors_mode_ == UrlData::CORS_UNSPECIFIED &&
                                redirect_state_.has_cross_origin_redirect));
    // Matching `services/network/sec_header_helpers.cc`,
    // `net/cookies/cookie_util.cc`, and
    // `CorsURLLoader::CalculateResponseTainting`, a redirect chain that bounces
    // back closer to `security_origin()`
    // (`final_relation < max_origin_relation`, e.g. `cross-site ->
    // same-origin`, `cross-site -> same-site`, or `same-site -> same-origin`),
    // a no-cors cross-origin redirect to a target where `security_origin()` has
    // direct read access (e.g. `GrantUniversalAccess()` or extension host
    // permissions, where `CorsURLLoader` marks the redirected response
    // `kOpaque` via `tainted_origin` while a direct follow-up request would be
    // `kBasic`), or a redirect involving an opaque service worker response must
    // stay unindexed and replay `old_url_data->request_url()` on follow-up
    // range requests, while retargeting all normal forward redirects onto
    // `UrlIndex`.
    const bool must_use_original_url =
        final_relation < redirect_state_.max_origin_relation ||
        old_url_data->has_original_request_url() ||
        old_url_data->HasOpaqueServiceWorkerResponse() ||
        is_opaque_service_worker_redirect ||
        (cors_mode_ == UrlData::CORS_UNSPECIFIED &&
         redirect_state_.has_cross_origin_redirect &&
         url_data_->security_origin()->CanReadContent(redirects_to));
    if (must_use_original_url) {
      if (!old_url_data->has_original_request_url() ||
          redirects_to != old_url_data->url()) {
        // Unindexed UrlData replays from `old_url_data->request_url()`, so
        // preserve `frame_origin_policy` rather than tightening
        // `kBlockCrossOriginRedirects` to `kBlock` (which would fail replays in
        // `Start()` or on initial same-origin hops).
        destination_url_data = url_data_->url_index()->NewUnindexedUrlData(
            redirects_to, cors_mode_, url_data_->cache_lookup_mode(),
            url_data_->security_origin(), url_data_->encoding_mode(),
            old_url_data->service_worker_mode(), old_url_data->request_url(),
            frame_origin_policy);
      }
    } else {
      // Skip the UrlIndex lookup for opaque redirects so they cannot collide
      // with or mutate an existing cached entry for the destination URL.
      const bool skip_cache_lookup =
          (is_opaque_response || old_url_data->is_cors_cross_origin()) &&
          base::FeatureList::IsEnabled(kDisallowOpaqueMediaUrlIndexing);
      const auto destination_frame_origin_policy =
          (frame_origin_policy == media::DataSource::FrameOriginPolicy::
                                      kBlockCrossOriginRedirects &&
           redirect_state_.has_cross_origin_redirect)
              ? media::DataSource::FrameOriginPolicy::kBlock
              : frame_origin_policy;
      destination_url_data = url_data_->url_index()->GetByUrl(
          redirects_to, cors_mode_,
          skip_cache_lookup ? UrlData::kCacheDisabled
                            : url_data_->cache_lookup_mode(),
          url_data_->security_origin(), url_data_->encoding_mode(),
          redirect_state_.service_worker_mode, destination_frame_origin_policy);
    }
  }

  // This test is vital for security! Ensure that both the original UrlData and
  // any redirect destination UrlData (including flags propagated from
  // `old_url_data` in `RedirectTo()`) are compatible with the response's
  // origin, opacity, redirect state, service worker provenance, and HTTP
  // status/length before mutating metadata on `destination_url_data`, inserting
  // into `UrlIndex`, or migrating onto a shared `destination_url_data`.
  // Mid-stream cross-origin redirects on `old_url_data` are rejected earlier in
  // `WillFollowRedirect()`. We get the response type above because aborting the
  // loader may change it.
  const bool migrating_url_data = destination_url_data != old_url_data;
  const bool request_has_unindexed_cross_origin_redirect =
      destination_url_data->has_original_request_url() &&
      redirect_state_.has_cross_origin_redirect;
  const bool is_cors_cross_origin =
      is_opaque_response || (cors_mode_ == UrlData::CORS_UNSPECIFIED &&
                             request_has_unindexed_cross_origin_redirect);
  const bool is_unverified_opaque_service_worker_response =
      IsUnverifiedOpaqueServiceWorkerResponse(response, is_cors_cross_origin,
                                              redirect_state_);
  const UrlData::DataOriginInfo response_origin_info{
      .origin = response_url,
      .is_cors_cross_origin = is_cors_cross_origin,
      .has_cross_origin_redirect = redirect_state_.has_cross_origin_redirect,
      .was_fetched_via_service_worker = has_service_worker_involvement,
      .is_unverified_opaque_service_worker_response =
          is_unverified_opaque_service_worker_response,
      .request_include_credentials = response.RequestIncludeCredentials(),
  };
  UrlData::DataOriginInfo destination_origin_info = response_origin_info;
  destination_origin_info.has_cross_origin_redirect =
      request_has_unindexed_cross_origin_redirect;
  if (migrating_url_data) {
    destination_origin_info.MergeRedirectFlagsFrom(*old_url_data);
  }
  const bool cross_origin_failure =
      destination_origin_info.is_cors_cross_origin ||
      (cors_mode_ == UrlData::CORS_UNSPECIFIED &&
       redirect_state_.has_cross_origin_redirect);
  const bool has_missing_response_url =
      (!was_fetched_via_service_worker || has_trusted_service_worker_url_list ||
       is_opaque_response) &&
      !response_url.IsValid();

  if (has_missing_response_url ||
      IsDisallowedOpaqueServiceWorkerFollowUp(
          *old_url_data, *destination_url_data,
          is_unverified_opaque_service_worker_response, byte_pos(),
          HasBufferedData()) ||
      !old_url_data->CanAcceptDataFrom(response_origin_info) ||
      !destination_url_data->CanAcceptDataFrom(destination_origin_info)) {
    FailForInvalidResponse(cross_origin_failure);
    return;  // "this" may be deleted now.
  }

  // Expected content length can be |kPositionNotSpecified|, in that case
  // |content_length_| is not specified and this is a streaming response.
  int64_t content_length = response.ExpectedContentLength();
  int64_t resolved_length = kPositionNotSpecified;
  int64_t encoded_content_length = kPositionNotSpecified;
  uint64_t bytes_to_discard = 0;
  bool end_of_file = false;
  bool range_supported = false;

  // Verify HTTP status and `Content-Range` whenever either the destination URL
  // or final response URL is HTTP(S), or the response came from a Service
  // Worker (gated on `kDisallowMixedOpaqueMediaResponses` so Finch can roll
  // back redirect-hardening changes together if needed). Otherwise a redirect
  // to a non-HTTP(S) scheme (e.g. `ws:`) whose response is served by a Service
  // Worker from Cache Storage would bypass status and `Content-Range` checks
  // and place arbitrary slices directly at `byte_pos()` (crbug.com/592700905).
  if (destination_url_data->url().ProtocolIsInHttpFamily() ||
      (base::FeatureList::IsEnabled(
           media::kDisallowMixedOpaqueMediaResponses) &&
       (response_url.ProtocolIsInHttpFamily() ||
        was_fetched_via_service_worker))) {
    // Check to see whether the server supports byte ranges.
    std::string accept_ranges =
        response.HttpHeaderField("Accept-Ranges").Utf8();
    range_supported = accept_ranges.contains("bytes");

    switch (response.HttpStatusCode()) {
      case kHttpPartialContent:
        if (!VerifyPartialResponse(response, *destination_url_data,
                                   &resolved_length, &bytes_to_discard)) {
          FailForInvalidResponse(cross_origin_failure);
          return;  // "this" may be deleted now.
        }
        // A valid 206 Partial Content response demonstrates range support even
        // if the server omitted "Accept-Ranges: bytes".
        range_supported = true;
        break;
      case kHttpOK: {
        const bool has_content_encoding =
            HasNonIdentityContentEncoding(response);
        if (!VerifyOkResponse(*destination_url_data, destination_origin_info,
                              content_length, has_content_encoding)) {
          FailForInvalidResponse(cross_origin_failure);
          return;  // "this" may be deleted now.
        }
        if (has_content_encoding && content_length != kPositionNotSpecified) {
          encoded_content_length = content_length;
          // Preserve an already-established length (e.g. the decoded byte count
          // recorded in DidFinishLoading() on an earlier play) rather than
          // overwriting it with the compressed wire Content-Length.
          if (url_data_->length() == kPositionNotSpecified &&
              destination_url_data->length() == kPositionNotSpecified) {
            resolved_length = content_length;
          }
        } else {
          resolved_length = content_length;
        }
        bytes_to_discard = byte_pos();
        break;
      }
      case kHttpRangeNotSatisfiable:
        if (!VerifyRangeNotSatisfiableResponse(*destination_url_data,
                                               destination_origin_info)) {
          FailForInvalidResponse(cross_origin_failure);
          return;  // "this" may be deleted now.
        }
        // Note: we can't call OnDataProviderEvent() until `url_data_` has been
        // updated to `destination_url_data` below. Any length already known on
        // `old_url_data` is propagated to `destination_url_data` in
        // `RedirectTo()`.
        end_of_file = true;
        break;
      default:
        FailForInvalidResponse(cross_origin_failure);
        return;  // "this" may be deleted now.
    }
  } else {
    if (content_length != kPositionNotSpecified) {
      resolved_length = content_length + byte_pos();
      if (!HasCompatibleLengths(*destination_url_data, resolved_length)) {
        FailForInvalidResponse(cross_origin_failure);
        return;  // "this" may be deleted now.
      }
    } else if (url_data_->length() != kPositionNotSpecified &&
               !HasCompatibleLengths(*destination_url_data,
                                     url_data_->length())) {
      FailForInvalidResponse(cross_origin_failure);
      return;  // "this" may be deleted now.
    }
  }

  if (has_service_worker_involvement) {
    const bool is_follow_up_response =
        byte_pos() > 0 || HasBufferedData() ||
        old_url_data->data_origin().has_value() ||
        destination_url_data->data_origin().has_value();
    base::UmaHistogramEnumeration(
        "Media.Network.MultiBufferServiceWorkerResponseType",
        ClassifyMultiBufferServiceWorkerResponse(response, redirect_state_,
                                                 is_cors_cross_origin,
                                                 is_follow_up_response));
  }

  bytes_to_discard_ = bytes_to_discard;
  destination_url_data->set_length(resolved_length);
  destination_url_data->set_encoded_content_length(encoded_content_length);
  destination_url_data->SetDataOrigin(destination_origin_info);
  if ((destination_origin_info.is_cors_cross_origin &&
       is_service_worker_substituted) ||
      (migrating_url_data &&
       old_url_data->HasOpaqueServiceWorkerSubstitution())) {
    destination_url_data->set_has_opaque_service_worker_substitution();
  }
  if (range_supported &&
      !destination_origin_info.is_unverified_opaque_service_worker_response) {
    destination_url_data->set_range_supported();
  }

  base::Time last_modified;
  if (base::Time::FromString(
          response.HttpHeaderField("Last-Modified").Utf8().data(),
          &last_modified)) {
    destination_url_data->set_last_modified(last_modified);
  }

  destination_url_data->set_etag(
      response.HttpHeaderField("ETag").Utf8().data());

  destination_url_data->set_valid_until(base::Time::Now() +
                                        GetCacheValidUntil(response));

  bool cacheable = GetReasonsForUncacheability(response) == 0;
  destination_url_data->set_cacheable(cacheable);
  if (had_redirect) {
    destination_url_data->set_had_redirect();
  }

  destination_url_data->set_passed_timing_allow_origin_check(
      response.TimingAllowPassed());
  destination_url_data =
      url_data_->url_index()->TryInsert(destination_url_data);
  CHECK(destination_url_data->CanAcceptDataFrom(destination_origin_info));

  // Only used for metrics.
  {
    WebString access_control =
        response.HttpHeaderField("Access-Control-Allow-Origin");
    if (!access_control.IsEmpty() && !access_control.Equals("null")) {
      // Note: When |access_control| is not *, we should verify that it matches
      // the requesting origin. Instead we just assume that it matches, which is
      // probably accurate enough for metrics.
      destination_url_data->set_has_access_control();
    }
  }

  const auto content_type_options = ParseContentTypeOptionsHeader(
      response.HttpHeaderField(http_names::kXContentTypeOptions));
  destination_url_data->set_mime_type(response.MimeType().Utf8());
  destination_url_data->set_has_nosniff(content_type_options ==
                                        kContentTypeOptionsNosniff);

  if (destination_url_data != url_data_.get()) {
    // At this point, we've encountered a redirect, or found a better url data
    // instance for the data that we're about to download.
    destination_url_data->Use();

    // Take ownership of ourselves. (From the multibuffer)
    std::unique_ptr<DataProvider> self(
        url_data_->multibuffer()->RemoveProvider(this));
    url_data_ = destination_url_data.get();
    // Give the ownership to our new owner.
    url_data_->multibuffer()->AddProvider(std::move(self));

    // Call callback to let upstream users know about the transfer.
    // This will merge the data from the two multibuffers and
    // cause clients to start using the new UrlData.
    auto weak_this = weak_factory_.GetWeakPtr();
    old_url_data->RedirectTo(destination_url_data);
    if (!weak_this) {
      return;  // "this" may be deleted now.
    }
    CHECK(destination_url_data->CanAcceptDataFrom(destination_origin_info));
  }

  if (end_of_file) {
    fifo_.push_back(media::DataBuffer::CreateEOSBuffer());
    url_data_->multibuffer()->OnDataProviderEvent(this);
  }
}

void ResourceMultiBufferDataProvider::DidReceiveData(
    base::span<const char> data) {
  DVLOG(1) << "didReceiveData: " << data.size() << " bytes";
  DCHECK(!Available());
  DCHECK(active_loader_);
  DCHECK_GT(data.size(), 0u);

  if (url_data_->HasFailed()) {
    FailForInvalidResponse(/*cross_origin_failure=*/false);
    return;  // "this" may be deleted now.
  }

  total_bytes_received_ += data.size();

  auto bytes_data = base::as_bytes(data);
  if (bytes_to_discard_) {
    const auto discard_length = std::min<size_t>(
        base::checked_cast<size_t>(bytes_to_discard_), bytes_data.size());
    bytes_data = bytes_data.subspan(discard_length);
    bytes_to_discard_ -= discard_length;
    if (bytes_data.empty()) {
      return;
    }
  }

  // When we receive data, we allow more retries.
  received_data_ = true;
  retries_ = 0;

  while (!bytes_data.empty()) {
    const size_t buffer_size = static_cast<size_t>(block_size());
    if (fifo_.empty() || fifo_.back()->size() == buffer_size) {
      fifo_.push_back(base::MakeRefCounted<media::DataBuffer>(buffer_size));
    }
    const size_t last_block_size = fifo_.back()->size();
    CHECK_GE(buffer_size, last_block_size);
    const size_t to_append =
        std::min(bytes_data.size(), buffer_size - last_block_size);
    CHECK_GT(to_append, 0u);

    fifo_.back()->Append(bytes_data.first(to_append));
    bytes_data = bytes_data.subspan(to_append);
  }

  url_data_->multibuffer()->OnDataProviderEvent(this);

  // Beware, this object might be deleted here.
}

void ResourceMultiBufferDataProvider::DidDownloadData(uint64_t data_length) {
  NOTIMPLEMENTED();
}

void ResourceMultiBufferDataProvider::DidFinishLoading() {
  DVLOG(1) << "didFinishLoading";
  DCHECK(active_loader_.get());
  DCHECK(!Available());

  if (url_data_->HasFailed()) {
    FailForInvalidResponse(/*cross_origin_failure=*/false);
    return;  // "this" may be deleted now.
  }

  // We're done with the loader.
  active_loader_.reset();

  // If we didn't know the |instance_size_| we do now.
  int64_t size = byte_pos();

  // This request reports something smaller than what we've seen in the past,
  // Maybe it's transient error?
  if (url_data_->length() != kPositionNotSpecified &&
      size < url_data_->length()) {
    // Service worker responses are only retried on early EOF when they are
    // non-opaque and support byte ranges (e.g. a synthetic 206 Partial Content
    // stream delivering chunks smaller than a MultiBuffer block). Opaque
    // service worker responses must not be retried because their decoded body
    // can be shorter than the raw Content-Length header, and retrying from
    // `size` would leak the decoded byte length to the service worker via the
    // follow-up Range request header. Non-range (e.g. 200 OK) service worker
    // responses cannot be resumed with a range request.
    const bool can_retry_service_worker =
        url_data_->range_supported() && !url_data_->is_cors_cross_origin();
    if (received_data_ &&
        (!was_fetched_via_service_worker_ || can_retry_service_worker) &&
        retries_ < kMaxRetries) {
      DVLOG(1) << " Partial data received.... @ pos = " << size;
      retries_++;
      task_runner_->PostDelayedTask(
          FROM_HERE,
          blink::BindOnce(&ResourceMultiBufferDataProvider::Start,
                          weak_factory_.GetWeakPtr()),
          base::Milliseconds(kLoaderPartialRetryDelayMs));
      return;
    } else {
      // The response ended before `url_data_->length()` bytes were received and
      // cannot be retried (either the current request received no payload
      // bytes, the response came from an opaque or non-range-supporting service
      // worker, or we exhausted `kMaxRetries`). Fail `url_data_` rather than
      // falling through and truncating its pinned length to `size`.
      url_data_->Fail();
      return;  // "this" may be deleted now.
    }
  }

  url_data_->set_length(size);
  fifo_.push_back(media::DataBuffer::CreateEOSBuffer());
  url_data_->url_index()->TryInsert(url_data_.get());

  DCHECK(Available());
  url_data_->multibuffer()->OnDataProviderEvent(this);

  // Beware, this object might be deleted here.
}

void ResourceMultiBufferDataProvider::DidFail(const WebURLError& error) {
  DVLOG(1) << "didFail: reason=" << error.reason();
  DCHECK(active_loader_.get());
  active_loader_.reset();

  // ORB, Cross-Origin-Resource-Policy / COEP / DIP enforcement
  // (ERR_BLOCKED_BY_RESPONSE), and web security violations (CORS, LNA, CSP,
  // etc.) block cross-origin responses. Record this so that the failure is not
  // distinguishable from other opaque failures (e.g. via error messages exposed
  // by the media element). These blocks (as well as request-blocked and
  // certificate errors) are deterministic for a given request, so fail
  // immediately rather than retrying: a retry can never succeed, and the retry
  // cadence is observable (e.g. by a service worker counting fetch events),
  // which would leak whether the cross-origin server answered 206 or 416.
  if (error.reason() == net::ERR_BLOCKED_BY_ORB ||
      error.reason() == net::ERR_BLOCKED_BY_RESPONSE ||
      error.is_web_security_violation()) {
    url_data_->CrossOriginFail();
    return;  // "this" may be deleted now.
  }

  // Service worker responses (synthesized or proxied by script, where retrying
  // exposes internal buffer positions via follow-up Range headers) and
  // deterministic redirect, target-URL, request-blocked, and certificate errors
  // are not retried.
  const bool can_retry = !was_fetched_via_service_worker_ &&
                         !IsRedirectError(error.reason()) &&
                         !IsInvalidTargetUrlError(error.reason()) &&
                         !net::IsRequestBlockedError(error.reason()) &&
                         !net::IsCertificateError(error.reason()) &&
                         !net::IsClientCertificateError(error.reason());
  if (can_retry && !url_data_->HasFailed() && retries_ < kMaxRetries &&
      pos_ != 0) {
    retries_++;
    task_runner_->PostDelayedTask(
        FROM_HERE,
        blink::BindOnce(&ResourceMultiBufferDataProvider::Start,
                        weak_factory_.GetWeakPtr()),
        base::Milliseconds(kLoaderFailedRetryDelayMs +
                           kAdditionalDelayPerRetryMs * retries_));
    return;
  }

  // Any pre-response failure for a cross-origin request or redirect (e.g.
  // DNS/connection failures, HTTP 1xx/407, redirect failures, or CSP-blocked
  // redirects) must also mark `url_data_` as cross-origin so HTMLMediaElement
  // exposes the same empty MediaError.message as other opaque cross-origin
  // failures.
  const KURL error_url(error.url());
  const bool is_cross_origin_failure =
      redirect_state_.has_cross_origin_redirect ||
      url_data_->has_cross_origin_redirect() ||
      !url_data_->security_origin()->CanReadContent(url_data_->request_url()) ||
      (!error_url.IsEmpty() &&
       !url_data_->security_origin()->CanReadContent(error_url));

  // We don't need to continue loading after failure.
  // Note that calling Fail()/CrossOriginFail() will most likely delete this
  // object.
  if (is_cross_origin_failure) {
    url_data_->CrossOriginFail();
  } else {
    url_data_->Fail();
  }
}

bool ResourceMultiBufferDataProvider::ParseContentRange(
    const std::string& content_range_str,
    int64_t* first_byte_position,
    int64_t* last_byte_position,
    int64_t* instance_size) {
  const char kUpThroughBytesUnit[] = "bytes ";
  if (!content_range_str.starts_with(kUpThroughBytesUnit)) {
    return false;
  }
  std::string range_spec =
      content_range_str.substr(sizeof(kUpThroughBytesUnit) - 1);
  size_t dash_offset = range_spec.find("-");
  size_t slash_offset = range_spec.find("/");

  if (dash_offset == std::string::npos || slash_offset == std::string::npos ||
      slash_offset < dash_offset || slash_offset + 1 == range_spec.length()) {
    return false;
  }
  if (!base::StringToInt64(range_spec.substr(0, dash_offset),
                           first_byte_position) ||
      !base::StringToInt64(
          range_spec.substr(dash_offset + 1, slash_offset - dash_offset - 1),
          last_byte_position)) {
    return false;
  }
  if (slash_offset == range_spec.length() - 2 &&
      range_spec[slash_offset + 1] == '*') {
    *instance_size = kPositionNotSpecified;
  } else {
    if (!base::StringToInt64(range_spec.substr(slash_offset + 1),
                             instance_size)) {
      return false;
    }
  }
  if (*last_byte_position < *first_byte_position ||
      (*instance_size != kPositionNotSpecified &&
       *last_byte_position >= *instance_size)) {
    return false;
  }

  return true;
}

void ResourceMultiBufferDataProvider::Terminate() {
  fifo_.push_back(media::DataBuffer::CreateEOSBuffer());
  url_data_->multibuffer()->OnDataProviderEvent(this);
}

int64_t ResourceMultiBufferDataProvider::byte_pos() const {
  int64_t ret = pos_;
  ret += fifo_.size();
  ret = ret << url_data_->multibuffer()->block_size_shift();
  if (!fifo_.empty()) {
    ret += fifo_.back()->size() - block_size();
  }
  return ret;
}

int64_t ResourceMultiBufferDataProvider::block_size() const {
  int64_t ret = 1;
  return ret << url_data_->multibuffer()->block_size_shift();
}

bool ResourceMultiBufferDataProvider::HasBufferedData() const {
  return !url_data_->multibuffer()->map().empty() || !fifo_.empty();
}

void ResourceMultiBufferDataProvider::FailForInvalidResponse(
    bool cross_origin_failure) {
  active_loader_.reset();
  if (cross_origin_failure) {
    url_data_->CrossOriginFail();
  } else {
    url_data_->Fail();
  }
}

bool ResourceMultiBufferDataProvider::VerifyPartialResponse(
    const WebURLResponse& response,
    const UrlData& destination_url_data,
    int64_t* instance_size,
    uint64_t* bytes_to_discard) const {
  int64_t first_byte_position, last_byte_position;
  if (!ParseContentRange(response.HttpHeaderField("Content-Range").Utf8(),
                         &first_byte_position, &last_byte_position,
                         instance_size)) {
    return false;
  }

  if (first_byte_position > byte_pos()) {
    return false;
  }
  if (last_byte_position + 1 < byte_pos()) {
    return false;
  }

  if (!HasCompatibleLengths(destination_url_data, *instance_size)) {
    return false;
  }

  *bytes_to_discard = byte_pos() - first_byte_position;

  return true;
}

bool ResourceMultiBufferDataProvider::VerifyOkResponse(
    const UrlData& destination_url_data,
    const UrlData::DataOriginInfo& origin_info,
    int64_t content_length,
    bool has_content_encoding) const {
  // Opaque service worker responses at non-zero offsets must be 206 Partial
  // Content rather than 200 OK, so a service worker cannot strip the Range
  // header on a follow-up request to probe resource lengths.
  if (origin_info.is_cors_cross_origin &&
      origin_info.was_fetched_via_service_worker && byte_pos() > 0) {
    return false;
  }

  // Content-encoded 200 OK responses (e.g. gzip audio cached by a service
  // worker or decoded client-side) report their compressed wire Content-Length
  // in `ExpectedContentLength()` while delivering decoded bytes, so
  // `DidFinishLoading()` updates `UrlData::length()` to the decoded size.
  // Require subsequent content-encoded responses to match the recorded wire
  // Content-Length instead of failing against the decoded length.
  if (has_content_encoding && content_length != kPositionNotSpecified) {
    return IsCompatibleEncodedOkLength(*url_data_, content_length) &&
           IsCompatibleEncodedOkLength(destination_url_data, content_length) &&
           (url_data_->length() == kPositionNotSpecified ||
            destination_url_data.HasCompatibleLength(url_data_->length()));
  }

  // We accept a 200 response for a Range:0- request, trusting the
  // Accept-Ranges header, because Apache thinks that's a reasonable thing to
  // return.
  return HasCompatibleLengths(destination_url_data, content_length);
}

bool ResourceMultiBufferDataProvider::VerifyRangeNotSatisfiableResponse(
    const UrlData& destination_url_data,
    const UrlData::DataOriginInfo& origin_info) const {
  // Reject opaque 416 responses so cross-origin error statuses cannot be used
  // to infer resource lengths.
  if (origin_info.is_cors_cross_origin) {
    return false;
  }

  // If `url_data_` already has a known length, it must be compatible with
  // `destination_url_data`.
  if (url_data_->length() != kPositionNotSpecified &&
      !HasCompatibleLengths(destination_url_data, url_data_->length())) {
    return false;
  }

  // A 416 response is only valid at or past the known end of the resource.
  // Mid-resource 416 responses are rejected so a redirected or replayed 416
  // cannot truncate or unpin an already-known resource length.
  const int64_t known_length = url_data_->length() != kPositionNotSpecified
                                   ? url_data_->length()
                                   : destination_url_data.length();
  return known_length == kPositionNotSpecified || byte_pos() >= known_length;
}

bool ResourceMultiBufferDataProvider::HasCompatibleLengths(
    const UrlData& destination_url_data,
    int64_t length) const {
  // If a previous response already established the resource length on either
  // the original or destination UrlData, subsequent responses must report the
  // same total length. Otherwise a service worker could splice a smaller
  // cross-origin response onto a UrlData whose length was pinned by a larger
  // resource, causing DidFinishLoading() to retry at the smaller response's
  // EOF and disclose its size via the follow-up Range header.
  return url_data_->HasCompatibleLength(length) &&
         destination_url_data.HasCompatibleLength(length);
}

}  // namespace blink
