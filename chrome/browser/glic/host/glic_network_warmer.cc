// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_network_warmer.h"

#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/circular_deque.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/glic_url_loader_throttle.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "components/link_header_util/link_header_util.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/storage_partition.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/isolation_info.h"
#include "net/base/load_flags.h"
#include "net/base/network_change_notifier.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/cpp/simple_url_loader_stream_consumer.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/link_header.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace glic {

namespace {

constexpr base::TimeDelta kRequestTimeout = base::Seconds(30);
constexpr size_t kMaxResponseBytes = 16 * 1024 * 1024;  // 16 MiB.

size_t GetNetworkBytesReceived(const network::SimpleURLLoader& loader) {
  if (loader.LoadedFromCache()) {
    return 0;
  }
  const std::optional<network::URLLoaderCompletionStatus>& status =
      loader.CompletionStatus();
  if (!status.has_value()) {
    return 0;
  }
  return base::saturated_cast<size_t>(status->encoded_data_length.InBytes());
}

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("glic_network_warmer", R"(
      semantics {
        sender: "Gemini in Chrome Network Warmer"
        description:
          "Prefetches resources for Gemini in Chrome into the browser cache in "
          "the background so that Gemini opens faster when the user launches "
          "it, without the memory cost of preloading a full page."
        trigger:
          "Triggered on browser startup (after an idle delay), periodically "
          "on a configured interval (default 24 hours), or on Glic preload "
          "signals when Glic is enabled, Chrome's Preload pages setting "
          "allows preloading, and the network is suitable."
        data:
          "User session cookies, a Google account identifier (which may be the "
          "user's email address) for account selection, and basic client "
          "metadata (Chrome version, release channel, and Gemini onboarding "
          "state)."
        destination: GOOGLE_OWNED_SERVICE
        legacy_api_url: "https://gemini.google.com/glic"
        internal {
          contacts {
            owners: "//chrome/browser/glic/OWNERS"
          }
        }
        user_data {
          type: CREDENTIALS
          type: EMAIL
          type: OTHER
        }
        last_reviewed: "2026-12-04"
      }
      policy {
        cookies_allowed: YES
        cookies_store: "user"
        setting:
          "Controlled by Gemini in Chrome settings and Chrome's Preload pages "
          "setting."
        chrome_policy {
          GeminiSettings {
            GeminiSettings: 1
          }
          GenAiDefaultSettings {
            GenAiDefaultSettings: 2
          }
        }
      })");

}  // namespace

// Lightweight network warmer for Gemini in Chrome (Glic) under
// PrivilegedWebContents.
//
// In PrivilegedWebContents, Service Workers are disabled
// (disallow_service_worker_control = true), and spinning up a full background
// WebContents in GlicWebContentsWarmingPool requires 50-100+ MB of RAM for the
// renderer process (unviable on mobile Android or under memory pressure).
// Furthermore, the web client updates frequently with changing hashed JS/CSS
// bundle URLs.
//
// GlicNetworkWarmer resolves this by:
// 1. Sending a lightweight `Sec-Purpose: prefetch` request to the Glic entry
//    point using `SimpleURLLoader::DownloadAsStream` with matching
//    `IsolationInfo`, rejecting cross-origin redirects (e.g., login pages).
// 2. Discovering subresource URLs from `Link:` headers — both `rel=preload` /
//    `rel=modulepreload` (from `parsed_headers->link_headers`) and RFC 9842
//    `rel=compression-dictionary` (parsed from raw `Link` headers).
// 3. Fetching those resources (with bounded concurrency) into the HTTP disk
//    cache and SharedDictionaryStorage via `DownloadAsStream` with a no-op
//    draining consumer (ensuring response bodies are always drained through the
//    data pipe so SharedDictionaryDataPipeWriter commits dictionaries
//    reliably).
// All accomplished with 0 renderer processes and 0 MB of renderer memory.
class GlicNetworkWarmer {
 public:
  using WarmupMetrics = GlicNetworkWarmupController::WarmupMetrics;

  static std::unique_ptr<GlicNetworkWarmer> Warm(
      Profile* profile,
      const GURL& entry_url,
      base::OnceCallback<void(WarmupMetrics)> callback,
      scoped_refptr<network::SharedURLLoaderFactory>
          url_loader_factory_override = nullptr) {
    auto warmer = std::make_unique<GlicNetworkWarmer>(profile);
    warmer->Start(entry_url, std::move(callback),
                  std::move(url_loader_factory_override));
    return warmer;
  }

  explicit GlicNetworkWarmer(Profile* profile) : profile_(profile) {
    CHECK(profile_);
  }
  ~GlicNetworkWarmer() = default;

  GlicNetworkWarmer(const GlicNetworkWarmer&) = delete;
  GlicNetworkWarmer& operator=(const GlicNetworkWarmer&) = delete;

 private:
  // No-op SimpleURLLoaderStreamConsumer that drains the response body through
  // the Mojo data pipe so the Network Service always creates a consumer pipe
  // (required for SharedDictionaryDataPipeWriter to commit dictionaries).
  class DrainingStreamConsumer : public network::SimpleURLLoaderStreamConsumer {
   public:
    DrainingStreamConsumer(
        size_t max_bytes,
        base::OnceCallback<void(bool success, bool exceeded_max_bytes)>
            on_complete)
        : max_bytes_(max_bytes), on_complete_(std::move(on_complete)) {}
    ~DrainingStreamConsumer() override = default;

    void OnDataReceived(std::string_view string_piece,
                        base::OnceClosure resume) override {
      if (string_piece.size() > max_bytes_ - bytes_received_) {
        if (on_complete_) {
          std::move(on_complete_)
              .Run(/*success=*/false, /*exceeded_max_bytes=*/true);
        }
        return;
      }
      bytes_received_ += string_piece.size();
      std::move(resume).Run();
    }

    void OnComplete(bool success) override {
      if (on_complete_) {
        std::move(on_complete_).Run(success, /*exceeded_max_bytes=*/false);
      }
    }

    void OnRetry(base::OnceClosure start_retry) override {
      bytes_received_ = 0;
      std::move(start_retry).Run();
    }

   private:
    const size_t max_bytes_;
    base::OnceCallback<void(bool success, bool exceeded_max_bytes)>
        on_complete_;
    size_t bytes_received_ = 0;
  };

  struct LoaderEntry {
    // `consumer` must outlive `loader` per SimpleURLLoader::DownloadAsStream.
    std::unique_ptr<DrainingStreamConsumer> consumer;
    std::unique_ptr<network::SimpleURLLoader> loader;
  };

  struct SubresourceRequest {
    GURL url;
    network::mojom::RequestDestination destination;
    network::mojom::RequestMode mode;
    network::mojom::CredentialsMode credentials_mode;
    bool is_dictionary = false;
  };

  void Start(const GURL& entry_url,
             base::OnceCallback<void(WarmupMetrics)> callback,
             scoped_refptr<network::SharedURLLoaderFactory>
                 url_loader_factory_override) {
    entry_url_ = entry_url;
    callback_ = std::move(callback);
    start_time_ = base::TimeTicks::Now();

    const url::Origin origin = url::Origin::Create(entry_url_);
    scoped_refptr<network::SharedURLLoaderFactory> browser_factory;
    if (url_loader_factory_override) {
      url_loader_factory_override->Clone(
          url_loader_factory_.BindNewPipeAndPassReceiver());
      browser_factory = std::move(url_loader_factory_override);
    } else {
      auto factory_params = network::mojom::URLLoaderFactoryParams::New();
      factory_params->process_id = network::OriginatingProcessId::browser();
      factory_params->is_trusted = false;
      factory_params->request_initiator_origin_lock = origin;
      factory_params->isolation_info = net::IsolationInfo::Create(
          net::IsolationInfo::RequestType::kOther, origin, origin,
          net::SiteForCookies::FromOrigin(origin));

      auto client_security_state = network::mojom::ClientSecurityState::New();
      client_security_state->is_web_secure_context = true;
      client_security_state->ip_address_space =
          network::mojom::IPAddressSpace::kPublic;
      client_security_state->local_network_access_request_policy =
          network::mojom::LocalNetworkAccessRequestPolicy::kBlock;
      factory_params->client_security_state = std::move(client_security_state);

      profile_->GetDefaultStoragePartition()
          ->GetNetworkContext()
          ->CreateURLLoaderFactory(
              url_loader_factory_.BindNewPipeAndPassReceiver(),
              std::move(factory_params));

      browser_factory = profile_->GetDefaultStoragePartition()
                            ->GetURLLoaderFactoryForBrowserProcess();
    }

    auto request = std::make_unique<network::ResourceRequest>();
    request->url = entry_url_;
    request->load_flags = net::LOAD_BYPASS_CACHE | net::LOAD_DISABLE_CACHE;
    request->credentials_mode = network::mojom::CredentialsMode::kInclude;
    request->headers.SetHeader("Sec-Purpose", "prefetch");
    request->trusted_params = network::ResourceRequest::TrustedParams();
    request->trusted_params->isolation_info = net::IsolationInfo::Create(
        net::IsolationInfo::RequestType::kMainFrame, origin, origin,
        net::SiteForCookies::FromUrl(entry_url_));
    request->site_for_cookies =
        request->trusted_params->isolation_info.site_for_cookies();
    request->skip_service_worker = true;
    request->shared_dictionary_writer_enabled = true;
    GlicURLLoaderThrottle::SetHeaders(&request->cors_exempt_headers, profile_);

    entry_loader_.consumer = std::make_unique<DrainingStreamConsumer>(
        kMaxResponseBytes, base::BindOnce(&GlicNetworkWarmer::OnEntryComplete,
                                          weak_ptr_factory_.GetWeakPtr()));
    entry_loader_.loader = network::SimpleURLLoader::Create(std::move(request),
                                                            kTrafficAnnotation);
    entry_loader_.loader->SetTimeoutDuration(kRequestTimeout);
    entry_loader_.loader->SetOnRedirectCallback(base::BindRepeating(
        &GlicNetworkWarmer::OnEntryRedirect, weak_ptr_factory_.GetWeakPtr()));
    entry_loader_.loader->DownloadAsStream(browser_factory.get(),
                                           entry_loader_.consumer.get());
  }

  void OnEntryRedirect(const GURL& url_before_redirect,
                       const net::RedirectInfo& redirect_info,
                       const network::mojom::URLResponseHead& response_head,
                       std::vector<std::string>* removed_headers) {
    const url::Origin expected_origin = url::Origin::Create(entry_url_);
    if (!redirect_info.new_url.is_valid() ||
        !expected_origin.IsSameOriginWith(redirect_info.new_url)) {
      DLOG(WARNING)
          << "GlicNetworkWarmer: Rejecting cross-origin redirect from "
          << url::Origin::Create(url_before_redirect) << " to "
          << url::Origin::Create(redirect_info.new_url);
      entry_loader_.loader.reset();
      entry_loader_.consumer.reset();
      metrics_.success = false;
      FinishWarmup(GlicNetworkWarmupResult::kEntryRedirectedCrossOrigin);
    }
  }

  void OnEntryComplete(bool success, bool exceeded_max_bytes) {
    auto* loader = entry_loader_.loader.get();
    if (exceeded_max_bytes || !success || !loader ||
        loader->NetError() != net::OK || !loader->ResponseInfo() ||
        !loader->ResponseInfo()->headers ||
        !loader->ResponseInfo()->parsed_headers) {
      const std::string error =
          exceeded_max_bytes
              ? "exceeded size limit"
              : (loader ? net::ErrorToString(loader->NetError()) : "null");
      entry_loader_.loader.reset();
      entry_loader_.consumer.reset();
      DLOG(WARNING) << "GlicNetworkWarmer: Failed to fetch entry headers ("
                    << error << ")";
      metrics_.success = false;
      FinishWarmup(GlicNetworkWarmupResult::kEntryFetchFailed);
      return;
    }

    const url::Origin origin = url::Origin::Create(entry_url_);
    const GURL& final_url = loader->GetFinalURL();
    if (!final_url.is_valid() || !origin.IsSameOriginWith(final_url)) {
      DLOG(WARNING) << "GlicNetworkWarmer: Entry final URL left expected "
                       "origin: "
                    << url::Origin::Create(final_url);
      entry_loader_.loader.reset();
      entry_loader_.consumer.reset();
      metrics_.success = false;
      FinishWarmup(GlicNetworkWarmupResult::kEntryRedirectedCrossOrigin);
      return;
    }

    metrics_.total_bytes_fetched += GetNetworkBytesReceived(*loader);

    std::set<GURL> seen_urls;

    // First, parse RFC 9842 `Link: <...>; rel="compression-dictionary"`
    // headers from raw Link headers, since Network Service's
    // `parsed_headers->link_headers` only parses dns-prefetch, preconnect,
    // preload, and modulepreload.
    if (std::optional<std::string> raw_link_header =
            loader->ResponseInfo()->headers->GetNormalizedHeader("link")) {
      for (const auto& value :
           link_header_util::SplitLinkHeader(*raw_link_header)) {
        if (queued_subresources_.size() >=
            GlicNetworkWarmupController::kMaxSubresourcesToWarm) {
          break;
        }
        std::unordered_map<std::string, std::optional<std::string>> attrs;
        std::optional<std::string> raw_url =
            link_header_util::ParseLinkHeaderValue(value, attrs);
        if (!raw_url) {
          continue;
        }
        auto rel_it = attrs.find("rel");
        if (rel_it == attrs.end() || !rel_it->second.has_value()) {
          continue;
        }
        bool is_compression_dictionary = false;
        for (std::string_view token : base::SplitStringPiece(
                 *rel_it->second, base::kWhitespaceASCII, base::TRIM_WHITESPACE,
                 base::SPLIT_WANT_NONEMPTY)) {
          if (base::EqualsCaseInsensitiveASCII(token,
                                               "compression-dictionary")) {
            is_compression_dictionary = true;
            break;
          }
        }
        if (!is_compression_dictionary) {
          continue;
        }
        GURL resolved_url = final_url.Resolve(*raw_url);
        if (!resolved_url.is_valid() ||
            !resolved_url.SchemeIs(url::kHttpsScheme) ||
            !seen_urls.insert(resolved_url).second) {
          continue;
        }
        // Match Blink's FetchCompressionDictionaryIfNeeded (RFC 9842 / WHATWG
        // HTML): CORS mode, defaulting to anonymous (`kSameOrigin` credentials)
        // unless `crossorigin="use-credentials"` is explicitly specified.
        auto credentials_mode = network::mojom::CredentialsMode::kSameOrigin;
        auto cross_origin_it = attrs.find("crossorigin");
        if (cross_origin_it != attrs.end() &&
            cross_origin_it->second.has_value() &&
            base::EqualsCaseInsensitiveASCII(*cross_origin_it->second,
                                             "use-credentials")) {
          credentials_mode = network::mojom::CredentialsMode::kInclude;
        }
        queued_subresources_.push_back(SubresourceRequest{
            .url = std::move(resolved_url),
            .destination =
                network::mojom::RequestDestination::kCompressionDictionary,
            .mode = network::mojom::RequestMode::kCors,
            .credentials_mode = credentials_mode,
            .is_dictionary = true,
        });
      }
    }

    // Next, warm `rel=preload` and `rel=modulepreload` links from the Network
    // Service's parsed Link headers.
    const auto& link_headers =
        loader->ResponseInfo()->parsed_headers->link_headers;
    for (const auto& link : link_headers) {
      if (queued_subresources_.size() >=
          GlicNetworkWarmupController::kMaxSubresourcesToWarm) {
        break;
      }
      if (link->rel != network::mojom::LinkRelAttribute::kPreload &&
          link->rel != network::mojom::LinkRelAttribute::kModulePreload) {
        continue;
      }
      if (!link->href.is_valid() || !link->href.SchemeIs(url::kHttpsScheme) ||
          !seen_urls.insert(link->href).second) {
        continue;
      }

      // Per Fetch / HTML preload spec, modulepreload, font, fetch, and any link
      // with an explicit crossorigin attribute use CORS mode. In particular,
      // cross-origin `as=fetch` must use CORS so responses are not opaque
      // (which SharedDictionaryStorage rejects).
      const bool use_cors =
          link->rel == network::mojom::LinkRelAttribute::kModulePreload ||
          link->as == network::mojom::LinkAsAttribute::kFont ||
          link->as == network::mojom::LinkAsAttribute::kFetch ||
          link->cross_origin !=
              network::mojom::CrossOriginAttribute::kUnspecified;

      auto destination = network::mojom::RequestDestination::kEmpty;
      if (link->rel == network::mojom::LinkRelAttribute::kModulePreload ||
          link->as == network::mojom::LinkAsAttribute::kScript) {
        destination = network::mojom::RequestDestination::kScript;
      } else if (link->as == network::mojom::LinkAsAttribute::kStyleSheet) {
        destination = network::mojom::RequestDestination::kStyle;
      } else if (link->as == network::mojom::LinkAsAttribute::kFont) {
        destination = network::mojom::RequestDestination::kFont;
      } else if (link->as == network::mojom::LinkAsAttribute::kImage) {
        destination = network::mojom::RequestDestination::kImage;
      }

      network::mojom::RequestMode mode;
      network::mojom::CredentialsMode credentials_mode;
      if (use_cors) {
        mode = network::mojom::RequestMode::kCors;
        credentials_mode =
            link->cross_origin ==
                    network::mojom::CrossOriginAttribute::kUseCredentials
                ? network::mojom::CredentialsMode::kInclude
                : network::mojom::CredentialsMode::kSameOrigin;
      } else {
        mode = network::mojom::RequestMode::kNoCors;
        credentials_mode = network::mojom::CredentialsMode::kInclude;
      }

      queued_subresources_.push_back(SubresourceRequest{
          .url = link->href,
          .destination = destination,
          .mode = mode,
          .credentials_mode = credentials_mode,
          .is_dictionary = false,
      });
    }

    if (queued_subresources_.empty()) {
      metrics_.success = false;
      FinishWarmup(GlicNetworkWarmupResult::kNoSubresourcesFound);
      return;
    }

    StartNextSubresources();
  }

  void StartNextSubresources() {
    while (active_subresource_loaders_.size() <
               GlicNetworkWarmupController::kMaxConcurrentSubresources &&
           !queued_subresources_.empty()) {
      SubresourceRequest request = std::move(queued_subresources_.front());
      queued_subresources_.pop_front();
      StartSubresourceRequest(std::move(request));
    }
  }

  void StartSubresourceRequest(SubresourceRequest request) {
    const url::Origin origin = url::Origin::Create(entry_url_);
    auto sub_request = std::make_unique<network::ResourceRequest>();
    sub_request->url = std::move(request.url);
    sub_request->method = "GET";
    sub_request->destination = request.destination;
    sub_request->mode = request.mode;
    sub_request->credentials_mode = request.credentials_mode;
    sub_request->load_flags = net::LOAD_NORMAL;
    sub_request->request_initiator = origin;
    sub_request->site_for_cookies = net::SiteForCookies::FromOrigin(origin);
    sub_request->skip_service_worker = true;
    sub_request->shared_dictionary_writer_enabled = true;
    GlicURLLoaderThrottle::SetHeaders(&sub_request->cors_exempt_headers,
                                      profile_);

    const size_t loader_id = next_loader_id_++;
    LoaderEntry entry;
    entry.consumer = std::make_unique<DrainingStreamConsumer>(
        kMaxResponseBytes,
        base::BindOnce(&GlicNetworkWarmer::OnSubresourceComplete,
                       weak_ptr_factory_.GetWeakPtr(), loader_id,
                       request.is_dictionary));
    entry.loader = network::SimpleURLLoader::Create(std::move(sub_request),
                                                    kTrafficAnnotation);
    entry.loader->SetTimeoutDuration(kRequestTimeout);
    entry.loader->SetOnRedirectCallback(base::BindRepeating(
        &GlicNetworkWarmer::OnSubresourceRedirect,
        weak_ptr_factory_.GetWeakPtr(), loader_id, request.is_dictionary));
    auto* raw_loader = entry.loader.get();
    auto* raw_consumer = entry.consumer.get();
    active_subresource_loaders_.emplace(loader_id, std::move(entry));

    raw_loader->DownloadAsStream(url_loader_factory_.get(), raw_consumer);
  }

  void OnSubresourceRedirect(
      size_t loader_id,
      bool is_dictionary,
      const GURL& url_before_redirect,
      const net::RedirectInfo& redirect_info,
      const network::mojom::URLResponseHead& response_head,
      std::vector<std::string>* removed_headers) {
    if (!redirect_info.new_url.is_valid() ||
        !redirect_info.new_url.SchemeIs(url::kHttpsScheme)) {
      DLOG(WARNING)
          << "GlicNetworkWarmer: Rejecting non-HTTPS subresource redirect from "
          << url::Origin::Create(url_before_redirect) << " to "
          << url::Origin::Create(redirect_info.new_url);
      OnSubresourceComplete(loader_id, is_dictionary, /*success=*/false,
                            /*exceeded_max_bytes=*/false);
    }
  }

  void OnSubresourceComplete(size_t loader_id,
                             bool is_dictionary,
                             bool success,
                             bool exceeded_max_bytes) {
    auto it = active_subresource_loaders_.find(loader_id);
    if (it != active_subresource_loaders_.end()) {
      auto* loader = it->second.loader.get();
      if (!exceeded_max_bytes && success && loader &&
          loader->NetError() == net::OK && loader->ResponseInfo() &&
          loader->ResponseInfo()->headers) {
        metrics_.subresources_warmed++;
        if (is_dictionary) {
          metrics_.dictionaries_warmed++;
        }
        metrics_.total_bytes_fetched += GetNetworkBytesReceived(*loader);
      }
      active_subresource_loaders_.erase(it);
    }

    StartNextSubresources();

    if (active_subresource_loaders_.empty() && queued_subresources_.empty()) {
      if (metrics_.subresources_warmed > 0) {
        metrics_.success = true;
        FinishWarmup(GlicNetworkWarmupResult::kSuccess);
      } else {
        metrics_.success = false;
        FinishWarmup(GlicNetworkWarmupResult::kAllSubresourcesFailed);
      }
    }
  }

  void FinishWarmup(GlicNetworkWarmupResult result) {
    if (!callback_) {
      return;
    }
    GlicMetricReporter reporter(profile_);
    reporter.RecordEnumeration("NetworkWarmup.Result", result);
    reporter.RecordMediumTimes("NetworkWarmup.Duration",
                               base::TimeTicks::Now() - start_time_);
    if (result != GlicNetworkWarmupResult::kEntryFetchFailed &&
        result != GlicNetworkWarmupResult::kEntryRedirectedCrossOrigin) {
      reporter.RecordExactLinear(
          "NetworkWarmup.SubresourcesWarmed", metrics_.subresources_warmed,
          GlicNetworkWarmupController::kMaxSubresourcesToWarm + 1);
      reporter.RecordExactLinear(
          "NetworkWarmup.DictionariesWarmed", metrics_.dictionaries_warmed,
          GlicNetworkWarmupController::kMaxSubresourcesToWarm + 1);
      reporter.RecordCounts10000(
          "NetworkWarmup.TotalBytesFetched",
          base::saturated_cast<int>(metrics_.total_bytes_fetched / 1024));
    }
    // Post the completion callback so the owner's cleanup (destroying `this`)
    // never runs re-entrantly while a warmer method is on the stack. Binding to
    // `weak_ptr_factory_` ensures destroying `this` cancels the pending call.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&GlicNetworkWarmer::RunCallback,
                                  weak_ptr_factory_.GetWeakPtr(),
                                  std::move(callback_), metrics_));
  }

  void RunCallback(base::OnceCallback<void(WarmupMetrics)> callback,
                   WarmupMetrics metrics) {
    std::move(callback).Run(metrics);
  }

  raw_ptr<Profile> profile_;
  GURL entry_url_;
  base::OnceCallback<void(WarmupMetrics)> callback_;
  base::TimeTicks start_time_;

  LoaderEntry entry_loader_;
  base::circular_deque<SubresourceRequest> queued_subresources_;
  base::flat_map<size_t, LoaderEntry> active_subresource_loaders_;
  size_t next_loader_id_ = 0;
  mojo::Remote<network::mojom::URLLoaderFactory> url_loader_factory_;

  WarmupMetrics metrics_;

  base::WeakPtrFactory<GlicNetworkWarmer> weak_ptr_factory_{this};
};

namespace {

GlicNetworkWarmupFeatureParams GetClampedWarmupParams(Profile* profile) {
  GlicNetworkWarmupFeatureParams params =
      GetGlicProviderSpec(profile).GetNetworkWarmupFeatureParams();
  params.interval = std::max(params.interval,
                             GlicNetworkWarmupController::kMinWarmupInterval);
  return params;
}

bool IsNetworkSuitable(bool allow_cellular) {
  if (!allow_cellular &&
      (net::NetworkChangeNotifier::IsConnectionCellular(
           net::NetworkChangeNotifier::GetConnectionType()) ||
       net::NetworkChangeNotifier::GetConnectionCost() ==
           net::NetworkChangeNotifier::CONNECTION_COST_METERED)) {
    return false;
  }
  return true;
}

}  // namespace

class GlicNetworkWarmupController::ConnectionObserver
    : public net::NetworkChangeNotifier::ConnectionTypeObserver {
 public:
  ConnectionObserver(bool allow_cellular, base::RepeatingClosure on_suitable)
      : allow_cellular_(allow_cellular), on_suitable_(std::move(on_suitable)) {
    net::NetworkChangeNotifier::AddConnectionTypeObserver(this);
  }

  ~ConnectionObserver() override {
    net::NetworkChangeNotifier::RemoveConnectionTypeObserver(this);
  }

  ConnectionObserver(const ConnectionObserver&) = delete;
  ConnectionObserver& operator=(const ConnectionObserver&) = delete;

  void OnConnectionTypeChanged(
      net::NetworkChangeNotifier::ConnectionType type) override {
    if (IsNetworkSuitable(allow_cellular_)) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                               on_suitable_);
    }
  }

 private:
  bool allow_cellular_;
  base::RepeatingClosure on_suitable_;
};

GlicNetworkWarmupController::GlicNetworkWarmupController(Profile* profile)
    : GlicNetworkWarmupController(
          profile,
          base::BindRepeating(&GlicNetworkWarmupScheduler::Create)) {}

GlicNetworkWarmupController::GlicNetworkWarmupController(
    Profile* profile,
    SchedulerFactory scheduler_factory)
    : profile_(profile),
      params_(GetClampedWarmupParams(profile)),
      startup_scheduler_(GlicWarmingScheduler::Options{
          .use_performance_manager = params_.use_performance_manager,
          .delay = params_.startup_delay,
          .record_metrics = false,
      }) {
  CHECK(profile_);
  scheduler_ = scheduler_factory.Run(
      params_.allow_cellular,
      base::BindRepeating(&GlicNetworkWarmupController::RunScheduledWarmup,
                          weak_ptr_factory_.GetWeakPtr()),
      base::BindRepeating(&GlicNetworkWarmupController::CancelActiveWarmup,
                          weak_ptr_factory_.GetWeakPtr()));
  CHECK(scheduler_);
}

GlicNetworkWarmupController::~GlicNetworkWarmupController() {
  startup_scheduler_.Cancel();
  connection_observer_.reset();
  active_warmer_.reset();
  warmup_finished_callback_.Reset();
  scheduler_.reset();
}

bool GlicNetworkWarmupController::IsNetworkSuitableForWarming() const {
  return IsNetworkSuitable(params_.allow_cellular);
}

bool GlicNetworkWarmupController::IsProfileEligible() const {
  // Share profile lifecycle, readiness, and pinned-to-tabstrip prerequisites
  // with GlicWebContentsWarmingPool (skipping device RAM / memory-pressure
  // gates because network warming spawns no renderer process).
  if (!params_.enabled || !IsPrewarmingEnabledForTesting() ||
      CheckPrewarmingProfileEligibility(profile_) !=
          GlicPrewarmingChecksResult::kSuccess ||
      (!params_.allow_without_fre &&
       !GlicEnabling::IsEnabledAndConsentForProfile(profile_))) {
    return false;
  }
  PrefService* prefs = profile_->GetPrefs();
  return prefs && prefetch::IsSomePreloadingEnabled(*prefs) ==
                      content::PreloadingEligibility::kEligible;
}

bool GlicNetworkWarmupController::ShouldWarm() const {
  return IsProfileEligible() && IsNetworkSuitableForWarming() &&
         GetDelayUntilNextWarmup().is_zero();
}

base::TimeDelta GlicNetworkWarmupController::GetDelayUntilNextWarmup() const {
  base::TimeDelta delay;
  if (!profile_->GetPrefs()) {
    delay = params_.interval;
  } else {
    const base::Time last_warmup =
        profile_->GetPrefs()->GetTime(prefs::kGlicLastNetworkWarmupTime);
    const base::Time now = base::Time::Now();
    // Ignore persisted timestamps in the future (e.g. after a backward clock
    // jump) so warmup does not stall indefinitely.
    if (!last_warmup.is_null() && last_warmup <= now) {
      const base::Time next_warmup = last_warmup + params_.interval;
      if (next_warmup > now) {
        delay = next_warmup - now;
      }
    }
  }
  if (!last_failed_attempt_time_.is_null()) {
    const base::TimeDelta failure_cooldown =
        std::min(params_.interval, base::Hours(1));
    const base::TimeTicks next_attempt =
        last_failed_attempt_time_ + failure_cooldown;
    const base::TimeTicks now_ticks = base::TimeTicks::Now();
    if (next_attempt > now_ticks) {
      delay = std::max(delay, next_attempt - now_ticks);
    }
  }
  return delay;
}

void GlicNetworkWarmupController::ScheduleStartupWarmup() {
  if (!params_.enabled) {
    return;
  }
  startup_scheduler_.Schedule(
      base::BindOnce(&GlicNetworkWarmupController::MaybeStartWarmup,
                     weak_ptr_factory_.GetWeakPtr()));
}

void GlicNetworkWarmupController::MaybeStartWarmup() {
  if (!params_.enabled || active_warmer_) {
    return;
  }

  if (!IsProfileEligible()) {
    // Profile is not ready, not consented (when required), or has preloading
    // disabled; back off in-process without attaching a persistent
    // ConnectionObserver or waking the browser in the background.
    connection_observer_.reset();
    const base::TimeDelta backoff = std::min(params_.interval, base::Hours(1));
    scheduler_->Schedule(backoff, /*persist_across_restarts=*/false);
    return;
  }

  const base::TimeDelta delay_until_next = GetDelayUntilNextWarmup();
  if (delay_until_next > base::TimeDelta()) {
    connection_observer_.reset();
    scheduler_->Schedule(delay_until_next, /*persist_across_restarts=*/true);
    return;
  }

  if (!IsNetworkSuitableForWarming()) {
    // Wait for a connection-type change (e.g., cellular -> Wi-Fi) while also
    // scheduling a fallback retry (which on Android registers an unmetered
    // background task so warming still happens if Chrome is killed while on
    // cellular, and on desktop handles metered Wi-Fi where ConnectionType does
    // not change when meteredness toggles).
    if (!connection_observer_) {
      connection_observer_ = std::make_unique<ConnectionObserver>(
          params_.allow_cellular,
          base::BindRepeating(&GlicNetworkWarmupController::MaybeStartWarmup,
                              weak_ptr_factory_.GetWeakPtr()));
    }
    const base::TimeDelta network_retry =
        std::min(params_.interval, base::Hours(1));
    scheduler_->Schedule(network_retry, /*persist_across_restarts=*/true);
    return;
  }

  connection_observer_.reset();

  const GURL guest_url = GetGuestURL(profile_);
  if (!guest_url.is_valid()) {
    return;
  }

  startup_scheduler_.Cancel();
  scheduler_->Cancel();

  active_warmer_ = GlicNetworkWarmer::Warm(
      profile_, guest_url,
      base::BindOnce(
          [](base::WeakPtr<GlicNetworkWarmupController> self,
             GlicNetworkWarmer::WarmupMetrics metrics) {
            if (!self) {
              return;
            }
            self->active_warmer_.reset();
            if (metrics.success) {
              self->last_failed_attempt_time_ = base::TimeTicks();
              if (self->profile_->GetPrefs()) {
                self->profile_->GetPrefs()->SetTime(
                    prefs::kGlicLastNetworkWarmupTime, base::Time::Now());
              }
            } else {
              self->last_failed_attempt_time_ = base::TimeTicks::Now();
            }
            const bool eligible = self->IsProfileEligible();
            const base::TimeDelta next_delay =
                (eligible && metrics.success)
                    ? self->params_.interval
                    : std::min(self->params_.interval, base::Hours(1));
            self->scheduler_->Schedule(next_delay,
                                       /*persist_across_restarts=*/eligible);
            if (self->warmup_finished_callback_) {
              std::move(self->warmup_finished_callback_).Run();
            }
          },
          weak_ptr_factory_.GetWeakPtr()),
      url_loader_factory_for_testing_);
}

void GlicNetworkWarmupController::RunScheduledWarmup(
    base::OnceClosure on_finished) {
  MaybeStartWarmup();
  if (active_warmer_) {
    if (on_finished) {
      warmup_finished_callback_ = std::move(on_finished);
    }
    return;
  }
  if (on_finished) {
    std::move(on_finished).Run();
  }
}

void GlicNetworkWarmupController::CancelActiveWarmup() {
  active_warmer_.reset();
  warmup_finished_callback_.Reset();
}

void GlicNetworkWarmupController::WarmUrlForTesting(
    const GURL& entry_url,
    base::OnceCallback<void(WarmupMetrics)> callback) {
  active_warmer_ = GlicNetworkWarmer::Warm(
      profile_, entry_url,
      base::BindOnce(
          [](base::WeakPtr<GlicNetworkWarmupController> self,
             base::OnceCallback<void(WarmupMetrics)> user_callback,
             WarmupMetrics metrics) {
            if (self) {
              self->active_warmer_.reset();
            }
            std::move(user_callback).Run(metrics);
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)),
      url_loader_factory_for_testing_);
}

void GlicNetworkWarmupController::SetURLLoaderFactoryForTesting(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory) {
  url_loader_factory_for_testing_ = std::move(url_loader_factory);
}

}  // namespace glic
