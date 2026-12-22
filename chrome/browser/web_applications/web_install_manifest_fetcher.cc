// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/web_install_manifest_fetcher.h"

#include <optional>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/functional/callback.h"
#include "base/types/expected.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/isolation_info.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/mime_util/mime_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace web_app {

namespace {

// Limit fetched manifest size to 5MB to prevent excessive memory usage.
constexpr size_t kMaxManifestLength = 5 * 1024 * 1024;
// Only accessed on the UI thread.
size_t g_max_manifest_length = kMaxManifestLength;

}  // namespace

WebInstallManifestFetcher::WebInstallManifestFetcher(
    GURL manifest_url,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    url::Origin initiator_origin,
    net::IsolationInfo isolation_info,
    network::mojom::ClientSecurityStatePtr client_security_state,
    UrlLoaderNetworkObserverFactory url_loader_network_observer_factory)
    : manifest_url_(std::move(manifest_url)),
      url_loader_factory_(std::move(url_loader_factory)),
      initiator_origin_(std::move(initiator_origin)),
      isolation_info_(std::move(isolation_info)),
      client_security_state_(std::move(client_security_state)),
      url_loader_network_observer_factory_(
          std::move(url_loader_network_observer_factory)) {
  CHECK(manifest_url_.SchemeIs(url::kHttpsScheme) ||
        (manifest_url_.SchemeIs(url::kHttpScheme) &&
         net::IsLocalhost(manifest_url_)));
  CHECK(url_loader_factory_);
  CHECK(!initiator_origin_.opaque());
  CHECK(!isolation_info_.IsEmpty());
  CHECK(isolation_info_.site_for_cookies().IsNull());
  CHECK(client_security_state_);
  CHECK(url_loader_network_observer_factory_);
}

WebInstallManifestFetcher::~WebInstallManifestFetcher() = default;

// static
base::AutoReset<size_t>
WebInstallManifestFetcher::SetMaxManifestLengthForTesting(size_t max_length) {
  return base::AutoReset<size_t>(&g_max_manifest_length, max_length);
}

void WebInstallManifestFetcher::Fetch(FetchCallback callback) {
  CHECK(!fetch_callback_);
  fetch_callback_ = std::move(callback);
  StartFetchAttempt();
}

void WebInstallManifestFetcher::Cancel() {
  FetchCallback callback = std::move(fetch_callback_);
  simple_url_loader_.reset();
  weak_factory_.InvalidateWeakPtrs();
  if (callback) {
    std::move(callback).Run(
        base::unexpected(WebInstallManifestFetchError::kDownloadFailed));
  }
}

void WebInstallManifestFetcher::StartFetchAttempt() {
  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation("web_install_manifest_fetcher", R"(
    semantics {
      sender: "Web Install API"
      description:
        "Fetches a web app manifest JSON file from a URL provided by a "
        "web page via the Web Install API. The manifest describes the web app "
        "to be installed."
      trigger:
        "A web page calls navigator.install() or activates an <install> "
        "element with a manifest URL parameter."
      data:
        "No user data is sent. The request fetches the JSON manifest file at "
        "the specified URL."
      destination: WEBSITE
      internal {
        contacts {
          owners: "//chrome/browser/web_applications/OWNERS"
        }
      }
      user_data {
        type: NONE
      }
      last_reviewed: "2026-06-17"
    }
    policy {
      cookies_allowed: NO
      setting:
        "This feature cannot be disabled in/by settings."
      chrome_policy {
        WebAppInstallByUserEnabled {
          WebAppInstallByUserEnabled: false
        }
      }
    })");

  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = manifest_url_;
  resource_request->method = "GET";
  // Cookies and TLS client certificates are not allowed. Use
  // `kOmitBug_775438_Workaround` because `kOmitCorsClientCert` is disabled by
  // default, so `kOmit` with a frame `URLLoaderNetworkServiceObserver` would
  // otherwise allow cross-origin manifest servers to trigger client-cert UI.
  resource_request->credentials_mode =
      network::mojom::CredentialsMode::kOmitBug_775438_Workaround;
  // Background manifest fetches must not trigger login or proxy auth prompts.
  resource_request->do_not_prompt_for_login = true;
  resource_request->request_initiator = initiator_origin_;
  resource_request->trusted_params.emplace();
  resource_request->trusted_params->isolation_info = isolation_info_;
  resource_request->trusted_params->client_security_state =
      client_security_state_.Clone();
  resource_request->trusted_params->url_loader_network_observer =
      url_loader_network_observer_factory_.Run();
  CHECK(
      resource_request->trusted_params->url_loader_network_observer.is_valid());

  simple_url_loader_ = network::SimpleURLLoader::Create(
      std::move(resource_request), traffic_annotation);

  simple_url_loader_->SetOnRedirectCallback(base::BindRepeating(
      &WebInstallManifestFetcher::OnRedirect, weak_factory_.GetWeakPtr()));

  simple_url_loader_->DownloadToString(
      url_loader_factory_.get(),
      base::BindOnce(&WebInstallManifestFetcher::OnManifestDownloaded,
                     weak_factory_.GetWeakPtr()),
      g_max_manifest_length);
}

void WebInstallManifestFetcher::OnRedirect(
    const GURL& url_before_redirect,
    const net::RedirectInfo& redirect_info,
    const network::mojom::URLResponseHead& response_head,
    std::vector<std::string>* removed_headers) {
  // Manifest URLs that redirect are not supported. Abort the download
  // immediately and report a redirect error.
  simple_url_loader_.reset();
  // TODO(crbug.com/525409692): Include manifest URL telemetry.
  std::move(fetch_callback_)
      .Run(base::unexpected(WebInstallManifestFetchError::kRedirected));
}

void WebInstallManifestFetcher::OnManifestDownloaded(
    std::optional<std::string> manifest_content) {
  // TODO(crbug.com/525409692): Include manifest URL telemetry.
  const int net_error = simple_url_loader_->NetError();
  auto response_head = simple_url_loader_->TakeResponseInfo();
  simple_url_loader_.reset();

  if (!manifest_content) {
    const bool is_5xx = response_head && response_head->headers &&
                        response_head->headers->response_code() >= 500 &&
                        response_head->headers->response_code() < 600;
    // Retry manually with fresh ResourceRequest and observer remotes because
    // SimpleURLLoader::SetRetryOptions() moves out the observer remote on the
    // first attempt, leaving retries without LNA/security observer callbacks.
    // TODO(crbug.com/597897610): Once SimpleURLLoaderImpl::StartRequest()
    // clones TrustedParams::url_loader_network_observer when
    // remaining_retries_ > 0, switch back to
    // SimpleURLLoader::SetRetryOptions().
    if (retries_remaining_ > 0 &&
        (net_error == net::ERR_NETWORK_CHANGED || is_5xx)) {
      --retries_remaining_;
      StartFetchAttempt();
      return;
    }
    std::move(fetch_callback_)
        .Run(base::unexpected(WebInstallManifestFetchError::kDownloadFailed));
    return;
  }

  std::string mime_type;
  // Require HTTP metadata, not a MIME type inferred from the response body.
  if (!response_head || !response_head->headers ||
      !response_head->headers->GetMimeType(&mime_type) ||
      !blink::IsJSONMimeType(mime_type)) {
    std::move(fetch_callback_)
        .Run(base::unexpected(
            WebInstallManifestFetchError::kInvalidContentType));
    return;
  }

  std::move(fetch_callback_).Run(std::move(*manifest_content));
}

}  // namespace web_app
