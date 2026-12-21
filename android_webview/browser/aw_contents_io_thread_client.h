// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_CONTENTS_IO_THREAD_CLIENT_H_
#define ANDROID_WEBVIEW_BROWSER_AW_CONTENTS_IO_THREAD_CLIENT_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "android_webview/browser/aw_settings.h"
#include "android_webview/browser/http_headers/aw_header_interceptor_store.h"
#include "android_webview/browser_jni_headers/AwContentsIoThreadClient_shared_jni.h"
#include "base/callback_list.h"
#include "base/compiler_specific.h"
#include "base/functional/callback_forward.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/unguessable_token.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/global_routing_id.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

namespace embedder_support {
class InputStream;
}

namespace android_webview {

class AwWebResourceInterceptResponse;
struct AwWebResourceRequest;

// TODO(crbug.com/373474043): Consider upstreaming this implementation to
// safe_browsing::WebContentsKey .
using WebContentsKey = base::UnguessableToken;
WebContentsKey GetWebContentsKey(content::WebContents& web_contents);

// This class provides a means of calling Java methods on an instance that has
// a 1:1 relationship with a WebContents instance directly from the IO thread.
//
// Specifically this is used to associate URLRequests with the WebContents that
// the URLRequest is made for.
//
// The native class is intended to be a short-lived handle that pins the
// Java-side instance. It is preferable to use the static getter methods to
// obtain a new instance of the class rather than holding on to one for
// prolonged periods of time (see note for more details).
//
// Note: The native AwContentsIoThreadClient instance has a Global ref to
// the Java object. By keeping the native AwContentsIoThreadClient
// instance alive you're also prolonging the lifetime of the Java instance, so
// don't keep a AwContentsIoThreadClient if you don't need to.
class AwContentsIoThreadClient {
 public:
  // Corresponds to WebSettings cache mode constants.
  enum CacheMode {
    LOAD_DEFAULT = -1,
    LOAD_NORMAL = 0,
    LOAD_CACHE_ELSE_NETWORK = 1,
    LOAD_NO_CACHE = 2,
    LOAD_CACHE_ONLY = 3,
  };

  // Shared state for a pending popup `WebContents` whose framed requests are
  // deferred on the IO thread until `Associate()` or `WebContents`
  // destruction. Constructed on the UI thread; all methods are called on the
  // IO thread only.
  class PendingPopupState
      : public base::RefCountedThreadSafe<PendingPopupState> {
   public:
    // Maximum number of requests held across all factories for a single pending
    // popup `WebContents` while waiting for it to attach. Requests arriving
    // beyond this cap fail immediately with `net::ERR_INSUFFICIENT_RESOURCES`.
    static constexpr size_t kMaxDeferredRequests = 16;

    PendingPopupState();

    PendingPopupState(const PendingPopupState&) = delete;
    PendingPopupState& operator=(const PendingPopupState&) = delete;

    // Registers `callback` to be invoked on the IO thread when
    // `ResolveOnIoThread()` runs.
    [[nodiscard]] base::CallbackListSubscription AddCallback(
        base::OnceClosure callback);

    // Notifies all active subscribers in FIFO order.
    void ResolveOnIoThread();

    // Returns true if fewer than `kMaxDeferredRequests` are currently deferred
    // for this pending popup.
    bool CanDeferRequest() const;

    // Reserves one deferred-request slot against `kMaxDeferredRequests`.
    // Callers must check `CanDeferRequest()` first.
    void ReserveDeferredRequest();

    // Releases a slot previously reserved via `ReserveDeferredRequest()`.
    void ReleaseDeferredRequest();

   private:
    friend class base::RefCountedThreadSafe<PendingPopupState>;
    ~PendingPopupState();

    size_t deferred_request_count_ = 0;
    base::OnceClosureList callbacks_;
  };

  // Associates the |jclient| instance (which must implement the
  // AwContentsIoThreadClient Java interface) with the |web_contents|.
  // This should be called at most once per |web_contents|.
  static void Associate(content::WebContents* web_contents,
                        jni_zero::JavaRef<JAwContentsIoThreadClient> jclient);

  // Marks a newly created popup `web_contents` as pending on the UI thread so
  // framed URL loader factories created for it defer requests until
  // `Associate()` or `web_contents` destruction. No-op if already marked
  // pending.
  static void MarkPendingPopup(content::WebContents& web_contents);

  // Returns the `PendingPopupState` for `web_contents` on the UI thread if it
  // is a pending popup that has not yet been associated, or nullptr otherwise
  // (including if `web_contents` is nullptr).
  static scoped_refptr<PendingPopupState> GetPendingPopupState(
      content::WebContents* web_contents);

  // |jclient| must hold a non-null Java object.
  explicit AwContentsIoThreadClient(
      jni_zero::JavaRef<JAwContentsIoThreadClient> jclient);

  AwContentsIoThreadClient(const AwContentsIoThreadClient&) = delete;
  AwContentsIoThreadClient& operator=(const AwContentsIoThreadClient&) = delete;

  ~AwContentsIoThreadClient();

  // Implementation of AwContentsIoThreadClient.

  // Retrieve CacheMode setting value of this AwContents.
  // This method is called on the IO thread only.
  CacheMode GetCacheMode() const;

  // This will attempt to fetch the AwContentsIoThreadClient for the given
  // blink::LocalFrameToken.
  // This method can be called from any thread.
  // A null std::unique_ptr is a valid return value.
  static std::unique_ptr<AwContentsIoThreadClient> FromToken(
      const content::GlobalRenderFrameHostToken& global_frame_token);

  // This map is useful when browser side navigations are enabled as
  // render_frame_ids will not be valid anymore for some of the navigations.
  static std::unique_ptr<AwContentsIoThreadClient> FromID(
      content::FrameTreeNodeId frame_tree_node_id);

  // This will attempt to fetch the AwContentsIoThreadClient for the given key.
  // This method can be called from any thread.
  // A null std::unique_ptr is a valid return value.
  static std::unique_ptr<AwContentsIoThreadClient> FromKey(WebContentsKey key);

  // Called on the IO thread when a subframe is created.
  static void SubFrameCreated(int child_id,
                              const blink::LocalFrameToken& parent_frame_token,
                              const blink::LocalFrameToken& child_frame_token);

  // This method is called on the IO thread only.
  struct InterceptResponseData {
    InterceptResponseData();
    ~InterceptResponseData();

    // Move only.
    InterceptResponseData(InterceptResponseData&& other);
    InterceptResponseData& operator=(InterceptResponseData&& other);

    std::unique_ptr<AwWebResourceInterceptResponse> response;
    std::unique_ptr<embedder_support::InputStream> input_stream;
  };
  using ShouldInterceptRequestResponseCallback =
      base::OnceCallback<void(InterceptResponseData)>;
  void ShouldInterceptRequestAsync(
      AwWebResourceRequest request,
      ShouldInterceptRequestResponseCallback callback);

  using InterceptHeadersResponseCallback = base::OnceCallback<void(
      base::expected<network::HttpRequestHeadersUpdateParams, std::string>)>;
  void InterceptHeadersAsync(
      std::vector<scoped_refptr<AwHeaderInterceptorStore::InterceptorEntry>>
          eligible_interceptors,
      AwWebResourceRequest request,
      network::HttpRequestHeadersUpdateParams previous_header_updates,
      InterceptHeadersResponseCallback callback);

  // Retrieve the AllowContentAccess setting value of this AwContents.
  // This method is called on the IO thread only.
  bool ShouldBlockContentUrls() const;

  // Retrieve the AllowFileAccess setting value of this AwContents.
  // This method is called on the IO thread only.
  bool ShouldBlockFileUrls() const;

  // Retrieves if special android file urls (android_{asset/res}) should be
  // allowed.
  bool ShouldBlockSpecialFileUrls() const;

  // Retrieve the BlockNetworkLoads setting value of this AwContents.
  // This method is called on the IO thread only.
  bool ShouldBlockNetworkLoads() const;

  // Retrieve the AcceptCookies setting value of this AwContents.
  bool ShouldAcceptCookies() const;

  // Retrieve the AcceptThirdPartyCookies setting value of this AwContents.
  bool ShouldAcceptThirdPartyCookies() const;

  // Retrieve the SafeBrowsingEnabled setting value of this AwContents.
  bool GetSafeBrowsingEnabled() const;

  // Enables getting and setting cookies as part of shouldInterceptRequest.
  bool ShouldIncludeCookiesOnIntercept() const;

 private:
  jni_zero::ScopedJavaGlobalRef<JAwContentsIoThreadClient> java_object_;
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_CONTENTS_IO_THREAD_CLIENT_H_
