// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_PRELOADING_PRELOAD_ACTIVATION_REPORT_MANAGER_H_
#define CONTENT_BROWSER_PRELOADING_PRELOAD_ACTIVATION_REPORT_MANAGER_H_

#include <list>
#include <memory>
#include <string>

#include "base/containers/flat_set.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "content/common/content_export.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/cookies/cookie_util.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader_factory.mojom-forward.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace net {
struct RedirectInfo;
class HttpResponseHeaders;
}  // namespace net

namespace network {
struct ResourceRequest;
class SimpleURLLoader;
namespace mojom {
class URLResponseHead;
}  // namespace mojom
}  // namespace network

namespace content {

class BrowserContext;
struct GlobalRenderFrameHostId;
class RenderFrameHost;

// The preload type for which
// `PreloadActivationReportManager::ReportActivation` is called.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PreloadActivationReportType)
enum class PreloadActivationReportType {
  kPrefetch = 0,
  kPrerender = 1,
  kMaxValue = kPrerender,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PreloadActivationReportType)

// Manages sending activation beacons for prefetched or prerendered pages
// that have been consumed.
// This is bound to `BrowserContext` so that beacon requests can outlive
// their initiator documents.
class CONTENT_EXPORT PreloadActivationReportManager
    : public base::SupportsUserData::Data {
 public:
  ~PreloadActivationReportManager() override;

  PreloadActivationReportManager(const PreloadActivationReportManager&) =
      delete;
  PreloadActivationReportManager& operator=(
      const PreloadActivationReportManager&) = delete;

  static PreloadActivationReportManager* GetOrCreateForBrowserContext(
      BrowserContext* browser_context);

  // Sends a GET request to the specified endpoint carrying live cookies for
  // `cookie_url` (or `endpoint` if `cookie_url` is empty) filtered to the
  // cookie names present in `request_cookies`.
  void ReportActivation(
      const GURL& endpoint,
      RenderFrameHost* rfh,
      PreloadActivationReportType report_type,
      const net::cookie_util::ParsedRequestCookies& request_cookies = {},
      const GURL& cookie_url = GURL());

  size_t GetLoaderCountForTesting() const { return loaders_.size(); }

  void SetURLLoaderFactoryForTesting(
      scoped_refptr<network::SharedURLLoaderFactory> factory) {
    url_loader_factory_for_testing_ = std::move(factory);
  }

 private:
  struct LoaderInfo {
    LoaderInfo();
    ~LoaderInfo();
    LoaderInfo(const LoaderInfo&) = delete;
    LoaderInfo& operator=(const LoaderInfo&) = delete;
    LoaderInfo(LoaderInfo&&);
    LoaderInfo& operator=(LoaderInfo&&);

    std::unique_ptr<network::SimpleURLLoader> loader;
    std::string devtools_request_id;
    FrameTreeNodeId frame_tree_node_id;
  };
  using UrlLoaderList = std::list<LoaderInfo>;

  PreloadActivationReportManager();

  void OnGotCookiesForActivation(
      std::unique_ptr<network::ResourceRequest> request,
      FrameTreeNodeId frame_tree_node_id,
      GlobalRenderFrameHostId rfh_id,
      net::CookieSettingOverrides cookie_setting_overrides,
      scoped_refptr<network::SharedURLLoaderFactory> shared_factory,
      mojo::Remote<network::mojom::URLLoaderFactory> frame_factory,
      base::flat_set<std::string> allowed_cookie_names,
      const net::CookieAccessResultList& cookies,
      const net::CookieAccessResultList& excluded_cookies);
  void SendActivationRequest(
      std::unique_ptr<network::ResourceRequest> request,
      FrameTreeNodeId frame_tree_node_id,
      GlobalRenderFrameHostId rfh_id,
      net::CookieSettingOverrides cookie_setting_overrides,
      scoped_refptr<network::SharedURLLoaderFactory> shared_factory,
      mojo::Remote<network::mojom::URLLoaderFactory> frame_factory,
      net::CookieAccessResultList sent_cookies);
  void OnRedirect(UrlLoaderList::iterator it,
                  const url::Origin& original_origin,
                  const GURL& url_before_redirect,
                  const net::RedirectInfo& redirect_info,
                  const network::mojom::URLResponseHead& response_head);
  void OnComplete(UrlLoaderList::iterator it,
                  scoped_refptr<net::HttpResponseHeaders> headers);
  void RemoveLoader(UrlLoaderList::iterator it);

  UrlLoaderList loaders_;
  scoped_refptr<network::SharedURLLoaderFactory>
      url_loader_factory_for_testing_;
  base::WeakPtrFactory<PreloadActivationReportManager> weak_ptr_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_PRELOADING_PRELOAD_ACTIVATION_REPORT_MANAGER_H_
