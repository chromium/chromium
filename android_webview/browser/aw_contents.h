// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_CONTENTS_H_
#define ANDROID_WEBVIEW_BROWSER_AW_CONTENTS_H_

#include <list>
#include <memory>
#include <string>
#include <utility>

#include "android_webview/browser/aw_browser_permission_request_delegate.h"
#include "android_webview/browser/aw_navigation_client.h"
#include "android_webview/browser/aw_render_process_gone_delegate.h"
#include "android_webview/browser/find_helper.h"
#include "android_webview/browser/gfx/browser_view_renderer.h"
#include "android_webview/browser/gfx/browser_view_renderer_client.h"
#include "android_webview/browser/http_headers/aw_header_interceptor_store.h"
#include "android_webview/browser/icon_helper.h"
#include "android_webview/browser/metrics/visibility_metrics_logger.h"
#include "android_webview/browser/permission/permission_callback.h"
#include "android_webview/browser/permission/permission_request_handler_client.h"
#include "android_webview/browser/renderer_host/aw_render_view_host_ext.h"
#include "android_webview/browser/safe_browsing/aw_safe_browsing_allowlist_manager.h"
#include "android_webview/browser/safe_browsing/aw_safe_browsing_ui_manager.h"
#include "android_webview/browser/signin/aw_google_accounts_delegate.h"
#include "android_webview/browser_jni_headers/PersistentJavascriptInfo_shared_jni.h"
#include "android_webview/browser_jni_headers/WebMessageListenerInfo_shared_jni.h"
#include "base/containers/circular_deque.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "components/content_relationship_verification/digital_asset_links_handler.h"
#include "components/js_injection/browser/js_communication_host.h"
#include "components/js_injection/common/enum.mojom-forward.h"
#include "content/public/android/content_public_browser_jni/MessagePayload_shared_jni.h"
#include "content/public/android/content_public_browser_jni/MessagePort_shared_jni.h"
#include "content/public/browser/prerender_handle.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/child_process_id.h"
#include "third_party/jni_zero/jni_zero.h"

class GURL;
class SkBitmap;

namespace content {
class WebContents;
}  // namespace content

namespace payments {
class WebPaymentsObserver;
}  // namespace payments

namespace signin {
struct ManageAccountsParams;
}

namespace android_webview {

class AwContentsClientBridge;
class AwPdfExporter;
class AwPicture;
class AwWebDownload;
class AwWebContentsDelegate;
class PermissionRequestHandler;

// Native side of java-class of same name.
//
// Object lifetime:
// For most purposes the java and native objects can be considered to have
// 1:1 lifetime and relationship. The exception is the java instance that
// hosts a popup will be rebound to a second native instance (carrying the
// popup content) and discard the 'default' native instance it made on
// construction. A native instance is only bound to at most one Java peer over
// its entire lifetime - see Init() and SetPendingWebContentsForPopup() for the
// construction points, and SetJavaPeers() where these paths join.
//
// Lifetime: WebView
class AwContents : public FindHelper::Listener,
                   public IconHelper::Listener,
                   public AwRenderViewHostExtClient,
                   public BrowserViewRendererClient,
                   public PermissionRequestHandlerClient,
                   public AwBrowserPermissionRequestDelegate,
                   public AwRenderProcessGoneDelegate,
                   public content::WebContentsObserver,
                   public AwSafeBrowsingUIManager::UIManagerClient,
                   public VisibilityMetricsLogger::Client,
                   public AwSafeBrowsingAllowlistSetObserver,
                   public AwGoogleAccountsDelegate {
 public:
  // Returns the AwContents instance associated with |web_contents|, or NULL.
  static AwContents* FromWebContents(content::WebContents* web_contents);

  static std::string GetLocale();

  static std::string GetLocaleList();

  explicit AwContents(std::unique_ptr<content::WebContents> web_contents);

  AwContents(const AwContents&) = delete;
  AwContents& operator=(const AwContents&) = delete;

  ~AwContents() override;

  AwRenderViewHostExt* render_view_host_ext() {
    return render_view_host_ext_.get();
  }

  AwGoogleAccountsDelegate* maybe_google_accounts_delegate() {
    return google_account_mirroring_enabled_ ? this : nullptr;
  }
  void SetGoogleAccountMirroringEnabled(bool enabled,
                                        const std::string& gaia_id);

  // AwGoogleAccountsDelegate:
  void OnGoogleAccountsRequest(const signin::ManageAccountsParams& params,
                               bool is_outermost_main_frame,
                               bool is_navigation_request) override;
  std::string GetGaiaId() override;

  // |handler| is an instance of
  // org.chromium.android_webview.AwHttpAuthHandler.
  bool OnReceivedHttpAuthRequest(jni_zero::JavaRef<jobject> handler,
                                 const std::string& host,
                                 const std::string& realm);

  void SetOffscreenPreRaster(bool enabled);
  // Sets whether scrolling uses async BeginFrames; see BrowserViewRenderer.
  void SetAsyncScrollingEnabled(bool enabled);

  // Methods called from Java.
  void SetJavaPeers(JNIEnv* env,
                    jni_zero::JavaRef<jobject> aw_contents,
                    jni_zero::JavaRef<jobject> web_contents_delegate,
                    jni_zero::JavaRef<jobject> contents_client_bridge,
                    jni_zero::JavaRef<jobject> io_thread_client,
                    jni_zero::JavaRef<jobject> intercept_navigation_delegate,
                    jni_zero::JavaRef<jobject> navigation_client);
  // Moves the registered header interceptors from this native AwContents to
  // `new_aw_contents` when the Java AwContents is adopting a new native
  // instance (e.g., for popup windows or profile changes).
  // Note: `new_aw_contents` has not yet been bound to Java peers via
  // SetJavaPeers(), so this method must only touch self-contained native state.
  void MoveHeaderInterceptorsToNewAwContents(JNIEnv* env,
                                             AwContents* new_aw_contents);
  void InitializeAndroidAutofill(JNIEnv* env);
  void InitSensitiveContentClient(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<jobject> GetWebContents(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<jobject> GetBrowserContext(JNIEnv* env);
  void SetCompositorFrameConsumer(JNIEnv* env,
                                  int64_t compositor_frame_consumer);
  jni_zero::ScopedJavaLocalRef<jobject> GetRenderProcess(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<jobject> GetJavaObject();
  bool GetShouldDownloadFaviconsOnNavigation(JNIEnv* env);
  void DocumentHasImages(JNIEnv* env, jni_zero::JavaRef<jobject> message);
  // Delivers a SharedArrayBuffer message from the embedding application to the
  // main frame's document. This exists separately from
  // WebContents::PostMessageToMainFrame() because the shared memory region
  // backing the buffer cannot travel in a blink::TransferableMessage, so it
  // needs WebView's own frame interface. An empty `target_origin` is a
  // wildcard.
  void PostSharedArrayBufferMessageToMainFrame(
      JNIEnv* env,
      jni_zero::JavaRef<JMessagePayload> payload_obj,
      const std::u16string& target_origin,
      jni_zero::JavaRef<JArray<JMessagePort>> ports);
  void GenerateMHTML(JNIEnv* env,
                     const std::string& path,
                     jni_zero::JavaRef<jobject> callback);
  void CreatePdfExporter(JNIEnv* env, jni_zero::JavaRef<jobject> pdfExporter);
  void AddVisitedLinks(const std::vector<std::string>& visited_links);
  jni_zero::ScopedJavaLocalRef<jbyteArray> GetCertificate(JNIEnv* env);
  void UpdateLastHitTestData(JNIEnv* env);
  void OnSizeChanged(JNIEnv* env, int w, int h, int ow, int oh);
  void OnTopControlsLayoutChanged(JNIEnv* env);
  void SetTopControlsVisibleHeight(JNIEnv* env, int visible_height);
  void SetViewVisibility(JNIEnv* env, bool visible);
  void SetWindowVisibility(JNIEnv* env, bool visible);
  void SetIsPaused(JNIEnv* env, bool paused);
  void OnAttachedToWindow(JNIEnv* env, int w, int h);
  void OnDetachedFromWindow(JNIEnv* env);
  bool IsVisible(JNIEnv* env);
  bool IsDisplayingInterstitialForTesting(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<jbyteArray>
  GetOpaqueState(JNIEnv* env, int32_t max_size, bool include_forward_state);
  bool RestoreFromOpaqueState(JNIEnv* env, jni_zero::JavaRef<jbyteArray> state);
  void FocusFirstNode(JNIEnv* env);
  void SetBackgroundColor(JNIEnv* env, int32_t color);
  void ZoomBy(JNIEnv* env, float delta);
  void OnComputeScroll(JNIEnv* env, int64_t animation_time_millis);
  bool OnDraw(JNIEnv* env,
              jni_zero::JavaRef<jobject> canvas,
              bool is_hardware_accelerated,
              int32_t scroll_x,
              int32_t scroll_y,
              int32_t visible_left,
              int32_t visible_top,
              int32_t visible_right,
              int32_t visible_bottom,
              bool force_auxiliary_bitmap_rendering);
  float GetVelocityInPixelsPerSecond(JNIEnv* env);
  bool NeedToDrawBackgroundColor(JNIEnv* env);
  jni_zero::JniUniquePtr<AwPicture> CapturePicture(int width, int height);
  void EnableOnNewPicture(JNIEnv* env, bool enabled);
  void InsertVisualStateCallback(JNIEnv* env,
                                 int64_t request_id,
                                 jni_zero::JavaRef<jobject> callback);
  void ClearView(JNIEnv* env);
  void SetExtraHeadersForUrl(const std::string& url,
                             const std::string& extra_headers);

  void InvokeGeolocationCallback(bool value, const std::string& origin);

  int32_t GetEffectivePriority(JNIEnv* env);

  js_injection::JsCommunicationHost* GetJsCommunicationHost();

  int32_t AddPersistentJavaScript(
      JNIEnv* env,
      const std::u16string& script,
      js_injection::mojom::DocumentInjectionTime event_type,
      const std::vector<std::string>& allowed_origin_rules,
      int32_t world_identifier);

  void RemovePersistentJavaScript(JNIEnv* env, int32_t script_id);

  std::u16string AddWebMessageListener(
      jni_zero::JavaRef<jobject> listener,
      const std::u16string& js_object_name,
      const std::vector<std::string>& allowed_origin_rules,
      int32_t world_id);

  void RemoveWebMessageListener(JNIEnv* env,
                                const std::u16string& js_object_name,
                                int32_t world_id);

  std::vector<jni_zero::ScopedJavaLocalRef<JWebMessageListenerInfo>>
  GetWebMessageListenerInfos(JNIEnv* env);

  std::vector<jni_zero::ScopedJavaLocalRef<JPersistentJavascriptInfo>>
  GetPersistentJavascripts(JNIEnv* env);

  void FlushBackForwardCache(JNIEnv* env, int32_t reason);

  // Returns a non-negative non-zero integer when prerendering successfully
  // started. The returned integer can be passed to CancelPrerendering().
  // Returns -1 when prerendering failed to start.
  int64_t StartPrerendering(JNIEnv* env,
                            const std::string& prerendering_url,
                            jni_zero::JavaRef<jobject> j_prefetch_params,
                            base::OnceClosure&& activation_callback,
                            base::OnceClosure&& error_callback);

  // `prerender_id` should be a returned value of StartPrerendering(). If a
  // corresponding prerendering has already been canceled or activated, this
  // does nothing.
  void CancelPrerendering(JNIEnv* env, int64_t prerender_id);

  // Cancel all prerendering running on this contents regardless of how they are
  // triggered (StartPrerendering() or speculation rules).
  void CancelAllPrerendering(JNIEnv* env);

  bool GetViewTreeForceDarkState() { return view_tree_force_dark_state_; }

  // PermissionRequestHandlerClient implementation.
  base::WeakPtr<AwPermissionRequest> OnPermissionRequest(
      std::unique_ptr<AwPermissionRequestDelegate> permission_request) override;
  void OnPermissionRequestCanceled(AwPermissionRequest* request) override;

  PermissionRequestHandler* GetPermissionRequestHandler() {
    return permission_request_handler_.get();
  }

  void PreauthorizePermission(const std::string& origin, int64_t resources);

  // AwBrowserPermissionRequestDelegate implementation.
  void RequestProtectedMediaIdentifierPermission(
      const GURL& origin,
      PermissionCallback callback) override;
  void CancelProtectedMediaIdentifierPermissionRequests(
      const GURL& origin) override;
  void RequestGeolocationPermission(const GURL& origin,
                                    PermissionCallback callback) override;
  void CancelGeolocationPermissionRequests(const GURL& origin) override;
  void RequestMIDISysexPermission(const GURL& origin,
                                  PermissionCallback callback) override;
  void CancelMIDISysexPermissionRequests(const GURL& origin) override;

  AwHeaderInterceptorStore& GetHeaderInterceptorStore() {
    return header_interceptor_store_;
  }
  jni_zero::JniRawPtr<AwHeaderInterceptorStore>
  GetHeaderInterceptorStoreFromJava(JNIEnv* env);

  // Find-in-page API and related methods.
  void FindAllAsync(const std::u16string& search_string);
  void FindNext(JNIEnv* env, bool forward);
  void ClearMatches(JNIEnv* env);
  FindHelper* GetFindHelper();

  // Per WebView Javascript Policy
  bool IsJavaScriptAllowed();

  // FindHelper::Listener implementation.
  void OnFindResultReceived(int active_ordinal,
                            int match_count,
                            bool finished) override;
  // IconHelper::Listener implementation.
  bool ShouldDownloadFavicon() override;
  void OnReceivedIcon(const GURL& icon_url, const SkBitmap& bitmap) override;
  void OnReceivedTouchIconUrl(const std::string& url,
                              const bool precomposed) override;

  // AwRenderViewHostExtClient implementation.
  void OnWebLayoutPageScaleFactorChanged(float page_scale_factor) override;
  void OnWebLayoutContentsSizeChanged(const gfx::Size& contents_size) override;

  // BrowserViewRendererClient implementation.
  void PostInvalidate(bool inside_vsync) override;
  void OnNewPicture() override;
  gfx::Point GetLocationOnScreen() override;
  void OnViewTreeForceDarkStateChanged(
      bool view_tree_force_dark_state) override;
  void SetPreferredFrameInterval(
      base::TimeDelta preferred_frame_interval) override;

  // |new_value| is in physical pixel scale.
  void ScrollContainerViewTo(const gfx::Point& new_value) override;

  void UpdateScrollState(const gfx::Point& max_scroll_offset,
                         const gfx::SizeF& contents_size_dip,
                         float page_scale_factor,
                         float min_page_scale_factor,
                         float max_page_scale_factor) override;
  void DidOverscroll(const gfx::Vector2d& overscroll_delta,
                     const gfx::Vector2dF& overscroll_velocity,
                     bool inside_vsync) override;
  ui::TouchHandleDrawable* CreateDrawable() override;

  void ClearCache(JNIEnv* env, bool include_disk_files);
  // See //android_webview/docs/how-does-on-create-window-work.md for more
  // details.
  bool HasPendingWebContentsForPopup() const;
  void SetPendingWebContentsForPopup(
      std::unique_ptr<content::WebContents> pending);
  jni_zero::JniUniquePtr<AwContents> ReleasePopupAwContents(JNIEnv* env);

  void ScrollTo(JNIEnv* env, int32_t x, int32_t y);
  void RestoreScrollAfterTransition(JNIEnv* env, int32_t x, int32_t y);
  void SmoothScroll(JNIEnv* env,
                    int32_t target_x,
                    int32_t target_y,
                    int64_t duration_ms);
  void SetDipScale(JNIEnv* env, float dip_scale);
  std::string GetScheme();
  void OnInputEvent(JNIEnv* env);

  void SetJsOnlineProperty(JNIEnv* env, bool network_up);

  // Downloads. See AwContents#setDownloadHandler.
  // Asks the Java peer whether a download handler is set.
  bool HasDownloadHandler();
  // Hands `download` to the Java peer, which takes ownership of it and passes
  // it to the download handler, or cancels it if no handler is set. If the
  // Java peer is gone, `download` is destroyed, which cancels the download.
  void OnDownloadRequested(std::unique_ptr<AwWebDownload> download,
                           const GURL& url,
                           const std::string& mime_type,
                           int64_t content_length,
                           const std::string& suggested_filename,
                           bool is_explicit_download,
                           bool is_for_main_frame,
                           bool has_gesture);

  void TrimMemory(JNIEnv* env, int32_t level, bool visible);

  void GrantLocalSchemeAccessToChildProcess(JNIEnv* env);

  void ResumeLoadingCreatedPopupWebContents(JNIEnv* env);

  void RendererUnresponsive(content::RenderProcessHost* render_process_host);
  void RendererResponsive(content::RenderProcessHost* render_process_host);

  // content::WebContentsObserver overrides
  void PrimaryPageChanged(content::Page& page) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void ReadyToCommitNavigation(
      content::NavigationHandle* navigation_handle) override;
  void RenderViewReady() override;

  // AwSafeBrowsingUIManager::UIManagerClient implementation
  bool CanShowInterstitial() override;
  int GetErrorUiType() override;

  // VisibilityMetricsLogger::Client implementation
  VisibilityMetricsLogger::VisibilityInfo GetVisibilityInfo() override;

  // AwRenderProcessGoneDelegate overrides
  RenderProcessGoneResult OnRenderProcessGone(int child_process_id,
                                              bool crashed) override;

  // AwSafeBrowsingAllowlistSetObserver overrides
  void OnSafeBrowsingAllowListSet() override;

  AwNavigationClient* GetNavigationClient() { return navigation_client_.get(); }

 private:
  // Geolocation API support
  void ShowGeolocationPrompt(const GURL& origin, PermissionCallback);
  void HideGeolocationPrompt(const GURL& origin);

  void SetDipScaleInternal(float dip_scale);

  void UpdateAwRenderProcessAssociation();

  // The height that the page is laid out for in a view of `view_height`.
  int GetLayoutHeight(int view_height) const;

  jni_zero::ScopedJavaGlobalWeakRef java_ref_;
  BrowserViewRenderer browser_view_renderer_;  // Must outlive |web_contents_|.
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<AwWebContentsDelegate> web_contents_delegate_;
  std::unique_ptr<AwContentsClientBridge> contents_client_bridge_;
  std::unique_ptr<AwNavigationClient> navigation_client_;
  std::unique_ptr<AwRenderViewHostExt> render_view_host_ext_;
  std::unique_ptr<IconHelper> icon_helper_;
  // See //android_webview/docs/how-does-on-create-window-work.md for more
  // details for |pending_contents_|.
  std::unique_ptr<AwContents> pending_contents_;
  std::unique_ptr<AwPdfExporter> pdf_exporter_;
  std::unique_ptr<PermissionRequestHandler> permission_request_handler_;
  std::unique_ptr<payments::WebPaymentsObserver> web_payments_observer_;
  std::unique_ptr<js_injection::JsCommunicationHost> js_communication_host_;
  AwHeaderInterceptorStore header_interceptor_store_;
  bool google_account_mirroring_enabled_ = false;
  std::string gaia_id_;

  struct PrerenderInfo : public content::PrerenderHandle::Observer {
    PrerenderInfo(std::unique_ptr<content::PrerenderHandle> prerender_handle,
                  base::OnceClosure activation_callback,
                  base::OnceClosure error_callback);
    ~PrerenderInfo() override;

    void OnLifecycleStateChanged(
        content::PrerenderLifecycleStatus status) override;

    std::unique_ptr<content::PrerenderHandle> handle;
    std::vector<base::OnceClosure> activation_callbacks;
    std::vector<base::OnceClosure> error_callbacks;
  };
  base::circular_deque<std::unique_ptr<PrerenderInfo>> prerender_infos_;

  bool view_tree_force_dark_state_ = false;
  std::string scheme_;

  // GURL is supplied by the content layer as requesting frame.
  // Callback is supplied by the content layer, and is invoked with the result
  // from the permission prompt.
  typedef std::pair<const GURL, PermissionCallback> OriginCallback;
  // The first element in the list is always the currently pending request.
  std::list<OriginCallback> pending_geolocation_prompts_;

  base::TimeDelta preferred_frame_interval_;

  content::ChildProcessId associated_rph_id_;

  base::WeakPtrFactory<AwContents> weak_ptr_factory_{this};
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_CONTENTS_H_
