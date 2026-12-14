// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/service_worker/service_worker_loader_helpers.h"

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/to_string.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/url_request/redirect_info.h"
#include "net/url_request/redirect_util.h"
#include "services/network/public/cpp/cors/cors.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/cpp/unencoded_digests.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/blob/blob_utils.h"
#include "third_party/blink/public/common/loader/resource_type_util.h"
#include "ui/base/page_transition_types.h"

namespace blink {
namespace {

bool IsCorsExposedResponseHeader(
    std::string_view name,
    const std::vector<std::string>& cors_exposed_header_names) {
  if (network::cors::IsCorsSafelistedResponseHeaderName(name)) {
    return true;
  }
  // "content-range" is not a standard CORS-safelisted response header, but it
  // is required by C++ media loaders (e.g. WebMediaPlayer) to process "206
  // Partial Content" range responses. We permit it in URLResponseHead to avoid
  // breaking media playback, while it remains filtered out and hidden from
  // JavaScript's view in the renderer.
  if (base::EqualsCaseInsensitiveASCII(name, "content-range")) {
    return true;
  }
  // SRI HTTP message signature and digest headers are required by C++ loaders
  // and Blink integrity verification to validate message signatures on CORS
  // responses intercepted by Service Workers.
  if (base::EqualsCaseInsensitiveASCII(name, "signature") ||
      base::EqualsCaseInsensitiveASCII(name, "signature-input") ||
      base::EqualsCaseInsensitiveASCII(name, "unencoded-digest")) {
    return true;
  }
  for (const auto& exposed : cors_exposed_header_names) {
    if (base::EqualsCaseInsensitiveASCII(name, exposed)) {
      return true;
    }
  }
  return false;
}

// Calls |callback| when Blob reading is complete.
class BlobCompleteCaller : public mojom::BlobReaderClient {
 public:
  using BlobCompleteCallback = base::OnceCallback<void(int net_error)>;

  explicit BlobCompleteCaller(BlobCompleteCallback callback)
      : callback_(std::move(callback)) {}
  ~BlobCompleteCaller() override = default;

  void OnCalculatedSize(uint64_t total_size,
                        uint64_t expected_content_size) override {}
  void OnComplete(int32_t status, uint64_t data_length) override {
    std::move(callback_).Run(base::checked_cast<int>(status));
  }

 private:
  BlobCompleteCallback callback_;
};

void SaveResponseHeaders(const mojom::FetchAPIResponse& response,
                         network::mojom::URLResponseHead* out_head) {
  out_head->headers =
      ServiceWorkerLoaderHelpers::GetHttpResponseHeaders(response);

  // Populate |out_head|'s MIME type with the value from the HTTP response
  // headers.
  if (out_head->mime_type.empty()) {
    std::string mime_type;
    if (out_head->headers->GetMimeType(&mime_type))
      out_head->mime_type = mime_type;
  }

  // Populate |out_head|'s charset with the value from the HTTP response
  // headers.
  if (out_head->charset.empty()) {
    std::string charset;
    if (out_head->headers->GetCharset(&charset)) {
      out_head->charset = charset;
    }
  }

  // Populate |out_head|'s content length with the value from the HTTP response
  // headers.
  if (out_head->content_length == -1) {
    std::optional<base::ByteSize> content_length =
        out_head->headers->GetContentLength();
    out_head->content_length = content_length ? content_length->InBytes() : -1;
  }

  // Populate |out_head|'s encoded data length by checking the response source.
  // If the response is not from network, we store 0 since no data is
  // transferred over network.
  // This aligns with the behavior of when SW does not intercept, and the
  // response is from HTTP cache. In non-SW paths, |encoded_data_length| is
  // updated inside |URLLoader::BuildResponseHead()| using
  // |net::URLRequest::GetTotalReceivedBytes()|. This method returns total
  // amount of data received from network after SSL decoding and proxy handling,
  // and returns 0 when no data is received from network.
  if (out_head->encoded_data_length == -1) {
    if (response.response_source ==
        network::mojom::FetchResponseSource::kNetwork) {
      std::optional<base::ByteSize> content_length =
          out_head->headers->GetContentLength();
      out_head->encoded_data_length =
          content_length ? content_length->InBytes() : -1;
    } else {
      out_head->encoded_data_length = 0;
    }
  }

  if (out_head->headers) {
    out_head->unencoded_digests =
        network::ParseUnencodedDigestsFromHeaders(*out_head->headers);
  }
}

}  // namespace

// static
void ServiceWorkerLoaderHelpers::SaveResponseInfo(
    const mojom::FetchAPIResponse& response,
    network::mojom::URLResponseHead* out_head) {
  out_head->was_fetched_via_service_worker = true;
  out_head->url_list_via_service_worker = response.url_list;
  out_head->response_type = response.response_type;
  out_head->padding = response.padding;
  if (response.mime_type.has_value()) {
    std::string charset;
    bool had_charset = false;
    // The mime type set on |response| may have a charset included.  The
    // loading stack, however, expects the charset to already have been
    // stripped.  Parse out the mime type essence without any charset and
    // store the result on |out_head|.
    net::HttpUtil::ParseContentType(response.mime_type.value(),
                                    &out_head->mime_type, &charset,
                                    &had_charset, nullptr);
  }
  out_head->response_time = response.response_time;
  out_head->service_worker_response_source = response.response_source;
  out_head->cache_storage_cache_name =
      response.cache_storage_cache_name.value_or(std::string());
  out_head->cors_exposed_header_names = response.cors_exposed_header_names;
  out_head->did_service_worker_navigation_preload = false;
  out_head->parsed_headers = mojo::Clone(response.parsed_headers);
  out_head->connection_info = response.connection_info;
  out_head->alpn_negotiated_protocol = response.alpn_negotiated_protocol;
  out_head->was_fetched_via_spdy = response.was_fetched_via_spdy;
  out_head->has_range_requested = response.has_range_requested;
  out_head->request_include_credentials = response.request_include_credentials;
  out_head->auth_challenge_info = response.auth_challenge_info;
  out_head->timing_allow_passed = false;
  SaveResponseHeaders(response, out_head);
}

// static
std::optional<net::RedirectInfo>
ServiceWorkerLoaderHelpers::ComputeRedirectInfo(
    const network::ResourceRequest& original_request,
    const network::mojom::URLResponseHead& response_head) {
  std::string new_location;
  if (!response_head.headers->IsRedirect(&new_location))
    return std::nullopt;

  // If the request is a MAIN_FRAME request, the first-party URL gets
  // updated on redirects.
  const net::RedirectInfo::FirstPartyURLPolicy first_party_url_policy =
      original_request.destination ==
              network::mojom::RequestDestination::kDocument
          ? net::RedirectInfo::FirstPartyURLPolicy::UPDATE_URL_ON_REDIRECT
          : net::RedirectInfo::FirstPartyURLPolicy::NEVER_CHANGE_URL;
  return net::RedirectInfo::ComputeRedirectInfo(
      original_request.method, original_request.url,
      original_request.site_for_cookies, first_party_url_policy,
      original_request.referrer_policy,
      original_request.referrer.GetAsReferrer().spec(),
      original_request.request_initiator,
      response_head.headers->response_code(),
      original_request.url.Resolve(new_location),
      net::RedirectUtil::GetReferrerPolicyHeader(response_head.headers.get()),
      false /* insecure_scheme_was_upgraded */);
}

int ServiceWorkerLoaderHelpers::ReadBlobResponseBody(
    mojo::Remote<mojom::Blob>* blob,
    uint64_t blob_size,
    base::OnceCallback<void(int)> on_blob_read_complete,
    mojo::ScopedDataPipeConsumerHandle* handle_out) {
  MojoCreateDataPipeOptions options;
  options.struct_size = sizeof(MojoCreateDataPipeOptions);
  options.flags = MOJO_CREATE_DATA_PIPE_FLAG_NONE;
  options.element_num_bytes = 1;
  options.capacity_num_bytes = BlobUtils::GetDataPipeCapacity(blob_size);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  MojoResult rv = mojo::CreateDataPipe(&options, producer_handle, *handle_out);
  if (rv != MOJO_RESULT_OK)
    return net::ERR_FAILED;

  mojo::PendingRemote<mojom::BlobReaderClient> blob_reader_client;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<BlobCompleteCaller>(std::move(on_blob_read_complete)),
      blob_reader_client.InitWithNewPipeAndPassReceiver());

  (*blob)->ReadAll(std::move(producer_handle), std::move(blob_reader_client));
  return net::OK;
}

// static
bool ServiceWorkerLoaderHelpers::IsMainRequestDestination(
    network::mojom::RequestDestination destination) {
  return IsRequestDestinationFrame(destination) ||
         // A dedicated worker or shared worker script is considered to be a
         // main resource.
         destination == network::mojom::RequestDestination::kWorker ||
         destination == network::mojom::RequestDestination::kSharedWorker;
}

// static
const char* ServiceWorkerLoaderHelpers::FetchResponseSourceToSuffix(
    network::mojom::FetchResponseSource source) {
  // Don't change these returned strings. They are used for recording UMAs.
  switch (source) {
    case network::mojom::FetchResponseSource::kUnspecified:
      return "Unspecified";
    case network::mojom::FetchResponseSource::kNetwork:
      return "Network";
    case network::mojom::FetchResponseSource::kHttpCache:
      return "HttpCache";
    case network::mojom::FetchResponseSource::kCacheStorage:
      return "CacheStorage";
  }
  NOTREACHED();
}

// static
scoped_refptr<net::HttpResponseHeaders>
ServiceWorkerLoaderHelpers::GetHttpResponseHeaders(
    const blink::mojom::FetchAPIResponse& response) {
  // To avoid O(n^2) performance of net::HttpResponseHeaders::AddHeader(), we
  // use net::HttpResponseHeaders::Builder here, which provides O(n) performance
  // by taking all headers at once upon Build().
  //
  // We don't use net::HttpUtil::AssembleRawHeaders() because net::HttpUtil is
  // disallowed in this directory.
  std::string status = base::StrCat(
      {base::ToString(response.status_code), " ", response.status_text});
  net::HttpResponseHeaders::Builder builder({1, 1}, status);
  // |response.headers| holds the header list of the internal response. For a
  // CORS filtered response, restrict the resulting header list to the
  // CORS-safelisted response headers and any explicitly exposed names.
  // https://fetch.spec.whatwg.org/#concept-filtered-response-cors
  const bool is_cors_filtered =
      response.response_type == network::mojom::FetchResponseType::kCors;
  for (const auto& item : response.headers) {
    if (is_cors_filtered &&
        !IsCorsExposedResponseHeader(item.first,
                                     response.cors_exposed_header_names)) {
      continue;
    }
    builder.AddHeader(item.first, item.second);
  }
  return builder.Build();
}

}  // namespace blink
