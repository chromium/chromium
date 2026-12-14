// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_NETWORK_SERVICE_AW_PROXYING_URL_LOADER_FACTORY_H_
#define ANDROID_WEBVIEW_BROWSER_NETWORK_SERVICE_AW_PROXYING_URL_LOADER_FACTORY_H_

#include <memory>
#include <optional>
#include <vector>

#include "android_webview/browser/aw_contents_io_thread_client.h"
#include "android_webview/browser/aw_cookie_access_policy.h"
#include "android_webview/browser/http_headers/aw_header_interceptor_store.h"
#include "android_webview/browser/http_headers/aw_origin_matched_header.h"
#include "android_webview/browser/network_service/aw_browser_context_io_thread_handle.h"
#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "components/embedder_support/android/util/android_stream_reader_url_loader.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/cpp/request_destination.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/origin.h"

namespace net {
struct MutableNetworkTrafficAnnotationTag;
}

namespace network {
struct ResourceRequest;
}

namespace android_webview {

// URL Loader Factory for Android WebView. This is the entry point for handling
// Android WebView callbacks (i.e. error, interception and other callbacks) and
// loading of android specific schemes and overridden responses.
//
// This class contains centralized logic for:
//  - request interception and blocking,
//  - setting load flags and headers,
//  - loading requests depending on the scheme (e.g. different delegates are
//    used for loading android assets/resources as compared to overridden
//    responses).
//  - handling errors (e.g. no input stream, redirect or safebrowsing related
//    errors).
//
// In particular handles the following Android WebView callbacks:
//  - shouldInterceptRequest
//  - onReceivedError
//  - onReceivedHttpError
//  - onReceivedLoginRequest
//
// Threading:
//  Currently the factory and the associated loader assume they live on the IO
//  thread. This is also required by the shouldInterceptRequest callback (which
//  should be called on a non-UI thread). The other callbacks (i.e.
//  onReceivedError, onReceivedHttpError and onReceivedLoginRequest) are posted
//  on the UI thread.
//
class AwProxyingURLLoaderFactory : public network::mojom::URLLoaderFactory {
 public:
  using SecurityOptions =
      embedder_support::AndroidStreamReaderURLLoader::SecurityOptions;
  using InterceptorEntryPtr = AwHeaderInterceptorStore::InterceptorEntryPtr;

  // State shared by all requests started by this proxy.
  // This helps reduce the number of copies of data that is stable for the
  // lifetime of this proxy.
  class ProxySharedState : public base::RefCountedThreadSafe<ProxySharedState> {
   public:
    ProxySharedState(
        std::vector<scoped_refptr<AwOriginMatchedHeader>>
            origin_matched_headers,
        std::vector<InterceptorEntryPtr> profile_header_interceptors,
        std::vector<InterceptorEntryPtr> web_contents_header_interceptors);

    // These vectors are const since they are not meant to be modified after
    // initialization. Making them `const` makes it easier to see that they
    // can be safely read from other threads after being initialized.
    const std::vector<scoped_refptr<AwOriginMatchedHeader>>
        origin_matched_headers;
    const std::vector<InterceptorEntryPtr> profile_header_interceptors;
    const std::vector<InterceptorEntryPtr> web_contents_header_interceptors;

   private:
    friend class base::RefCountedThreadSafe<ProxySharedState>;
    ~ProxySharedState();
  };

  // Create a factory that will create specialized URLLoaders for Android
  // WebView. If |intercept_only| parameter is true the loader created by
  // this factory will only execute the intercept callback
  // (shouldInterceptRequest), it will not propagate the request to the
  // target factory. If |block_content_urls| is true, content:// requests fail
  // with net::ERR_ACCESS_DENIED.
  AwProxyingURLLoaderFactory(
      std::optional<mojo::PendingRemote<network::mojom::CookieManager>>
          cookie_manager,
      AwCookieAccessPolicy* cookie_access_policy,
      std::optional<const net::IsolationInfo> isolation_info,
      std::optional<WebContentsKey> key,
      content::FrameTreeNodeId frame_tree_node_id,
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> loader_receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory>
          target_factory_remote,
      bool intercept_only,
      bool is_for_profile_initiated_prefetch,
      std::optional<SecurityOptions> security_options,
      bool is_for_network_service,
      bool block_content_urls,
      std::vector<scoped_refptr<AwOriginMatchedHeader>> origin_matched_headers,
      std::vector<InterceptorEntryPtr> profile_header_interceptors,
      std::vector<InterceptorEntryPtr> web_contents_header_interceptors,
      scoped_refptr<AwBrowserContextIoThreadHandle> browser_context_handle,
      std::optional<int64_t> navigation_id,
      scoped_refptr<AwContentsIoThreadClient::PendingPopupState>
          pending_popup_state);

  AwProxyingURLLoaderFactory(const AwProxyingURLLoaderFactory&) = delete;
  AwProxyingURLLoaderFactory& operator=(const AwProxyingURLLoaderFactory&) =
      delete;

  ~AwProxyingURLLoaderFactory() override;

  // Set the X-Requested-With header if it is not already present in the regular
  // headers.
  static void SetRequestedWithHeader(
      const network::ResourceRequest& request,
      net::HttpRequestHeaders& cors_exempt_headers);

  // Returns true if shouldInterceptRequest should be skipped for `request`
  // because it is a profile-initiated prefetch. The decision is based on the
  // type of factory the request was issued through, since the absence of a
  // WebContents association is not sufficient to identify such requests
  // (factories for service worker and shared worker subresources also have
  // none).
  static bool ShouldSkipInterceptForPrefetch(
      const network::ResourceRequest& request,
      bool is_for_profile_initiated_prefetch);

  // static
  static void CreateProxy(
      mojo::PendingRemote<network::mojom::CookieManager> cookie_manager,
      AwCookieAccessPolicy* cookie_access_policy,
      std::optional<const net::IsolationInfo> isolation_info,
      std::optional<WebContentsKey> web_contents_key,
      content::FrameTreeNodeId frame_tree_node_id,
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> loader,
      mojo::PendingRemote<network::mojom::URLLoaderFactory>
          target_factory_remote,
      bool is_for_profile_initiated_prefetch,
      std::optional<SecurityOptions> security_options,
      bool is_for_network_service,
      bool block_content_urls,
      std::vector<scoped_refptr<AwOriginMatchedHeader>> origin_matched_headers,
      std::vector<InterceptorEntryPtr> profile_header_interceptors,
      std::vector<InterceptorEntryPtr> web_contents_header_interceptors,
      scoped_refptr<AwBrowserContextIoThreadHandle> browser_context_handle,
      std::optional<int64_t> navigation_id,
      scoped_refptr<AwContentsIoThreadClient::PendingPopupState>
          pending_popup_state);

  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override;
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override;

  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory>
                 loader_receiver) override;

 private:
  struct DeferredRequest;

  scoped_refptr<ProxySharedState> proxy_shared_state_;

  void OnTargetFactoryError();
  void OnProxyBindingError();
  void OnDeferredClientDisconnected();
  void OnPendingPopupResolved();
  void GetCookieHeader(bool is_3pc_allowed,
                       const network::ResourceRequest& request,
                       base::OnceCallback<void(std::string)> callback);

  void SetCookieHeader(const network::ResourceRequest& request,
                       std::string_view value,
                       const std::optional<base::Time>& server_time);

  net::IsolationInfo GetIsolationInfo(const network::ResourceRequest& request);

  mojo::Remote<network::mojom::CookieManager> cookie_manager_;
  raw_ptr<AwCookieAccessPolicy> cookie_access_policy_;
  std::optional<const net::IsolationInfo> isolation_info_;
  const std::optional<WebContentsKey> web_contents_key_;
  const content::FrameTreeNodeId frame_tree_node_id_;
  mojo::ReceiverSet<network::mojom::URLLoaderFactory> proxy_receivers_;
  mojo::Remote<network::mojom::URLLoaderFactory> target_factory_;

  // When true the loader resulting from this factory will only execute
  // intercept callback (shouldInterceptRequest). If that returns without
  // a response, the loader will abort loading.
  bool intercept_only_;

  // True only when this factory was created for a profile-initiated prefetch
  // (i.e. a `URLLoaderFactoryType::kPrefetch` factory not bound to a frame).
  const bool is_for_profile_initiated_prefetch_;

  std::optional<SecurityOptions> security_options_;

  // Whether this factory was created for the network service. See
  // ContentBrowserClient::WillCreateURLLoaderFactory(). Factories that are not,
  // such as the file:// subresource factory, have no CORS layer around this
  // proxy, so |security_options_| is also applied to file:// responses provided
  // by shouldInterceptRequest.
  const bool is_for_network_service_;

  // True if the renderer may not load content:// URLs. Such requests fail with
  // net::ERR_ACCESS_DENIED.
  const bool block_content_urls_;

  scoped_refptr<AwBrowserContextIoThreadHandle> browser_context_handle_;

  std::optional<int64_t> navigation_id_;

  // We record UMA when a non-local (so not file:// or content://) URL loads a
  // local resource. We only want to record once per destination type for a
  // given load. These sets track which ones have already been recorded.
  network::RequestDestinationSet recorded_file_access_destinations_;
  network::RequestDestinationSet recorded_content_access_destinations_;

  // Non-null when this factory was created for a pending popup `WebContents`.
  // Requests are deferred while `pending_popup_subscription_` is active, then
  // replayed once resolved; reset once an associated `AwContentsIoThreadClient`
  // is observed. If the popup is destroyed unattached, remains non-null so any
  // subsequent orphaned requests also abort with `net::ERR_ABORTED`.
  scoped_refptr<AwContentsIoThreadClient::PendingPopupState>
      pending_popup_state_;

  // Active subscription to `pending_popup_state_` while the popup is still
  // pending. Declared after `pending_popup_state_` so it unsubscribes before
  // dropping the reference to `pending_popup_state_`.
  base::CallbackListSubscription pending_popup_subscription_;

  // Requests held while the popup `WebContents` waits for `Associate()`.
  // Declared after `pending_popup_state_` so `~DeferredRequest()` releases
  // slots while `pending_popup_state_` is alive.
  std::vector<std::unique_ptr<DeferredRequest>> deferred_requests_;

  base::WeakPtrFactory<AwProxyingURLLoaderFactory> weak_factory_{this};
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_NETWORK_SERVICE_AW_PROXYING_URL_LOADER_FACTORY_H_
