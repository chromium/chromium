// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/net/network_impl.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "build/branding_buildflags.h"
#include "components/update_client/net/network_chromium.h"
#include "components/update_client/network.h"
#include "net/base/is_potentially_trustworthy.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(CHROME_FOR_TESTING)
#include "net/base/request_priority.h"
#endif

namespace update_client {

namespace {

const net::NetworkTrafficAnnotationTag traffic_annotation =
    net::DefineNetworkTrafficAnnotation("update_client", R"(
        semantics {
          sender: "Component Updater, Extension Updater, and Activity Reporter"
          description:
            "This network module is used by the component updater, extension "
            "updater, and activity reporter in Chrome. "
            "The component updater is responsible for updating code and data "
            "modules such as CrlSet, Origin Trials, etc. These modules "
            "are updated on cycles independent of the Chrome release tracks. "
            "It runs in the browser process and communicates with a set of "
            "servers using the Omaha protocol to find the latest versions of "
            "components, download them, and register them with the rest of "
            "Chrome. "
            "The extension updater works similarly, but it updates user "
            "extensions instead of Chrome components. "
            "The activity reporter uses this module to report active browser "
            "usage to the update server. "
          trigger: "Manual or automatic software updates."
          data:
            "Various OS and Chrome parameters such as version, bitness, "
            "release tracks, etc. The component and the extension ids are also "
            "present in both the request and the response from the servers. "
            "The URL that refers to a component CRX payload is obfuscated for "
            "most components."
          destination: GOOGLE_OWNED_SERVICE
          api_service_name: "update.googleapis.com"
        }
        policy {
          cookies_allowed: YES
          cookies_store: "user"
          setting: "This feature cannot be disabled."
          chrome_policy {
            ComponentUpdatesEnabled {
              policy_options {mode: MANDATORY}
              ComponentUpdatesEnabled: false
            }
          }
        })");

// Returns the string value of a header of the server response or an empty
// string if the header is not available. Only the first header is returned
// if multiple instances of the same header are present.
std::string GetStringHeader(const network::SimpleURLLoader* simple_url_loader,
                            const char* header_name) {
  CHECK(simple_url_loader);

  const auto* response_info = simple_url_loader->ResponseInfo();
  if (!response_info || !response_info->headers) {
    return {};
  }

  std::string header_value;
  return response_info->headers->EnumerateHeader(nullptr, header_name,
                                                 &header_value)
             ? header_value
             : std::string{};
}

// Returns the integral value of a header of the server response or -1 if
// if the header is not available or a conversion error has occurred.
int64_t GetInt64Header(const network::SimpleURLLoader* simple_url_loader,
                       const char* header_name) {
  CHECK(simple_url_loader);

  const auto* response_info = simple_url_loader->ResponseInfo();
  if (!response_info || !response_info->headers) {
    return -1;
  }

  return response_info->headers->GetInt64HeaderValue(header_name).value_or(-1);
}

// Returns an uncached GET request for `url` that sends cookies only if
// `cookie_predicate` allows it and `url` is potentially trustworthy.
std::unique_ptr<network::ResourceRequest> BuildDownloadResourceRequest(
    const GURL& url,
    const SendCookiesPredicate& cookie_predicate) {
  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = url;
  resource_request->method = "GET";
#if BUILDFLAG(CHROME_FOR_TESTING)
  // Chrome for Testing disables component updates by default, but it can
  // optionally install required components prior to browser startup. In such
  // cases, we must bump the request priority to avoid a deadlock in
  // `ComponentUpdateService::EnsureRequiredComponentsReady()`.
  // If left at the default `net::IDLE` priority, download requests are not
  // serviced when Chrome creates a new user data directory from scratch (a
  // common scenario in test automation) and update progress gets stuck after
  // the first `OnEvent()` call with `ComponentState::kDownloading` state.
  resource_request->priority = net::LOW;
#endif
  resource_request->load_flags = net::LOAD_DISABLE_CACHE;
  if (!cookie_predicate.Run(url) || !net::IsUrlPotentiallyTrustworthy(url)) {
    resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  } else {
    resource_request->site_for_cookies = net::SiteForCookies::FromUrl(url);
  }
  return resource_request;
}

}  // namespace

NetworkFetcherImpl::NetworkFetcherImpl(
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_network_factory,
    SendCookiesPredicate cookie_predicate)
    : shared_url_network_factory_(shared_url_network_factory),
      cookie_predicate_(cookie_predicate) {}
NetworkFetcherImpl::~NetworkFetcherImpl() = default;

void NetworkFetcherImpl::PostRequest(
    const GURL& url,
    const std::string& post_data,
    const std::string& content_type,
    const base::flat_map<std::string, std::string>& post_additional_headers,
    ResponseStartedCallback response_started_callback,
    ProgressCallback progress_callback,
    PostRequestCompleteCallback post_request_complete_callback) {
  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = url;
  resource_request->method = "POST";
  resource_request->load_flags = net::LOAD_DISABLE_CACHE;
  resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  for (const auto& [name, value] : post_additional_headers) {
    resource_request->headers.SetHeader(name, value);
  }
  std::unique_ptr<network::SimpleURLLoader> simple_url_loader =
      network::SimpleURLLoader::Create(std::move(resource_request),
                                       traffic_annotation);
  simple_url_loader->SetRetryOptions(
      kMaxRetriesOnNetworkChange,
      network::SimpleURLLoader::RETRY_ON_NETWORK_CHANGE);
  // The `Content-Type` header set by |AttachStringForUpload| overwrites any
  // `Content-Type` header present in the |ResourceRequest| above.
  simple_url_loader->AttachStringForUpload(post_data, content_type);
  simple_url_loader->SetOnResponseStartedCallback(base::BindOnce(
      &NetworkFetcherImpl::OnResponseStartedCallback,
      weak_ptr_factory_.GetWeakPtr(), std::move(response_started_callback)));
  simple_url_loader->SetOnDownloadProgressCallback(base::BindRepeating(
      &NetworkFetcherImpl::OnProgressCallback, weak_ptr_factory_.GetWeakPtr(),
      std::move(progress_callback)));
  static constexpr size_t kMaxResponseSize = 1024 * 1024;
  simple_url_loader->DownloadToString(
      shared_url_network_factory_.get(),
      base::BindOnce(
          [](std::unique_ptr<network::SimpleURLLoader> simple_url_loader,
             PostRequestCompleteCallback post_request_complete_callback,
             std::optional<std::string> response_body) {
            std::move(post_request_complete_callback)
                .Run(std::move(response_body), simple_url_loader->NetError(),
                     GetStringHeader(simple_url_loader.get(), kHeaderEtag),
                     GetStringHeader(simple_url_loader.get(),
                                     kHeaderXCupServerProof),
                     /*header_set_cookie=*/"",
                     GetInt64Header(simple_url_loader.get(),
                                    kHeaderXRetryAfter));
          },
          std::move(simple_url_loader),
          std::move(post_request_complete_callback)),
      kMaxResponseSize);
}

base::OnceClosure NetworkFetcherImpl::DownloadToFile(
    const GURL& url,
    const base::FilePath& file_path,
    ResponseStartedCallback response_started_callback,
    ProgressCallback progress_callback,
    DownloadToFileCompleteCallback download_to_file_complete_callback) {
  // The loader is owned by this fetcher so the download can be cancelled by
  // destroying it. The completion callback is kept here so that it can be run
  // after a cancellation, since a destroyed loader never runs it.
  CHECK(!simple_url_loader_);
  CHECK(!download_to_file_complete_callback_);
  last_download_progress_bytes_ = 0;
  download_to_file_complete_callback_ =
      std::move(download_to_file_complete_callback);
  simple_url_loader_ = network::SimpleURLLoader::Create(
      BuildDownloadResourceRequest(url, cookie_predicate_), traffic_annotation);
  simple_url_loader_->SetRetryOptions(
      kMaxRetriesOnNetworkChange,
      network::SimpleURLLoader::RetryMode::RETRY_ON_NETWORK_CHANGE);
  simple_url_loader_->SetAllowPartialResults(true);
  simple_url_loader_->SetOnResponseStartedCallback(base::BindOnce(
      &NetworkFetcherImpl::OnDownloadResponseStartedCallback,
      weak_ptr_factory_.GetWeakPtr(), std::move(response_started_callback)));
  simple_url_loader_->SetOnDownloadProgressCallback(base::BindRepeating(
      &NetworkFetcherImpl::OnDownloadProgressCallback,
      weak_ptr_factory_.GetWeakPtr(), std::move(progress_callback)));
  simple_url_loader_->DownloadToFile(
      shared_url_network_factory_.get(),
      base::BindOnce(&NetworkFetcherImpl::OnDownloadToFileComplete,
                     weak_ptr_factory_.GetWeakPtr()),
      file_path);
  // Safe because `download_no_progress_timer_` is owned by `this`.
  download_no_progress_timer_.Start(
      FROM_HERE, kDownloadNoProgressTimeout,
      base::BindOnce(&NetworkFetcherImpl::OnDownloadNoProgressTimeout,
                     base::Unretained(this)));
  return base::BindOnce(&NetworkFetcherImpl::CancelDownloadToFile,
                        weak_ptr_factory_.GetWeakPtr());
}

void NetworkFetcherImpl::OnDownloadToFileComplete(base::FilePath file_path) {
  // The loader runs this callback itself, and cancelling or timing out destroys
  // the loader before it can, so the loader is always set here.
  CHECK(simple_url_loader_);
  download_no_progress_timer_.Stop();
  last_download_progress_bytes_ = 0;
  // Take the loader so it is destroyed after this method returns, once its
  // result has been read.
  std::unique_ptr<network::SimpleURLLoader> simple_url_loader =
      std::move(simple_url_loader_);
  std::move(download_to_file_complete_callback_)
      .Run(simple_url_loader->NetError(), simple_url_loader->GetContentSize());
}

void NetworkFetcherImpl::CancelDownloadToFile() {
  if (!simple_url_loader_) {
    // The download has already completed, timed out, or was already cancelled.
    return;
  }
  download_no_progress_timer_.Stop();
  last_download_progress_bytes_ = 0;
  // Destroying the loader stops the download. The loader then never runs the
  // completion callback, so it is run here, once, like any other completion.
  simple_url_loader_.reset();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(download_to_file_complete_callback_),
                                net::ERR_ABORTED, /*content_size=*/0));
}

void NetworkFetcherImpl::OnDownloadNoProgressTimeout() {
  if (!simple_url_loader_) {
    return;
  }
  last_download_progress_bytes_ = 0;
  simple_url_loader_.reset();
  DownloadToFileCompleteCallback callback =
      std::move(download_to_file_complete_callback_);
  std::move(callback).Run(net::ERR_TIMED_OUT, /*content_size=*/0);
}

void NetworkFetcherImpl::OnResponseStartedCallback(
    ResponseStartedCallback response_started_callback,
    const GURL& final_url,
    const network::mojom::URLResponseHead& response_head) {
  std::move(response_started_callback)
      .Run(response_head.headers ? response_head.headers->response_code() : -1,
           response_head.content_length);
}

void NetworkFetcherImpl::OnProgressCallback(ProgressCallback progress_callback,
                                            uint64_t current) {
  progress_callback.Run(base::saturated_cast<int64_t>(current));
}

void NetworkFetcherImpl::OnDownloadResponseStartedCallback(
    ResponseStartedCallback response_started_callback,
    const GURL& final_url,
    const network::mojom::URLResponseHead& response_head) {
  if (download_no_progress_timer_.IsRunning()) {
    download_no_progress_timer_.Reset();
  }
  OnResponseStartedCallback(std::move(response_started_callback), final_url,
                            response_head);
}

void NetworkFetcherImpl::OnDownloadProgressCallback(
    ProgressCallback progress_callback,
    uint64_t current) {
  // `SimpleURLLoader` may restart progress from 0 on `RETRY_ON_NETWORK_CHANGE`
  // without re-invoking `OnResponseStartedCallback`. Reset the timer whenever
  // byte progress changes to a non-zero count so retries continue making
  // progress while repeated 0 or stagnant counts still time out.
  if (current > 0 && current != last_download_progress_bytes_) {
    last_download_progress_bytes_ = current;
    if (download_no_progress_timer_.IsRunning()) {
      download_no_progress_timer_.Reset();
    }
  }
  OnProgressCallback(std::move(progress_callback), current);
}

NetworkFetcherChromiumFactory::NetworkFetcherChromiumFactory(
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_network_factory,
    SendCookiesPredicate cookie_predicate)
    : shared_url_network_factory_(shared_url_network_factory),
      cookie_predicate_(cookie_predicate) {}

NetworkFetcherChromiumFactory::~NetworkFetcherChromiumFactory() = default;

std::unique_ptr<NetworkFetcher> NetworkFetcherChromiumFactory::Create() const {
  return std::make_unique<NetworkFetcherImpl>(shared_url_network_factory_,
                                              cookie_predicate_);
}

}  // namespace update_client
