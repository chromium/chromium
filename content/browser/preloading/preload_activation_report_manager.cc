// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/preload_activation_report_manager.h"

#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/unguessable_token.h"
#include "content/browser/devtools/devtools_instrumentation.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/common/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/cookie_access_details.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_options.h"
#include "net/cookies/cookie_partition_key_collection.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/cookies/cookie_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/devtools_observer_util.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/cookie_access_observer.mojom.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom-shared.h"
#include "url/origin.h"

namespace content {

namespace {
const void* const kPreloadActivationReportManagerKey =
    &kPreloadActivationReportManagerKey;
}  // namespace

// static
PreloadActivationReportManager*
PreloadActivationReportManager::GetOrCreateForBrowserContext(
    BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  CHECK(browser_context);

  auto* manager = static_cast<PreloadActivationReportManager*>(
      browser_context->GetUserData(kPreloadActivationReportManagerKey));
  if (manager) {
    return manager;
  }

  auto new_manager = base::WrapUnique(new PreloadActivationReportManager());
  manager = new_manager.get();
  browser_context->SetUserData(kPreloadActivationReportManagerKey,
                               std::move(new_manager));
  return manager;
}

PreloadActivationReportManager::LoaderInfo::LoaderInfo() = default;
PreloadActivationReportManager::LoaderInfo::~LoaderInfo() = default;
PreloadActivationReportManager::LoaderInfo::LoaderInfo(LoaderInfo&&) = default;
PreloadActivationReportManager::LoaderInfo&
PreloadActivationReportManager::LoaderInfo::operator=(LoaderInfo&&) = default;

PreloadActivationReportManager::PreloadActivationReportManager() = default;

PreloadActivationReportManager::~PreloadActivationReportManager() = default;

void PreloadActivationReportManager::ReportActivation(
    const GURL& endpoint,
    RenderFrameHost* rfh,
    PreloadActivationReportType report_type,
    const net::cookie_util::ParsedRequestCookies& request_cookies,
    const GURL& cookie_url) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  CHECK(rfh);
  CHECK(rfh->IsInPrimaryMainFrame());

  base::UmaHistogramEnumeration("Preloading.ActivationBeacon.ReportPreloadType",
                                report_type);

  std::string devtools_request_id = base::UnguessableToken::Create().ToString();

  // TODO(crbug.com/499814382): Audit if the other parameters of the request.
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = endpoint;
  request->method = net::HttpRequestHeaders::kGetMethod;
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  request->skip_service_worker = true;
  request->devtools_request_id = devtools_request_id;
  request->resource_type = static_cast<int>(blink::mojom::ResourceType::kPing);
  if (base::FeatureList::IsEnabled(
          features::kPreloadActivationReportWithExtensionInterception)) {
    request->request_initiator = rfh->GetLastCommittedOrigin();
  }

  scoped_refptr<network::SharedURLLoaderFactory> shared_factory;
  mojo::Remote<network::mojom::URLLoaderFactory> frame_factory;
  if (url_loader_factory_for_testing_) {
    shared_factory = url_loader_factory_for_testing_;
  } else if (base::FeatureList::IsEnabled(
                 features::kPreloadActivationReportWithExtensionInterception)) {
    rfh->CreateNetworkServiceDefaultFactory(
        frame_factory.BindNewPipeAndPassReceiver());
  } else {
    shared_factory =
        rfh->GetStoragePartition()->GetURLLoaderFactoryForBrowserProcess();
  }

  FrameTreeNodeId frame_tree_node_id = rfh->GetFrameTreeNodeId();
  GlobalRenderFrameHostId rfh_id = rfh->GetGlobalId();
  net::CookieSettingOverrides cookie_setting_overrides =
      rfh->GetCookieSettingOverrides();

  const GURL& resolved_cookie_url =
      cookie_url.is_empty() ? endpoint : cookie_url;

  // Activation beacons are only sent for primary main-frame navigations, so
  // evaluate first-party cookie settings for `resolved_cookie_url` even if
  // `rfh` committed with an opaque sandboxed origin.
  if (request_cookies.empty() ||
      !GetContentClient()->browser()->IsFullCookieAccessAllowed(
          rfh->GetBrowserContext(), WebContents::FromRenderFrameHost(rfh),
          resolved_cookie_url,
          blink::StorageKey::CreateFirstParty(
              url::Origin::Create(resolved_cookie_url)),
          cookie_setting_overrides)) {
    SendActivationRequest(std::move(request), frame_tree_node_id, rfh_id,
                          cookie_setting_overrides, std::move(shared_factory),
                          std::move(frame_factory), /*sent_cookies=*/{});
    return;
  }

  base::flat_set<std::string> allowed_cookie_names =
      base::MakeFlatSet<std::string>(
          request_cookies, {}, &net::cookie_util::ParsedRequestCookie::first);

  // `MakeAllInclusive()` is safe because the returned cookies are filtered to
  // cookie names already sent on the initial prefetch or prerender request
  // (which passed SameSite and cookie policy checks), and it sets
  // `do_not_update_access_time`.
  rfh->GetStoragePartition()
      ->GetCookieManagerForBrowserProcess()
      ->GetCookieList(
          resolved_cookie_url, net::CookieOptions::MakeAllInclusive(),
          net::CookiePartitionKeyCollection(
              rfh->GetStorageKey().ToCookiePartitionKey()),
          base::BindOnce(
              &PreloadActivationReportManager::OnGotCookiesForActivation,
              weak_ptr_factory_.GetWeakPtr(), std::move(request),
              frame_tree_node_id, rfh_id, cookie_setting_overrides,
              std::move(shared_factory), std::move(frame_factory),
              std::move(allowed_cookie_names)));
}

void PreloadActivationReportManager::OnGotCookiesForActivation(
    std::unique_ptr<network::ResourceRequest> request,
    FrameTreeNodeId frame_tree_node_id,
    GlobalRenderFrameHostId rfh_id,
    net::CookieSettingOverrides cookie_setting_overrides,
    scoped_refptr<network::SharedURLLoaderFactory> shared_factory,
    mojo::Remote<network::mojom::URLLoaderFactory> frame_factory,
    base::flat_set<std::string> allowed_cookie_names,
    const net::CookieAccessResultList& cookies,
    const net::CookieAccessResultList& excluded_cookies) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  net::CookieAccessResultList filtered_cookies;
  for (const auto& cookie_with_access_result : cookies) {
    if (allowed_cookie_names.contains(
            cookie_with_access_result.cookie.Name())) {
      filtered_cookies.push_back(cookie_with_access_result);
    }
  }
  if (!filtered_cookies.empty()) {
    std::string serialized_cookies =
        net::CanonicalCookie::BuildCookieLine(filtered_cookies);
    if (!serialized_cookies.empty()) {
      request->headers.SetHeader(net::HttpRequestHeaders::kCookie,
                                 serialized_cookies);
    } else {
      filtered_cookies.clear();
    }
  }

  SendActivationRequest(std::move(request), frame_tree_node_id, rfh_id,
                        cookie_setting_overrides, std::move(shared_factory),
                        std::move(frame_factory), std::move(filtered_cookies));
}

void PreloadActivationReportManager::SendActivationRequest(
    std::unique_ptr<network::ResourceRequest> request,
    FrameTreeNodeId frame_tree_node_id,
    GlobalRenderFrameHostId rfh_id,
    net::CookieSettingOverrides cookie_setting_overrides,
    scoped_refptr<network::SharedURLLoaderFactory> shared_factory,
    mojo::Remote<network::mojom::URLLoaderFactory> frame_factory,
    net::CookieAccessResultList sent_cookies) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  url::Origin original_origin = url::Origin::Create(request->url);
  std::string devtools_request_id = request->devtools_request_id.value();

  if (!sent_cookies.empty()) {
    if (auto* rfh_impl = RenderFrameHostImpl::FromID(rfh_id)) {
      std::vector<network::mojom::CookieOrLineWithAccessResultPtr>
          reported_cookies;
      reported_cookies.reserve(sent_cookies.size());
      for (const auto& cookie_with_access_result : sent_cookies) {
        reported_cookies.push_back(
            network::mojom::CookieOrLineWithAccessResult::New(
                network::mojom::CookieOrLine::NewCookie(
                    cookie_with_access_result.cookie),
                cookie_with_access_result.access_result));
      }
      std::vector<network::mojom::CookieAccessDetailsPtr> details_vector;
      details_vector.push_back(network::mojom::CookieAccessDetails::New(
          network::mojom::CookieAccessDetails::Type::kRead, request->url,
          original_origin, original_origin,
          net::SiteForCookies::FromOrigin(original_origin),
          std::move(reported_cookies), devtools_request_id,
          /*is_ad_tagged=*/false, cookie_setting_overrides));
      rfh_impl->NotifyCookiesAccessed(
          std::move(details_vector),
          CookieAccessDetails::Source::kNonNavigation);
    }
  }

  devtools_instrumentation::OnPrefetchActivationBeaconWillBeSent(
      frame_tree_node_id, devtools_request_id, *request);

  constexpr net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation("preload_activation_beacon", R"(
          semantics {
            sender: "Preload Activation Beacon Manager"
            description:
              "Sends a GET request to notify the origin server that a "
              "prefetched or prerendered page was activated by a user "
              "navigation, allowing the site to accurately measure the "
              "precision and effectiveness of its speculative preloading."
            trigger:
              "A prefetched or prerendered page is consumed during navigation."
            destination: WEBSITE
            data:
              "The server-specified same-origin activation beacon URL (which "
              "may include server-provided query parameters) and current "
              "same-origin cookies from the cookie store whose names were sent "
              "with the initial prefetch or prerender request."
            user_data {
              type: SENSITIVE_URL
              type: OTHER
            }
            last_reviewed: "2026-12-07"
            internal {
              contacts {
                owners: "//content/browser/preloading/OWNERS"
              }
            }
          }
          policy {
            cookies_allowed: YES
            cookies_store: "user"
            setting:
              "Users can control this feature by changing the 'Preload pages' "
              "setting in Settings > Performance "
              "(chrome://settings/performance)."
            chrome_policy {
              NetworkPredictionOptions {
                NetworkPredictionOptions: 2
              }
            }
          }
        )");

  auto loader =
      network::SimpleURLLoader::Create(std::move(request), traffic_annotation);

  auto* loader_ptr = loader.get();

  LoaderInfo loader_info;
  loader_info.loader = std::move(loader);
  loader_info.devtools_request_id = devtools_request_id;
  loader_info.frame_tree_node_id = frame_tree_node_id;

  auto it = loaders_.insert(loaders_.end(), std::move(loader_info));

  loader_ptr->SetOnRedirectCallback(base::BindRepeating(
      [](base::WeakPtr<PreloadActivationReportManager> manager,
         UrlLoaderList::iterator it, const url::Origin& original_origin,
         const GURL& url_before_redirect,
         const net::RedirectInfo& redirect_info,
         const network::mojom::URLResponseHead& response_head,
         std::vector<std::string>* removed_headers) {
        if (manager) {
          manager->OnRedirect(it, original_origin, url_before_redirect,
                              redirect_info, response_head);
        }
      },
      weak_ptr_factory_.GetWeakPtr(), it, original_origin));

  network::mojom::URLLoaderFactory* factory =
      shared_factory
          ? static_cast<network::mojom::URLLoaderFactory*>(shared_factory.get())
          : frame_factory.get();

  loader_ptr->DownloadHeadersOnly(
      factory,
      base::BindOnce(
          [](base::WeakPtr<PreloadActivationReportManager> manager,
             UrlLoaderList::iterator it,
             scoped_refptr<network::SharedURLLoaderFactory> shared_keeper,
             mojo::Remote<network::mojom::URLLoaderFactory> frame_keeper,
             scoped_refptr<net::HttpResponseHeaders> headers) {
            if (manager) {
              manager->OnComplete(it, headers);
            }
          },
          weak_ptr_factory_.GetWeakPtr(), it, std::move(shared_factory),
          std::move(frame_factory)));
}

void PreloadActivationReportManager::OnRedirect(
    UrlLoaderList::iterator it,
    const url::Origin& original_origin,
    const GURL& url_before_redirect,
    const net::RedirectInfo& redirect_info,
    const network::mojom::URLResponseHead& response_head) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  // Enforce that the HTTP method must remain GET.
  if (redirect_info.new_method != net::HttpRequestHeaders::kGetMethod) {
    devtools_instrumentation::OnPrefetchActivationBeaconRequestComplete(
        it->frame_tree_node_id, it->devtools_request_id,
        network::URLLoaderCompletionStatus(net::ERR_ABORTED));
    base::UmaHistogramBoolean("Preloading.ActivationBeacon.ReportSuccess",
                              false);
    RemoveLoader(it);
    return;
  }

  if (!url::Origin::Create(redirect_info.new_url)
           .IsSameOriginWith(original_origin)) {
    devtools_instrumentation::OnPrefetchActivationBeaconRequestComplete(
        it->frame_tree_node_id, it->devtools_request_id,
        network::URLLoaderCompletionStatus(net::ERR_ABORTED));
    base::UmaHistogramBoolean("Preloading.ActivationBeacon.ReportSuccess",
                              false);
    RemoveLoader(it);
    return;
  }

  network::ResourceRequest redirected_request;
  redirected_request.url = redirect_info.new_url;
  redirected_request.method = redirect_info.new_method;
  redirected_request.referrer = GURL(redirect_info.new_referrer);
  redirected_request.devtools_request_id = it->devtools_request_id;
  redirected_request.resource_type =
      static_cast<int>(blink::mojom::ResourceType::kPing);

  auto redirect_head_info = network::ExtractDevToolsInfo(response_head);
  std::pair<const GURL&, const network::mojom::URLResponseHeadDevToolsInfo&>
      redirect_info_for_devtools{url_before_redirect, *redirect_head_info};

  devtools_instrumentation::OnPrefetchActivationBeaconWillBeSent(
      it->frame_tree_node_id, it->devtools_request_id, redirected_request,
      redirect_info_for_devtools);
}

void PreloadActivationReportManager::OnComplete(
    UrlLoaderList::iterator it,
    scoped_refptr<net::HttpResponseHeaders> headers) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  if (it->loader->ResponseInfo()) {
    devtools_instrumentation::OnPrefetchActivationBeaconResponseReceived(
        it->frame_tree_node_id, it->devtools_request_id,
        it->loader->GetFinalURL(), *it->loader->ResponseInfo());
  }

  network::URLLoaderCompletionStatus status(it->loader->NetError());
  devtools_instrumentation::OnPrefetchActivationBeaconRequestComplete(
      it->frame_tree_node_id, it->devtools_request_id, status);

  base::UmaHistogramBoolean(
      "Preloading.ActivationBeacon.ReportSuccess",
      it->loader->NetError() == net::OK && headers != nullptr);

  RemoveLoader(it);
}

void PreloadActivationReportManager::RemoveLoader(UrlLoaderList::iterator it) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  loaders_.erase(it);
}

}  // namespace content
