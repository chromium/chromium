// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_contents.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "android_webview/browser/aw_browser_context.h"
#include "android_webview/browser/aw_browser_main_parts.h"
#include "android_webview/browser/aw_browser_permission_request_delegate.h"
#include "android_webview/browser/aw_contents_client_bridge.h"
#include "android_webview/browser/aw_contents_io_thread_client.h"
#include "android_webview/browser/aw_navigation_ui_data.h"
#include "android_webview/browser/aw_pdf_exporter.h"
#include "android_webview/browser/aw_render_process.h"
#include "android_webview/browser/aw_render_process_keep_alive.h"
#include "android_webview/browser/aw_renderer_priority.h"
#include "android_webview/browser/aw_settings.h"
#include "android_webview/browser/aw_web_contents_delegate.h"
#include "android_webview/browser/aw_web_download.h"
#include "android_webview/browser/content_restriction/aw_content_restriction_manager_client.h"
#include "android_webview/browser/gfx/aw_picture.h"
#include "android_webview/browser/gfx/browser_view_renderer.h"
#include "android_webview/browser/gfx/child_frame.h"
#include "android_webview/browser/gfx/gpu_service_webview.h"
#include "android_webview/browser/gfx/java_browser_view_renderer_helper.h"
#include "android_webview/browser/gfx/render_thread_manager.h"
#include "android_webview/browser/gfx/scoped_app_gl_state_restore.h"
#include "android_webview/browser/js_java_interaction/aw_web_message_host_factory.h"
#include "android_webview/browser/lifecycle/aw_contents_lifecycle_notifier.h"
#include "android_webview/browser/metrics/aw_metrics_service_client.h"
#include "android_webview/browser/page_load_metrics/aw_navigation_initiator.h"
#include "android_webview/browser/page_load_metrics/page_load_metrics_initialize.h"
#include "android_webview/browser/permission/aw_permission_request.h"
#include "android_webview/browser/permission/permission_callback.h"
#include "android_webview/browser/permission/permission_request_handler.h"
#include "android_webview/browser/permission/simple_permission_request.h"
#include "android_webview/browser/popup_touch_handle_drawable.h"
#include "android_webview/browser/prefetch/aw_preloading_utils.h"
#include "android_webview/browser/signin/aw_google_accounts_delegate.h"
#include "android_webview/browser/site_isolation/aw_password_site_isolation_observer.h"
#include "android_webview/browser/state_serializer.h"
#include "android_webview/common/aw_features.h"
#include "android_webview/common/aw_switches.h"
#include "android_webview/common/devtools_instrumentation.h"
#include "android_webview/common/mojom/frame.mojom.h"
#include "base/android/apk_info.h"
#include "base/android/callback_android.h"
#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/memory_coordinator/memory_pressure_source.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/pickle.h"
#include "base/supports_user_data.h"
#include "base/task/thread_pool.h"
#include "base/threading/thread_restrictions.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/typed_macros.h"
#include "components/android_autofill/browser/android_autofill_client.h"
#include "components/android_autofill/browser/android_autofill_manager.h"
#include "components/android_autofill/browser/android_autofill_provider.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/content/browser/content_autofill_driver_factory.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/js_injection/browser/js_communication_host.h"
#include "components/js_injection/common/enum.mojom.h"
#include "components/navigation_interception/intercept_navigation_delegate.h"
#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "components/payments/content/web_payments_observer.h"
#include "components/payments/core/features.h"
#include "components/performance_manager/embedder/performance_manager_registry.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "components/sensitive_content/android/android_sensitive_content_client.h"
#include "components/signin/core/browser/signin_header_helper.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "content/public/browser/android/child_process_importance.h"
#include "content/public/browser/android/message_payload.h"
#include "content/public/browser/android/message_port_helper.h"
#include "content/public/browser/android/synchronous_compositor.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_ui_data.h"
#include "content/public/browser/page.h"
#include "content/public/browser/preload_pipeline_info.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/prerender_handle.h"
#include "content/public/browser/prerender_host_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_iterator.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/mhtml_generation_params.h"
#include "net/base/auth.h"
#include "net/base/net_errors.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/cert/x509_certificate.h"
#include "net/cert/x509_util.h"
#include "third_party/blink/public/common/messaging/message_port_descriptor.h"
#include "third_party/blink/public/common/messaging/string_message_codec.h"
#include "third_party/blink/public/common/navigation/navigation_params.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "third_party/skia/include/core/SkPicture.h"
#include "ui/android/view_android.h"
#include "ui/gfx/android/java_bitmap.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace jni_zero {
template <>
struct ToJniTrait<jstring, base::i18n::LanguageTag> {
  static ScopedJavaLocalRef<jstring> Convert(
      JNIEnv* env,
      const base::i18n::LanguageTag& tag) {
    return ToJniTrait<jstring, std::string_view>::Convert(env,
                                                          tag.tag_string());
  }
};
}  // namespace jni_zero

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwContents_jni.h"
#include "android_webview/browser_jni_headers/AwSiteVisitLogger_jni.h"
#include "android_webview/browser_jni_headers/PersistentJavascriptInfo_jni.h"

struct AwDrawSWFunctionTable;

using base::android::AttachCurrentThread;
using base::android::HasException;
using base::android::JavaIntArrayToIntVector;
using base::android::JavaRef;
using base::android::ScopedJavaGlobalRef;
using base::android::ScopedJavaLocalRef;
using content::BrowserThread;
using content::RenderFrameHost;
using content::WebContents;
using js_injection::JsCommunicationHost;
using navigation_interception::InterceptNavigationDelegate;
using NotRestoredReason = content::BackForwardCache::NotRestoredReason;

namespace android_webview {

class CompositorFrameConsumer;

namespace {

std::string* g_locale() {
  static base::NoDestructor<std::string> locale;
  return locale.get();
}

std::string* g_locale_list() {
  static base::NoDestructor<std::string> locale_list;
  return locale_list.get();
}

const void* const kAwContentsUserDataKey = &kAwContentsUserDataKey;
const void* const kComputedRendererPriorityUserDataKey =
    &kComputedRendererPriorityUserDataKey;

class AwContentsUserData : public base::SupportsUserData::Data {
 public:
  explicit AwContentsUserData(AwContents* ptr) : contents_(ptr) {}

  static AwContents* GetContents(WebContents* web_contents) {
    if (!web_contents) {
      return nullptr;
    }
    AwContentsUserData* data = static_cast<AwContentsUserData*>(
        web_contents->GetUserData(kAwContentsUserDataKey));
    return data ? data->contents_.get() : nullptr;
  }

 private:
  raw_ptr<AwContents> contents_;
};

std::atomic<uint32_t> g_instance_count = 0;

bool IsPrerenderHandleEquivalentTo(
    const std::unique_ptr<content::PrerenderHandle>& handle,
    const GURL& url,
    const std::optional<net::HttpNoVarySearchData>& no_vary_search_hint) {
  // We will only compare the URLs if the no-vary-search hints match for
  // determinism. This is because comparing URLs with different no-vary-search
  // hints will change the outcome of the comparison based on the order the
  // requests happened in.
  //
  // This approach optimizes for determinism over minimizing wasted
  // or redundant prefetches.
  if (no_vary_search_hint != handle->GetNoVarySearchHint()) {
    return false;
  }

  if (no_vary_search_hint) {
    return no_vary_search_hint->AreEquivalent(
        url, handle->GetInitialPrerenderingUrl());
  }

  // If there is no no-vary-search hint, just compare the URLs.
  return url == handle->GetInitialPrerenderingUrl();
}

}  // namespace

class ScopedAllowInitGLBindings {
 public:
  ScopedAllowInitGLBindings() {}

  ~ScopedAllowInitGLBindings() {}

 private:
  base::ScopedAllowBlocking allow_blocking_;
};

// static
AwContents* AwContents::FromWebContents(WebContents* web_contents) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  return AwContentsUserData::GetContents(web_contents);
}

// static
static void JNI_AwContents_UpdateDefaultLocale(const std::string& locale,
                                               const std::string& locale_list) {
  *g_locale() = locale;
  *g_locale_list() = locale_list;
}

// static
std::string AwContents::GetLocale() {
  return *g_locale();
}

// static
std::string AwContents::GetLocaleList() {
  return *g_locale_list();
}

// static
AwBrowserPermissionRequestDelegate* AwBrowserPermissionRequestDelegate::FromID(
    int render_process_id,
    int render_frame_id) {
  AwContents* aw_contents =
      AwContents::FromWebContents(content::WebContents::FromRenderFrameHost(
          content::RenderFrameHost::FromID(render_process_id,
                                           render_frame_id)));
  return aw_contents;
}

// static
AwSafeBrowsingUIManager::UIManagerClient*
AwSafeBrowsingUIManager::UIManagerClient::FromWebContents(
    WebContents* web_contents) {
  return AwContents::FromWebContents(web_contents);
}

// static
AwRenderProcessGoneDelegate* AwRenderProcessGoneDelegate::FromWebContents(
    content::WebContents* web_contents) {
  return AwContents::FromWebContents(web_contents);
}

AwContents::AwContents(std::unique_ptr<WebContents> web_contents)
    : content::WebContentsObserver(web_contents.get()),
      AwSafeBrowsingAllowlistSetObserver(
          AwBrowserProcess::GetInstance()->GetSafeBrowsingAllowlistManager()),
      browser_view_renderer_(this,
                             content::GetUIThreadTaskRunner({}),
                             content::GetIOThreadTaskRunner({})),
      web_contents_(std::move(web_contents)) {
  TRACE_EVENT_BEGIN(
      "android_webview.timeline", "WebView Instance",
      perfetto::NamedTrack::FromPointer("WebView Instance", this));
  g_instance_count.fetch_add(1, std::memory_order_relaxed);
  icon_helper_ = std::make_unique<IconHelper>(web_contents_.get());
  icon_helper_->SetListener(this);
  web_contents_->SetUserData(android_webview::kAwContentsUserDataKey,
                             std::make_unique<AwContentsUserData>(this));
  if (auto* pm_registry =
          performance_manager::PerformanceManagerRegistry::GetInstance()) {
    pm_registry->MaybeCreatePageNodeForWebContents(web_contents_.get());
    pm_registry->SetPageType(web_contents_.get(),
                             performance_manager::PageType::kTab);
  }
  browser_view_renderer_.RegisterWithWebContents(web_contents_.get());

  viz::FrameSinkId frame_sink_id;
  if (web_contents_->GetRenderViewHost()) {
    frame_sink_id =
        web_contents_->GetRenderViewHost()->GetWidget()->GetFrameSinkId();
  }

  browser_view_renderer_.SetActiveFrameSinkId(frame_sink_id);
  render_view_host_ext_ =
      std::make_unique<AwRenderViewHostExt>(this, web_contents_.get());

  InitializePageLoadMetricsForWebContents(web_contents_.get());
  AwMetricsServiceClient::GetInstance()->OnWebContentsCreated(
      web_contents_.get());

  permission_request_handler_ =
      std::make_unique<PermissionRequestHandler>(this, web_contents_.get());

  if (base::FeatureList::IsEnabled(
          payments::features::kThreeDSecureTelemetry)) {
    web_payments_observer_ =
        std::make_unique<payments::WebPaymentsObserver>(web_contents_.get());
  }

  content::SynchronousCompositor::SetClientForWebContents(
      web_contents_.get(), &browser_view_renderer_);
  AwContentsLifecycleNotifier::GetInstance().OnWebViewCreated(this);
  AwBrowserProcess::GetInstance()->visibility_metrics_logger()->AddClient(this);

  UpdateAwRenderProcessAssociation();

  if (base::FeatureList::IsEnabled(
          features::kWebViewInitRendererDuringWebContentsCreation)) {
    if (auto* rph = web_contents_->GetPrimaryMainFrame()->GetProcess()) {
      // Ensure the renderer process initialization starts while creating a
      // WebView instance. This is a performance optimization; the renderer
      // initialization will be triggered anyway by url load. This is a no-op if
      // the renderer is already initialized.
      rph->Init();
    }
  }
}

void AwContents::UpdateAwRenderProcessAssociation() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // Get the current RPH ID.
  content::RenderProcessHost* rph =
      web_contents_->GetPrimaryMainFrame()->GetProcess();
  content::ChildProcessId new_id = rph->GetID();

  if (new_id == associated_rph_id_) {
    return;
  }

  if (associated_rph_id_) {
    if (auto* old_rph =
            content::RenderProcessHost::FromID(associated_rph_id_)) {
      AwRenderProcessKeepAlive::GetInstanceForRenderProcessHost(old_rph)
          ->RemoveAwContents();
    }
  }

  if (rph) {
    // TODO(b/597054870): Drop has_shards() plumbing once the //content fix
    // lands.
    AwRenderProcessKeepAlive::GetInstanceForRenderProcessHost(rph)
        ->AddAwContents(AwBrowserContext::FromWebContents(web_contents_.get())
                            ->has_shards());
  }

  associated_rph_id_ = new_id;
}

void AwContents::SetJavaPeers(
    JNIEnv* env,
    const JavaRef<jobject>& aw_contents,
    const JavaRef<jobject>& web_contents_delegate,
    const JavaRef<jobject>& contents_client_bridge,
    const JavaRef<jobject>& io_thread_client,
    const JavaRef<jobject>& intercept_navigation_delegate,
    const JavaRef<jobject>& navigation_client) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  // The |aw_content| param is technically spurious as it duplicates |obj| but
  // is passed over anyway to make the binding more explicit.
  java_ref_ = JavaObjectWeakGlobalRef(env, aw_contents);

  web_contents_delegate_ =
      std::make_unique<AwWebContentsDelegate>(env, web_contents_delegate);
  web_contents_->SetDelegate(web_contents_delegate_.get());

  contents_client_bridge_ =
      std::make_unique<AwContentsClientBridge>(env, contents_client_bridge);
  AwContentsClientBridge::Associate(web_contents_.get(),
                                    contents_client_bridge_.get());

  AwContentsIoThreadClient::Associate(web_contents_.get(), io_thread_client);

  InterceptNavigationDelegate::Associate(
      web_contents_.get(), std::make_unique<InterceptNavigationDelegate>(
                               env, intercept_navigation_delegate));

  navigation_client_ =
      std::make_unique<AwNavigationClient>(env, navigation_client);
}

void AwContents::MoveHeaderInterceptorsToNewAwContents(
    JNIEnv* env,
    AwContents* new_aw_contents) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(new_aw_contents);
  // Note: `new_aw_contents` has not yet had its Java peers set up via
  // SetJavaPeers(), so only self-contained native state should be touched here.
  new_aw_contents->header_interceptor_store_ =
      std::move(header_interceptor_store_);
}

void AwContents::InitializeAndroidAutofill(JNIEnv* env) {
  DCHECK(autofill::AutofillProvider::FromWebContents(web_contents_.get()));
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (autofill::ContentAutofillClient::FromWebContents(web_contents_.get())) {
    return;
  }
  // The AutofillProvider object is already created by the AutofillProvider
  // Java object, except in tests.
  if (!autofill::AutofillProvider::FromWebContents(web_contents_.get())) {
    return;
  }
  android_autofill::AndroidAutofillClient::CreateForWebContents(
      web_contents_.get());
  if (base::FeatureList::IsEnabled(
          features::kWebViewSiteIsolationForPasswordSites)) {
    AwPasswordSiteIsolationObserver::MaybeCreateForWebContents(
        web_contents_.get());
  }

  // We need to initialize the keyboard suppressor before creating any
  // AutofillManagers and after the autofill client is available.
  autofill::AutofillProvider::FromWebContents(web_contents_.get())
      ->MaybeInitKeyboardSuppressor();
}

void AwContents::InitSensitiveContentClient(JNIEnv* env) {
  sensitive_content::AndroidSensitiveContentClient::CreateForWebContents(
      web_contents_.get(), "SensitiveContent.WebView.");
}

AwContents::~AwContents() {
  // Drop the Java peer first so that nothing below can call back into it.
  java_ref_.reset();
  DCHECK_EQ(this, AwContents::FromWebContents(web_contents_.get()));

  if (associated_rph_id_) {
    if (auto* old_rph =
            content::RenderProcessHost::FromID(associated_rph_id_)) {
      AwRenderProcessKeepAlive::GetInstanceForRenderProcessHost(old_rph)
          ->RemoveAwContents();
    }
    associated_rph_id_ = content::ChildProcessId();
  }

  web_contents_->RemoveUserData(kAwContentsUserDataKey);
  AwContentsClientBridge::Dissociate(web_contents_.get());
  if (FindHelper* find_helper =
          FindHelper::FromWebContents(web_contents_.get())) {
    find_helper->SetListener(nullptr);
  }
  if (icon_helper_.get()) {
    icon_helper_->SetListener(nullptr);
  }
  uint32_t instance_count =
      g_instance_count.fetch_add(-1, std::memory_order_relaxed) - 1;
  // When the last WebView is destroyed free all discardable memory allocated by
  // Chromium, because the app process may continue to run for a long time
  // without ever using another WebView.
  if (instance_count == 0) {
    // TODO(timvolodine): consider moving this notification to
    // AwContentsLifecycleNotifier (crbug.com/522988).
    base::SetMemoryPressureLevel(base::MEMORY_PRESSURE_LEVEL_CRITICAL);
  }
  browser_view_renderer_.SetCurrentCompositorFrameConsumer(nullptr);
  AwContentsLifecycleNotifier::GetInstance().OnWebViewDestroyed(this);
  WebContentsObserver::Observe(nullptr);
  AwBrowserProcess::GetInstance()->visibility_metrics_logger()->RemoveClient(
      this);
  // Corresponds to "WebView Instance" in AwContents's constructor.
  TRACE_EVENT_END("android_webview.timeline",
                  perfetto::NamedTrack::FromPointer("WebView Instance", this));
}

void AwContents::SetGoogleAccountMirroringEnabled(bool enabled,
                                                  const std::string& gaia_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  google_account_mirroring_enabled_ = enabled;
  gaia_id_ = gaia_id;
}

void AwContents::OnGoogleAccountsRequest(
    const signin::ManageAccountsParams& params,
    bool is_outermost_main_frame,
    bool is_navigation_request) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  JNIEnv* env = base::android::AttachCurrentThread();
  base::android::ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  Java_AwContents_onGoogleAccountsRequest(
      env, obj, static_cast<int>(params.service_type), params.continue_url,
      is_outermost_main_frame, is_navigation_request);
}

std::string AwContents::GetGaiaId() {
  return gaia_id_;
}

base::android::ScopedJavaLocalRef<jobject> AwContents::GetWebContents(
    JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  DCHECK(web_contents_);
  if (!web_contents_) {
    return base::android::ScopedJavaLocalRef<jobject>();
  }

  return web_contents_->GetJavaWebContents();
}

base::android::ScopedJavaLocalRef<jobject> AwContents::GetBrowserContext(
    JNIEnv* env) {
  if (!web_contents_) {
    return base::android::ScopedJavaLocalRef<jobject>();
  }
  return AwBrowserContext::FromWebContents(web_contents_.get())
      ->GetJavaBrowserContext();
}

jni_zero::JniRawPtr<AwHeaderInterceptorStore>
AwContents::GetHeaderInterceptorStoreFromJava(JNIEnv* env) {
  return jni_zero::MakeRaw(&header_interceptor_store_);
}

void AwContents::SetCompositorFrameConsumer(JNIEnv* env,
                                            int64_t compositor_frame_consumer) {
  browser_view_renderer_.SetCurrentCompositorFrameConsumer(
      reinterpret_cast<CompositorFrameConsumer*>(compositor_frame_consumer));
}

ScopedJavaLocalRef<jobject> AwContents::GetRenderProcess(JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  content::RenderProcessHost* host =
      web_contents_->GetPrimaryMainFrame()->GetProcess();
  if (host->run_renderer_in_process()) {
    return ScopedJavaLocalRef<jobject>();
  }
  AwRenderProcess* render_process =
      AwRenderProcess::GetInstanceForRenderProcessHost(host);
  return render_process->GetJavaObject();
}

base::android::ScopedJavaLocalRef<jobject> AwContents::GetJavaObject() {
  JNIEnv* env = base::android::AttachCurrentThread();
  return java_ref_.get(env);
}

static jni_zero::JniUniquePtr<AwContents> JNI_AwContents_Init(
    JNIEnv* env,
    int64_t browser_context_pointer) {
  AwBrowserContext* browser_context =
      reinterpret_cast<AwBrowserContext*>(browser_context_pointer);
  std::unique_ptr<WebContents> web_contents(content::WebContents::Create(
      content::WebContents::CreateParams(browser_context)));
  // Return an 'uninitialized' instance; most work is deferred until the
  // subsequent SetJavaPeers() call.
  return jni_zero::MakeUnique<AwContents>(std::move(web_contents));
}

static bool JNI_AwContents_HasRequiredHardwareExtensions(JNIEnv* env) {
  ScopedAllowInitGLBindings scoped_allow_init_gl_bindings;
  // Make sure GPUInfo is collected. This will initialize GL bindings,
  // collect GPUInfo, and compute GpuFeatureInfo if they have not been
  // already done.
  return GpuServiceWebView::GetInstance()
      ->gpu_info()
      .can_support_threaded_texture_mailbox;
}

static void JNI_AwContents_SetAwDrawSWFunctionTable(JNIEnv* env,
                                                    int64_t function_table) {
  RasterHelperSetAwDrawSWFunctionTable(
      reinterpret_cast<AwDrawSWFunctionTable*>(function_table));
}

static int64_t JNI_AwContents_CreateNavigationUIData(
    JNIEnv* env,
    int32_t navigation_initiator_id) {
  std::optional<page_load_metrics::NavigationInitiator> navigation_initiator =
      aw_navigation_initiator::FromId(navigation_initiator_id);
  CHECK(navigation_initiator.has_value())
      << "Unknown AwNavigationInitiator id: " << navigation_initiator_id;
  std::unique_ptr<content::NavigationUIData> ui_data =
      std::make_unique<AwNavigationUIData>(navigation_initiator);
  return reinterpret_cast<intptr_t>(ui_data.release());
}

// static
static int32_t JNI_AwContents_GetNativeInstanceCount(JNIEnv* env) {
  return g_instance_count.load(std::memory_order_relaxed);
}

// static
static base::i18n::LanguageTag
JNI_AwContents_GetSafeBrowsingLocaleForTesting() {
  return base::i18n::GetDefaultIcuLocale();
}

static ScopedJavaLocalRef<jobject> JNI_AwContents_FromWebContents(
    JNIEnv* env,
    const base::android::JavaRef<jobject>& jweb_contents) {
  base::android::ScopedJavaLocalRef<jobject> jaw_contents;

  content::WebContents* web_contents =
      content::WebContents::FromJavaWebContents(jweb_contents);
  AwContents* aw_contents =
      web_contents ? AwContents::FromWebContents(web_contents) : nullptr;
  if (aw_contents) {
    jaw_contents = aw_contents->GetJavaObject();
  }
  return jaw_contents;
}

namespace {
void DocumentHasImagesCallback(const ScopedJavaGlobalRef<jobject>& message,
                               bool has_images) {
  Java_AwContents_onDocumentHasImagesResponse(AttachCurrentThread(), has_images,
                                              message);
}
}  // namespace

void AwContents::DocumentHasImages(JNIEnv* env,
                                   const JavaRef<jobject>& message) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  ScopedJavaGlobalRef<jobject> j_message;
  j_message.Reset(env, message);
  render_view_host_ext_->DocumentHasImages(
      base::BindOnce(&DocumentHasImagesCallback, j_message));
}

void AwContents::PostSharedArrayBufferMessageToMainFrame(
    JNIEnv* env,
    const JavaRef<jobject>& payload_obj,
    const std::u16string& target_origin,
    const JavaRef<jobjectArray>& ports) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  blink::WebMessagePayload payload =
      content::android::ConvertToWebMessagePayloadFromJava(
          ScopedJavaLocalRef<jobject>(payload_obj));
  auto* region = std::get_if<base::UnsafeSharedMemoryRegion>(&payload);

  // Take the ports back from Java regardless of whether the message survives:
  // the caller has already handed them over, and leaving the wrappers behind
  // would strand ports that are neither usable nor transferred.
  std::vector<blink::MessagePortDescriptor> released_ports =
      content::android::ReleaseJavaMessagePort(env, ports);

  // Only a SharedArrayBuffer travels this way; anything else should have gone
  // over WebContents::PostMessageToMainFrame(). An invalid region means the
  // Java buffer could not be mapped, e.g. because it was already closed.
  if (!region || !region->IsValid()) {
    return;
  }

  // Everything an embedder must not control (a serialized payload, blobs, user
  // activation, delegated capability, task attribution, the sender's agent
  // cluster) is absent from EmbedderTransferableMessage by construction. The
  // renderer serializes the buffer itself; see
  // WebLocalFrame::PostEmbedderMessageEvent().
  auto embedder_message = mojom::EmbedderTransferableMessage::New();
  embedder_message->ports = std::move(released_ports);
  embedder_message->shared_array_buffer = std::move(*region);

  // An empty target origin is postMessage()'s "*" wildcard.
  std::optional<url::Origin> origin;
  if (!target_origin.empty()) {
    origin = url::Origin::Create(GURL(target_origin));
  }

  render_view_host_ext_->PostEmbedderMessageEvent(origin,
                                                  std::move(embedder_message));
}

namespace {
void GenerateMHTMLCallback(const JavaRef<jobject>& callback,
                           const base::FilePath& path,
                           int64_t size) {
  JNIEnv* env = AttachCurrentThread();
  // Android files are UTF8, so the path conversion below is safe.
  Java_AwContents_generateMHTMLCallback(env, path.AsUTF8Unsafe(), size,
                                        callback);
}
}  // namespace

void AwContents::GenerateMHTML(JNIEnv* env,
                               const std::string& path,
                               const JavaRef<jobject>& callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  base::FilePath target_path(path);
  web_contents_->GenerateMHTML(
      content::MHTMLGenerationParams(target_path),
      base::BindOnce(&GenerateMHTMLCallback,
                     ScopedJavaGlobalRef<jobject>(env, callback), target_path));
}

void AwContents::CreatePdfExporter(JNIEnv* env,
                                   const JavaRef<jobject>& pdfExporter) {
  pdf_exporter_ =
      std::make_unique<AwPdfExporter>(env, pdfExporter, web_contents_.get());
}

bool AwContents::OnReceivedHttpAuthRequest(const JavaRef<jobject>& handler,
                                           const std::string& host,
                                           const std::string& realm) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return false;
  }

  devtools_instrumentation::ScopedEmbedderCallbackTask embedder_callback(
      "onReceivedHttpAuthRequest");
  Java_AwContents_onReceivedHttpAuthRequest(env, obj, handler, host, realm);
  return true;
}

void AwContents::SetOffscreenPreRaster(bool enabled) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.SetOffscreenPreRaster(enabled);
}

void AwContents::AddVisitedLinks(
    const std::vector<std::string>& visited_link_strings) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  std::vector<GURL> visited_link_gurls;
  visited_link_gurls.reserve(visited_link_strings.size());
  for (const auto& link : visited_link_strings) {
    visited_link_gurls.emplace_back(link);
  }

  AwBrowserContext::FromWebContents(web_contents_.get())
      ->AddVisitedURLs(visited_link_gurls);
}

namespace {

void ShowGeolocationPromptHelperTask(const JavaObjectWeakGlobalRef& java_ref,
                                     const GURL& origin) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_ref = java_ref.get(env);
  if (j_ref.obj()) {
    devtools_instrumentation::ScopedEmbedderCallbackTask embedder_callback(
        "onGeolocationPermissionsShowPrompt");
    Java_AwContents_onGeolocationPermissionsShowPrompt(env, j_ref,
                                                       origin.spec());
  }
}

void ShowGeolocationPromptHelper(const JavaObjectWeakGlobalRef& java_ref,
                                 const GURL& origin) {
  JNIEnv* env = AttachCurrentThread();
  if (java_ref.get(env).obj()) {
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&ShowGeolocationPromptHelperTask, java_ref, origin));
  }
}

}  // anonymous namespace

void AwContents::ShowGeolocationPrompt(const GURL& requesting_frame,
                                       PermissionCallback callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  GURL origin = requesting_frame.DeprecatedGetOriginAsURL();
  bool show_prompt = pending_geolocation_prompts_.empty();
  pending_geolocation_prompts_.emplace_back(origin, std::move(callback));
  if (show_prompt) {
    ShowGeolocationPromptHelper(java_ref_, origin);
  }
}

// Invoked from Java
void AwContents::InvokeGeolocationCallback(bool value,
                                           const std::string& origin) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (pending_geolocation_prompts_.empty()) {
    return;
  }

  GURL callback_origin(origin);
  if (callback_origin.DeprecatedGetOriginAsURL() ==
      pending_geolocation_prompts_.front().first) {
    std::move(pending_geolocation_prompts_.front().second).Run(value);
    pending_geolocation_prompts_.pop_front();
    if (!pending_geolocation_prompts_.empty()) {
      ShowGeolocationPromptHelper(java_ref_,
                                  pending_geolocation_prompts_.front().first);
    }
  }
}

void AwContents::HideGeolocationPrompt(const GURL& origin) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  bool removed_current_outstanding_callback = false;
  std::list<OriginCallback>::iterator it = pending_geolocation_prompts_.begin();
  while (it != pending_geolocation_prompts_.end()) {
    if ((*it).first == origin.DeprecatedGetOriginAsURL()) {
      if (it == pending_geolocation_prompts_.begin()) {
        removed_current_outstanding_callback = true;
      }
      it = pending_geolocation_prompts_.erase(it);
    } else {
      ++it;
    }
  }

  if (removed_current_outstanding_callback) {
    JNIEnv* env = AttachCurrentThread();
    ScopedJavaLocalRef<jobject> j_ref = java_ref_.get(env);
    if (j_ref.obj()) {
      devtools_instrumentation::ScopedEmbedderCallbackTask embedder_callback(
          "onGeolocationPermissionsHidePrompt");
      Java_AwContents_onGeolocationPermissionsHidePrompt(env, j_ref);
    }
    if (!pending_geolocation_prompts_.empty()) {
      ShowGeolocationPromptHelper(java_ref_,
                                  pending_geolocation_prompts_.front().first);
    }
  }
}

base::WeakPtr<AwPermissionRequest> AwContents::OnPermissionRequest(
    std::unique_ptr<AwPermissionRequestDelegate> permission_request) {
  DCHECK(permission_request);

  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_ref = java_ref_.get(env);
  if (!j_ref) {
    return nullptr;
  }

  base::WeakPtr<AwPermissionRequest> weak_request;
  // The Create method also assigns the `weak_request` ptr.
  base::android::ScopedJavaLocalRef<jobject> j_request =
      AwPermissionRequest::Create(std::move(permission_request), &weak_request);

  Java_AwContents_onPermissionRequest(env, j_ref, j_request);
  return weak_request;
}

void AwContents::OnPermissionRequestCanceled(AwPermissionRequest* request) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_request = request->GetJavaObject();
  ScopedJavaLocalRef<jobject> j_ref = java_ref_.get(env);
  if (!j_request || !j_ref) {
    return;
  }

  Java_AwContents_onPermissionRequestCanceled(env, j_ref, j_request);
}

void AwContents::PreauthorizePermission(const std::string& origin,
                                        int64_t resources) {
  permission_request_handler_->PreauthorizePermission(GURL(origin), resources);
}

void AwContents::RequestProtectedMediaIdentifierPermission(
    const GURL& origin,
    PermissionCallback callback) {
  permission_request_handler_->SendRequest(
      std::make_unique<SimplePermissionRequest>(
          origin, AwPermissionRequest::ProtectedMediaId, std::move(callback)));
}

void AwContents::CancelProtectedMediaIdentifierPermissionRequests(
    const GURL& origin) {
  permission_request_handler_->CancelRequest(
      origin, AwPermissionRequest::ProtectedMediaId);
}

void AwContents::RequestGeolocationPermission(const GURL& origin,
                                              PermissionCallback callback) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  ShowGeolocationPrompt(origin, std::move(callback));
  return;
}

void AwContents::CancelGeolocationPermissionRequests(const GURL& origin) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  HideGeolocationPrompt(origin);
  return;
}

void AwContents::RequestMIDISysexPermission(const GURL& origin,
                                            PermissionCallback callback) {
  permission_request_handler_->SendRequest(
      std::make_unique<SimplePermissionRequest>(
          origin, AwPermissionRequest::MIDISysex, std::move(callback)));
}

void AwContents::CancelMIDISysexPermissionRequests(const GURL& origin) {
  permission_request_handler_->CancelRequest(
      origin, AwPermissionRequest::AwPermissionRequest::MIDISysex);
}

void AwContents::FindAllAsync(const std::u16string& search_string) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  GetFindHelper()->FindAllAsync(search_string);
}

void AwContents::FindNext(JNIEnv* env, bool forward) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  GetFindHelper()->FindNext(forward);
}

void AwContents::ClearMatches(JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  GetFindHelper()->ClearMatches();
}

void AwContents::ClearCache(JNIEnv* env, bool include_disk_files) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  content::BrowserContext* browser_context = web_contents_->GetBrowserContext();

  for (auto rph_iter = content::RenderProcessHost::AllHostsIterator();
       !rph_iter.IsAtEnd(); rph_iter.Advance()) {
    content::RenderProcessHost* const rph = rph_iter.GetCurrentValue();
    if (rph->IsInitializedAndNotDead()) {
      AwRenderProcess* aw_render_process =
          AwRenderProcess::GetInstanceForRenderProcessHost(rph);
      aw_render_process->ClearCache();
    }
  }

  if (include_disk_files) {
    content::BrowsingDataRemover* remover =
        browser_context->GetBrowsingDataRemover();
    remover->Remove(
        base::Time(), base::Time::Max(),
        content::BrowsingDataRemover::DATA_TYPE_CACHE,
        content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB |
            content::BrowsingDataRemover::ORIGIN_TYPE_PROTECTED_WEB);
  }
}

FindHelper* AwContents::GetFindHelper() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  FindHelper* find_helper = FindHelper::FromWebContents(web_contents_.get());
  if (!find_helper) {
    FindHelper::CreateForWebContents(web_contents_.get());
    find_helper = FindHelper::FromWebContents(web_contents_.get());
    find_helper->SetListener(this);
  }
  return find_helper;
}

bool AwContents::IsJavaScriptAllowed() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  AwSettings* aw_settings = AwSettings::FromWebContents(web_contents_.get());
  return aw_settings && aw_settings->GetJavaScriptEnabled();
}

void AwContents::OnFindResultReceived(int active_ordinal,
                                      int match_count,
                                      bool finished) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  Java_AwContents_onFindResultReceived(env, obj, active_ordinal, match_count,
                                       finished);
}

bool AwContents::ShouldDownloadFavicon() {
  if (!base::FeatureList::IsEnabled(features::kWebViewDownloadFavicons)) {
    return false;
  }
  AwSettings* aw_settings = AwSettings::FromWebContents(web_contents_.get());
  if (!aw_settings) {
    return false;
  }
  return aw_settings->ShouldDownloadFavicon();
}

void AwContents::OnReceivedIcon(const GURL& icon_url, const SkBitmap& bitmap) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  content::NavigationEntry* entry =
      web_contents_->GetController().GetLastCommittedEntry();
  entry->GetFavicon().valid = true;
  entry->GetFavicon().url = icon_url;
  entry->GetFavicon().image = gfx::Image::CreateFrom1xBitmap(bitmap);

  Java_AwContents_onReceivedIcon(env, obj, bitmap);
}

void AwContents::OnReceivedTouchIconUrl(const std::string& url,
                                        bool precomposed) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  Java_AwContents_onReceivedTouchIconUrl(env, obj, url, precomposed);
}

void AwContents::PostInvalidate(bool inside_vsync) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (obj) {
    Java_AwContents_postInvalidate(env, obj, inside_vsync);
  }
}

void AwContents::OnNewPicture() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (obj) {
    devtools_instrumentation::ScopedEmbedderCallbackTask embedder_callback(
        "onNewPicture");
    Java_AwContents_onNewPicture(env, obj);
  }
}

void AwContents::OnViewTreeForceDarkStateChanged(
    bool view_tree_force_dark_state) {
  view_tree_force_dark_state_ = view_tree_force_dark_state;
  web_contents_->NotifyPreferencesChanged();
}

void AwContents::SetPreferredFrameInterval(
    base::TimeDelta preferred_frame_interval) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (preferred_frame_interval_ == preferred_frame_interval) {
    return;
  }
  preferred_frame_interval_ = preferred_frame_interval;
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (obj) {
    Java_AwContents_onPreferredFrameIntervalChanged(
        env, obj, preferred_frame_interval.InNanoseconds());
  }
}

base::android::ScopedJavaLocalRef<jbyteArray> AwContents::GetCertificate(
    JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  content::NavigationEntry* entry =
      web_contents_->GetController().GetLastCommittedEntry();
  if (entry->IsInitialEntry() || !entry->GetSSL().certificate) {
    return ScopedJavaLocalRef<jbyteArray>();
  }

  // Convert the certificate and return it
  std::string_view der_string = net::x509_util::CryptoBufferAsStringPiece(
      entry->GetSSL().certificate->cert_buffer());
  return base::android::ToJavaByteArray(env, base::as_byte_span(der_string));
}

void AwContents::UpdateLastHitTestData(JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  android_webview::mojom::HitTestDataPtr data =
      render_view_host_ext_->TakeLastHitTestData();
  if (!data) {
    return;
  }

  // Make sure to null the Java object if data is empty/invalid.
  std::optional<std::string> extra_data_for_type;
  if (!data->extra_data_for_type.empty()) {
    extra_data_for_type = data->extra_data_for_type;
  }

  std::optional<std::u16string> href;
  if (!data->href.empty()) {
    href = data->href;
  }

  std::optional<std::u16string> anchor_text;
  if (!data->anchor_text.empty()) {
    anchor_text = data->anchor_text;
  }

  std::optional<std::string> img_src;
  if (data->img_src.is_valid()) {
    img_src = data->img_src.spec();
  }

  Java_AwContents_updateHitTestData(env, obj, static_cast<int32_t>(data->type),
                                    extra_data_for_type, href, anchor_text,
                                    img_src);
}

void AwContents::OnSizeChanged(JNIEnv* env, int w, int h, int ow, int oh) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  gfx::Size size(w, h);
  web_contents_->GetNativeView()->OnPhysicalBackingSizeChanged(size);
  web_contents_->GetNativeView()->OnSizeChanged(w, GetLayoutHeight(h));
  browser_view_renderer_.OnSizeChanged(w, h);
  AwBrowserProcess::GetInstance()
      ->visibility_metrics_logger()
      ->ClientVisibilityChanged(this);
}

void AwContents::OnTopControlsLayoutChanged(JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  ui::ViewAndroid* view = web_contents_->GetNativeView();
  const gfx::Size size = browser_view_renderer_.size();
  view->OnSizeChanged(size.width(), GetLayoutHeight(size.height()));
  view->OnBrowserControlsHeightChanged();
}

void AwContents::SetTopControlsVisibleHeight(JNIEnv* env, int visible_height) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.SetTopControlsVisibleHeight(visible_height);
}

int AwContents::GetLayoutHeight(int view_height) const {
  // The page gives up the space under the app's top controls for as long as
  // they are fully shown.
  if (!web_contents_delegate_ ||
      !web_contents_delegate_->DoBrowserControlsShrinkRendererSize(
          web_contents_.get())) {
    return view_height;
  }
  return std::max(0,
                  view_height - web_contents_delegate_->GetTopControlsHeight());
}

void AwContents::SetViewVisibility(JNIEnv* env, bool visible) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.SetViewVisibility(visible);
  AwBrowserProcess::GetInstance()
      ->visibility_metrics_logger()
      ->ClientVisibilityChanged(this);
}

void AwContents::SetWindowVisibility(JNIEnv* env, bool visible) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.SetWindowVisibility(visible);
  if (visible) {
    AwContentsLifecycleNotifier::GetInstance().OnWebViewWindowBeVisible(this);
  } else {
    AwContentsLifecycleNotifier::GetInstance().OnWebViewWindowBeInvisible(this);
  }
  AwBrowserProcess::GetInstance()
      ->visibility_metrics_logger()
      ->ClientVisibilityChanged(this);
}

void AwContents::SetIsPaused(JNIEnv* env, bool paused) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.SetIsPaused(paused);
}

void AwContents::OnAttachedToWindow(JNIEnv* env, int w, int h) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.OnAttachedToWindow(w, h);
  AwContentsLifecycleNotifier::GetInstance().OnWebViewAttachedToWindow(this);
  AwBrowserProcess::GetInstance()
      ->visibility_metrics_logger()
      ->ClientVisibilityChanged(this);
}

void AwContents::OnDetachedFromWindow(JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.OnDetachedFromWindow();
  AwContentsLifecycleNotifier::GetInstance().OnWebViewDetachedFromWindow(this);
  AwBrowserProcess::GetInstance()
      ->visibility_metrics_logger()
      ->ClientVisibilityChanged(this);
}

bool AwContents::IsVisible(JNIEnv* env) {
  return browser_view_renderer_.IsClientVisible();
}

bool AwContents::IsDisplayingInterstitialForTesting(JNIEnv* env) {
  security_interstitials::SecurityInterstitialTabHelper*
      security_interstitial_tab_helper = security_interstitials::
          SecurityInterstitialTabHelper::FromWebContents(web_contents_.get());
  return security_interstitial_tab_helper &&
         security_interstitial_tab_helper->IsDisplayingInterstitial();
}

base::android::ScopedJavaLocalRef<jbyteArray> AwContents::GetOpaqueState(
    JNIEnv* env,
    int32_t max_size,
    bool include_forward_state) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  // Required optimization in WebViewClassic to not save any state if
  // there has been no navigations.
  if (web_contents_->GetController()
          .GetLastCommittedEntry()
          ->IsInitialEntry()) {
    return nullptr;
  }

  std::optional<base::Pickle> pickle =
      WriteToPickle(*web_contents_, max_size, include_forward_state);

  if (!pickle.has_value()) {
    return nullptr;
  }

  return base::android::ToJavaByteArray(env, *pickle);
}

bool AwContents::RestoreFromOpaqueState(JNIEnv* env,
                                        const JavaRef<jbyteArray>& state) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  // TODO(boliu): This copy can be optimized out if this is a performance
  // problem.
  std::vector<uint8_t> state_vector;
  base::android::JavaByteArrayToByteVector(env, state, &state_vector);

  base::PickleIterator iterator = base::PickleIterator::WithData(state_vector);

  return RestoreFromPickle(&iterator, web_contents_.get());
}

bool AwContents::OnDraw(JNIEnv* env,
                        const JavaRef<jobject>& canvas,
                        bool is_hardware_accelerated,
                        int32_t scroll_x,
                        int32_t scroll_y,
                        int32_t visible_left,
                        int32_t visible_top,
                        int32_t visible_right,
                        int32_t visible_bottom,
                        bool force_auxiliary_bitmap_rendering) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  gfx::Point scroll(scroll_x, scroll_y);
  browser_view_renderer_.PrepareToDraw(
      scroll, gfx::Rect(visible_left, visible_top, visible_right - visible_left,
                        visible_bottom - visible_top));
  if (is_hardware_accelerated && browser_view_renderer_.attached_to_window() &&
      !force_auxiliary_bitmap_rendering) {
    return browser_view_renderer_.OnDrawHardware();
  }

  gfx::Size view_size = browser_view_renderer_.size();
  if (view_size.IsEmpty()) {
    TRACE_EVENT_INSTANT("android_webview", "EarlyOut_EmptySize");
    return false;
  }

  // TODO(hush): Right now webview size is passed in as the auxiliary bitmap
  // size, which might hurt performance (only for software draws with auxiliary
  // bitmap). For better performance, get global visible rect, transform it
  // from screen space to view space, then intersect with the webview in
  // viewspace.  Use the resulting rect as the auxiliary bitmap.
  std::unique_ptr<SoftwareCanvasHolder> canvas_holder =
      SoftwareCanvasHolder::Create(canvas, scroll, view_size,
                                   force_auxiliary_bitmap_rendering);
  if (!canvas_holder || !canvas_holder->GetCanvas()) {
    TRACE_EVENT_INSTANT("android_webview", "EarlyOut_NoSoftwareCanvas");
    return false;
  }
  return browser_view_renderer_.OnDrawSoftware(canvas_holder->GetCanvas());
}

float AwContents::GetVelocityInPixelsPerSecond(JNIEnv* env) {
  return browser_view_renderer_.GetVelocityInPixelsPerSecond();
}

bool AwContents::NeedToDrawBackgroundColor(JNIEnv* env) {
  return browser_view_renderer_.NeedToDrawBackgroundColor();
}

bool AwContents::HasPendingWebContentsForPopup() const {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  return pending_contents_ != nullptr;
}

void AwContents::SetPendingWebContentsForPopup(
    std::unique_ptr<content::WebContents> pending) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(!pending_contents_);
  pending_contents_ = std::make_unique<AwContents>(std::move(pending));
  // Set dip_scale for pending contents, which is necessary for the later
  // SynchronousCompositor and InputHandler setup.
  pending_contents_->SetDipScaleInternal(browser_view_renderer_.dip_scale());
}

void AwContents::FocusFirstNode(JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  web_contents_->FocusThroughTabTraversal(false);
}

void AwContents::SetBackgroundColor(JNIEnv* env, int32_t color) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  web_contents_->SetPageBaseBackgroundColor(color);
}

void AwContents::ZoomBy(JNIEnv* env, float delta) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.ZoomBy(delta);
}

void AwContents::OnComputeScroll(JNIEnv* env, int64_t animation_time_millis) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.OnComputeScroll(
      base::TimeTicks() + base::Milliseconds(animation_time_millis));
}

jni_zero::JniUniquePtr<AwContents> AwContents::ReleasePopupAwContents(
    JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  return jni_zero::MakeUnique(std::move(pending_contents_));
}

gfx::Point AwContents::GetLocationOnScreen() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return gfx::Point();
  }
  std::vector<int> location;
  JavaIntArrayToIntVector(env, Java_AwContents_getLocationOnScreen(env, obj),
                          &location);
  return gfx::Point(location[0], location[1]);
}

void AwContents::ScrollContainerViewTo(const gfx::Point& new_value) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }
  Java_AwContents_scrollContainerViewTo(env, obj, new_value.x(), new_value.y());
}

void AwContents::UpdateScrollState(const gfx::Point& max_scroll_offset,
                                   const gfx::SizeF& contents_size_dip,
                                   float page_scale_factor,
                                   float min_page_scale_factor,
                                   float max_page_scale_factor) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }
  Java_AwContents_updateScrollState(
      env, obj, max_scroll_offset.x(), max_scroll_offset.y(),
      contents_size_dip.width(), contents_size_dip.height(), page_scale_factor,
      min_page_scale_factor, max_page_scale_factor);
}

void AwContents::DidOverscroll(const gfx::Vector2d& overscroll_delta,
                               const gfx::Vector2dF& overscroll_velocity,
                               bool inside_vsync) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }
  Java_AwContents_didOverscroll(env, obj, overscroll_delta.x(),
                                overscroll_delta.y(), overscroll_velocity.x(),
                                overscroll_velocity.y(), inside_vsync);
}

ui::TouchHandleDrawable* AwContents::CreateDrawable() {
  JNIEnv* env = AttachCurrentThread();
  const ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return nullptr;
  }
  ScopedJavaLocalRef<jobject> java_drawable =
      Java_AwContents_onCreateTouchHandle(env, obj);
  if (!java_drawable) {
    return nullptr;
  }
  return new PopupTouchHandleDrawable(env, java_drawable);
}

void AwContents::SetDipScale(JNIEnv* env, float dip_scale) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  SetDipScaleInternal(dip_scale);
}

std::string AwContents::GetScheme() {
  return scheme_;
}

void AwContents::OnInputEvent(JNIEnv* env) {
  browser_view_renderer_.OnInputEvent();
}

void AwContents::SetDipScaleInternal(float dip_scale) {
  browser_view_renderer_.SetDipScale(dip_scale);
}

void AwContents::ScrollTo(JNIEnv* env, int32_t x, int32_t y) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.ScrollTo(gfx::Point(x, y));
}

void AwContents::RestoreScrollAfterTransition(JNIEnv* env,
                                              int32_t x,
                                              int32_t y) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.RestoreScrollAfterTransition(gfx::Point(x, y));
}

void AwContents::SmoothScroll(JNIEnv* env,
                              int32_t target_x,
                              int32_t target_y,
                              int64_t duration_ms) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  float scale = browser_view_renderer_.page_scale_factor();

  DCHECK_GE(duration_ms, 0);
  render_view_host_ext_->SmoothScroll(target_x / scale, target_y / scale,
                                      base::Milliseconds(duration_ms));
}

void AwContents::OnWebLayoutPageScaleFactorChanged(float page_scale_factor) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }
  Java_AwContents_onWebLayoutPageScaleFactorChanged(env, obj,
                                                    page_scale_factor);
}

void AwContents::OnWebLayoutContentsSizeChanged(
    const gfx::Size& contents_size) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }
  gfx::Size contents_size_css =
      ScaleToRoundedSize(contents_size, 1 / browser_view_renderer_.dip_scale());
  Java_AwContents_onWebLayoutContentsSizeChanged(
      env, obj, contents_size_css.width(), contents_size_css.height());
}

jni_zero::JniUniquePtr<AwPicture> AwContents::CapturePicture(int width,
                                                             int height) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  return jni_zero::MakeUnique<AwPicture>(
      browser_view_renderer_.CapturePicture(width, height));
}

void AwContents::EnableOnNewPicture(JNIEnv* env, bool enabled) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.EnableOnNewPicture(enabled);
}

namespace {
void InvokeVisualStateCallback(const JavaObjectWeakGlobalRef& java_ref,
                               int64_t request_id,
                               const JavaRef<jobject>& callback,
                               bool result) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref.get(env);
  if (!obj) {
    return;
  }
  Java_AwContents_invokeVisualStateCallback(env, obj, callback, request_id);
}
}  // namespace

void AwContents::InsertVisualStateCallback(JNIEnv* env,
                                           int64_t request_id,
                                           const JavaRef<jobject>& callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  web_contents_->GetPrimaryMainFrame()->InsertVisualStateCallback(
      base::BindOnce(&InvokeVisualStateCallback, java_ref_, request_id,
                     ScopedJavaGlobalRef<jobject>(env, callback)));
}

int32_t AwContents::GetEffectivePriority(JNIEnv* env) {
  switch (web_contents_->GetPrimaryMainFrame()
              ->GetProcess()
              ->GetEffectiveImportance()) {
    case content::ChildProcessImportance::NOT_PERCEPTIBLE:
      NOTREACHED();
    case content::ChildProcessImportance::NORMAL:
      return static_cast<int32_t>(RendererPriority::WAIVED);
    case content::ChildProcessImportance::MODERATE:
      return static_cast<int32_t>(RendererPriority::LOW);
    case content::ChildProcessImportance::IMPORTANT:
      return static_cast<int32_t>(RendererPriority::HIGH);
  }
  NOTREACHED();
}

JsCommunicationHost* AwContents::GetJsCommunicationHost() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (!js_communication_host_.get()) {
    js_communication_host_ =
        std::make_unique<JsCommunicationHost>(web_contents_.get());
  }
  return js_communication_host_.get();
}

int32_t AwContents::AddPersistentJavaScript(
    JNIEnv* env,
    const std::u16string& script,
    js_injection::mojom::DocumentInjectionTime event_type,
    const std::vector<std::string>& allowed_origin_rules,
    int32_t world_identifier) {
  web_contents()->GetController().GetBackForwardCache().Flush(
      NotRestoredReason::kWebViewDocumentStartJavascriptChanged);
  web_contents()->CancelAllPrerendering();
  auto result = GetJsCommunicationHost()->AddPersistentJavaScript(
      script, event_type, allowed_origin_rules, world_identifier);
  if (result.error_message) {
    env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"),
                  result.error_message->data());
    return -1;
  }
  DCHECK(result.script_id);
  return result.script_id.value();
}

void AwContents::RemovePersistentJavaScript(JNIEnv* env, int32_t script_id) {
  web_contents()->CancelAllPrerendering();
  GetJsCommunicationHost()->RemovePersistentJavaScript(script_id);
}

std::u16string AwContents::AddWebMessageListener(
    const base::android::JavaRef<jobject>& listener,
    const std::u16string& js_object_name,
    const std::vector<std::string>& allowed_origin_rules,
    int32_t world_id) {
  return GetJsCommunicationHost()->AddWebMessageHostFactory(
      std::make_unique<AwWebMessageHostFactory>(listener), js_object_name,
      allowed_origin_rules, world_id);
}

void AwContents::RemoveWebMessageListener(JNIEnv* env,
                                          const std::u16string& js_object_name,
                                          int32_t world_id) {
  GetJsCommunicationHost()->RemoveWebMessageHostFactory(js_object_name,
                                                        world_id);
}

std::vector<ScopedJavaLocalRef<jobject>> AwContents::GetWebMessageListenerInfos(
    JNIEnv* env) {
  if (js_communication_host_.get()) {
    return AwWebMessageHostFactory::GetWebMessageListenerInfo(
        GetJsCommunicationHost(), env);
  }
  return {};
}

std::vector<ScopedJavaLocalRef<jobject>> AwContents::GetPersistentJavascripts(
    JNIEnv* env) {
  if (!js_communication_host_.get()) {
    return {};
  }

  const std::vector<js_injection::JavaScriptExecutable>& scripts =
      GetJsCommunicationHost()->GetPersistentJavaScripts();

  std::vector<ScopedJavaLocalRef<jobject>> script_objects;
  for (const auto& script : scripts) {
    const std::vector<std::string> rules =
        script.allowed_origin_rules_.Serialize();
    script_objects.push_back(Java_PersistentJavascriptInfo_create(
        env, script.script_, rules, script.world_identifier_,
        script.event_type_));
  }

  return script_objects;
}

void AwContents::FlushBackForwardCache(JNIEnv* env, int32_t reason) {
  web_contents()->GetController().GetBackForwardCache().Flush(
      static_cast<NotRestoredReason>(reason));
}

AwContents::PrerenderInfo::PrerenderInfo(
    std::unique_ptr<content::PrerenderHandle> prerender_handle,
    base::OnceClosure activation_callback,
    base::OnceClosure error_callback)
    : handle(std::move(prerender_handle)) {
  activation_callbacks.push_back(std::move(activation_callback));
  error_callbacks.push_back(std::move(error_callback));
  handle->AddObserver(this);
}

AwContents::PrerenderInfo::~PrerenderInfo() {
  if (handle) {
    handle->RemoveObserver(this);
  }
}

void AwContents::PrerenderInfo::OnLifecycleStateChanged(
    content::PrerenderLifecycleStatus status) {
  // Empty vector - to be swapped with any callbacks that need execution.
  std::vector<base::OnceClosure> status_callbacks;
  switch (status) {
    case content::PrerenderLifecycleStatus::kActivated:
      std::swap(activation_callbacks, status_callbacks);
      break;
    case content::PrerenderLifecycleStatus::kHttpBadResponse:
    case content::PrerenderLifecycleStatus::kStop:
    case content::PrerenderLifecycleStatus::kOtherFailure:
      std::swap(error_callbacks, status_callbacks);
      break;
    case content::PrerenderLifecycleStatus::kHTTPSuccessResponse:
      // WebView does not need to react to headers received successfully.
      break;
    case content::PrerenderLifecycleStatus::kCancelled:
      break;
  }

  // Run the captured callbacks (if any).
  for (auto& cb : status_callbacks) {
    if (cb) {
      std::move(cb).Run();
    }
  }
  // Do not touch `this` after running callbacks, as they may have caused
  // the object to be deleted.
}

int64_t AwContents::StartPrerendering(
    JNIEnv* env,
    const std::string& prerendering_url,
    const base::android::JavaRef<jobject>& j_prefetch_params,
    base::OnceClosure&& activation_callback,
    base::OnceClosure&& error_callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // Clean up the canceled handles.
  base::EraseIf(prerender_infos_,
                [](const std::unique_ptr<PrerenderInfo>& info) {
                  return !info || !info->handle || !info->handle->IsValid();
                });

  GURL url(prerendering_url);
  std::optional<net::HttpNoVarySearchData> no_vary_search_hint =
      GetExpectedNoVarySearchFromPrefetchParameters(env, j_prefetch_params);

  for (auto it = prerender_infos_.begin(); it != prerender_infos_.end(); ++it) {
    const std::unique_ptr<PrerenderInfo>& info = *it;
    const std::unique_ptr<content::PrerenderHandle>& handle = info->handle;

    // If the handle is equivalent to the given URL and the No-Vary-Search hint,
    // add the callbacks to the handle instead of starting a new one.
    if (IsPrerenderHandleEquivalentTo(handle, url, no_vary_search_hint)) {
      info->activation_callbacks.push_back(std::move(activation_callback));
      info->error_callbacks.push_back(std::move(error_callback));
      return handle->GetPrerenderHostId().GetUnsafeValue();
    }

    // If the handle is not equivalent but has the same prerendering URL, cancel
    // it to start a new one with the new No-Vary-Search hint.
    if (handle->GetInitialPrerenderingUrl() == url) {
      prerender_infos_.erase(it);
      break;
    }
  }

  // Cancel existing prerendering before starting a new one to avoid hitting the
  // limit.
  while (!web_contents_->IsAllowedToStartPrerendering()) {
    // Erase the oldest prerendering to free up the capacity for the new
    // attempt. If the handles are already empty, other embedder triggers should
    // be running. In that case, there is no way to trigger. Let this request
    // fail eventually.
    if (prerender_infos_.empty()) {
      break;
    }
    prerender_infos_.pop_front();
  }

  net::HttpRequestHeaders additional_headers =
      GetAdditionalHeadersFromPrefetchParameters(env, j_prefetch_params);
  scoped_refptr<content::PreloadPipelineInfo> preload_pipeline_info =
      content::PreloadPipelineInfo::Create(
          /*planned_max_preloading_type=*/content::PreloadingType::kPrerender);

  // Trigger prefetch ahead of prerender.
  if (base::FeatureList::IsEnabled(
          features::kWebViewPrefetchAheadOfPrerender)) {
    auto* browser_context =
        AwBrowserContext::FromWebContents(web_contents_.get());
    browser_context->GetPrefetchManager().StartPrefetchRequestAheadOfPrerender(
        base::PassKey<AwContents>(), env, prerendering_url, j_prefetch_params,
        preload_pipeline_info);
  }

  // This is the same as the page transition of WebView.loadUrl().
  auto page_transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_API);

  // TODO(https://crbug.com/41490450): Do the following:
  // - Pass a valid PreloadingAttempt.
  // - Pass a valid navigation handle callback.
  // - Run multiple prerendering in a sequential manner, not in parallel.
  std::unique_ptr<content::PrerenderHandle> prerender_handle =
      web_contents_->StartPrerendering(
          url, content::PreloadingTriggerType::kEmbedder, "WebView",
          std::move(additional_headers), std::move(no_vary_search_hint),
          page_transition,
          base::FeatureList::IsEnabled(
              features::kPrerender2WarmUpCompositorForWebView),
          /*should_prepare_paint_tree=*/false,
          content::PreloadingHoldbackStatus::kUnspecified,
          std::move(preload_pipeline_info),
          /*preloading_attempt=*/nullptr, /*url_match_predicate=*/{},
          /*prerender_navigation_handle_callback=*/{},
          /*allow_reuse=*/false,
          /*navigation_ui_data=*/nullptr);

  int64_t host_id = -1;
  if (prerender_handle) {
    host_id = prerender_handle->GetPrerenderHostId().GetUnsafeValue();
    prerender_infos_.push_back(std::make_unique<PrerenderInfo>(
        std::move(prerender_handle), std::move(activation_callback),
        std::move(error_callback)));
  } else {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(error_callback));
  }
  return host_id;
}

void AwContents::CancelPrerendering(JNIEnv* env, int64_t prerender_id) {
  content::PrerenderHostId host_id =
      content::PrerenderHostId::FromUnsafeValue(prerender_id);
  base::EraseIf(prerender_infos_,
                [host_id](const std::unique_ptr<PrerenderInfo>& info) {
                  return info && info->handle &&
                         info->handle->GetPrerenderHostId() == host_id;
                });
}

void AwContents::CancelAllPrerendering(JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  web_contents()->CancelAllPrerendering();
}

void AwContents::ClearView(JNIEnv* env) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  browser_view_renderer_.ClearView();
}

void AwContents::SetExtraHeadersForUrl(const std::string& url,
                                       const std::string& extra_headers) {
  auto* browser_context =
      AwBrowserContext::FromWebContents(web_contents_.get());
  browser_context->SetExtraHeadersForUrl(GURL(url), extra_headers);
}

void AwContents::SetJsOnlineProperty(JNIEnv* env, bool network_up) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  AwRenderProcess* aw_render_process =
      AwRenderProcess::GetInstanceForRenderProcessHost(
          web_contents_->GetPrimaryMainFrame()->GetProcess());

  aw_render_process->SetJsOnlineProperty(network_up);
}

bool AwContents::HasDownloadHandler() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  return obj && Java_AwContents_hasDownloadHandler(env, obj);
}

void AwContents::OnDownloadRequested(std::unique_ptr<AwWebDownload> download,
                                     const GURL& url,
                                     const std::string& mime_type,
                                     int64_t content_length,
                                     const std::string& suggested_filename,
                                     bool is_explicit_download,
                                     bool is_for_main_frame,
                                     bool has_gesture) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }
  // The Java AwWebDownload owns the native object from here on and destroys it
  // once the download is over, or once it is garbage collected. The Java peer
  // cancels the download if the handler was cleared in the meantime.
  Java_AwContents_onDownloadRequested(
      env, obj, jni_zero::MakeUnique(std::move(download)), url.spec(),
      mime_type, content_length, suggested_filename, is_explicit_download,
      is_for_main_frame, has_gesture);
}

void AwContents::TrimMemory(JNIEnv* env, int32_t level, bool visible) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  // Constants from Android ComponentCallbacks2.
  enum {
    TRIM_MEMORY_RUNNING_LOW = 10,
    TRIM_MEMORY_UI_HIDDEN = 20,
    TRIM_MEMORY_BACKGROUND = 40,
    TRIM_MEMORY_MODERATE = 60,
  };

  // Not urgent enough. TRIM_MEMORY_UI_HIDDEN is treated specially because
  // it does not indicate memory pressure, but merely that the app is
  // backgrounded.
  if (level < TRIM_MEMORY_RUNNING_LOW || level == TRIM_MEMORY_UI_HIDDEN) {
    return;
  }

  // Do not release resources on view we expect to get DrawGL soon.
  if (level < TRIM_MEMORY_BACKGROUND && visible) {
    return;
  }

  browser_view_renderer_.TrimMemory();
}

void AwContents::GrantLocalSchemeAccessToChildProcess(JNIEnv* env) {
  auto* policy = content::ChildProcessSecurityPolicy::GetInstance();
  const int child_id =
      web_contents_->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID();
  policy->GrantRequestScheme(child_id, url::kFileScheme);
  if (base::FeatureList::IsEnabled(
          features::kWebViewGrantContentSchemeOnDemand)) {
    policy->GrantRequestScheme(child_id, url::kContentScheme);
  }
}

void AwContents::ResumeLoadingCreatedPopupWebContents(JNIEnv* env) {
  web_contents_->ResumeLoadingCreatedWebContents();
}

namespace {

// Post a task to a background thread to log a site visit.
void LogSiteVisitOnBackgroundThread(int64_t site_hash) {
  // Logging a site visit involves writing to shared preferences, which should
  // not be done on the main thread.
  base::ThreadPool::PostTask(
      FROM_HERE, base::BindOnce(
                     [](int64_t site_hash) {
                       JNIEnv* env = AttachCurrentThread();
                       Java_AwSiteVisitLogger_logVisit(env, site_hash);
                     },
                     site_hash));
}

}  // namespace

void AwContents::RenderFrameHostChanged(content::RenderFrameHost* old_host,
                                        content::RenderFrameHost* new_host) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (old_host || !new_host || new_host->GetParent() ||
      new_host->GetLifecycleState() !=
          content::RenderFrameHost::LifecycleState::kPrerendering) {
    return;
  }
  AwRenderProcessKeepAlive::MarkUnusedHostAsDefaultShardIfNeeded(
      new_host->GetProcess(),
      AwBrowserContext::FromWebContents(web_contents_.get())->has_shards());
}

void AwContents::PrimaryPageChanged(content::Page& page) {
  UpdateAwRenderProcessAssociation();
  // TODO(https://crbug.com/378601799): Consider allowing prerendered pages
  // triggered by the WebView prerender API to outlive PrimaryPageChanged. See
  // the issue for the context.
  prerender_infos_.clear();

  std::string scheme = page.GetMainDocument().GetLastCommittedURL().GetScheme();
  const url::Origin& origin = page.GetMainDocument().GetLastCommittedOrigin();
  std::string etld_plus1 =
      net::registry_controlled_domains::GetDomainAndRegistry(
          origin, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  if (scheme_ != scheme) {
    scheme_ = scheme;
    AwBrowserProcess::GetInstance()
        ->visibility_metrics_logger()
        ->ClientVisibilityChanged(this);
  }

  if (scheme == url::kHttpsScheme || scheme == url::kHttpScheme) {
    JNIEnv* env = AttachCurrentThread();
    ScopedJavaLocalRef<jobject> j_ref = java_ref_.get(env);
    if (j_ref) {
      uint32_t origin_hash = base::PersistentHash(origin.Serialize());
      uint32_t etld_plus1_hash = base::PersistentHash(etld_plus1);

      int64_t j_origin_hash = static_cast<int64_t>(origin_hash);
      int64_t j_etld_plus1_hash = static_cast<int64_t>(etld_plus1_hash);

      Java_AwContents_logOriginVisit(env, j_ref, j_origin_hash);

      LogSiteVisitOnBackgroundThread(j_etld_plus1_hash);
    }
  }

  // At this point, the current RenderFrameHost may or may not contain a
  // compositor. So compositor_ may be nullptr, in which case
  // BrowserViewRenderer::DidInitializeCompositor() callback is time when the
  // new compositor is constructed.
  browser_view_renderer_.SetActiveFrameSinkId(
      page.GetMainDocument().GetRenderWidgetHost()->GetFrameSinkId());
}

void AwContents::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // Record histogram when we detect same-page navigations and content
  // restriction is enabled for tracking purposes.
  if (base::FeatureList::IsEnabled(
          features::kWebViewContentRestrictionSupport) &&
      navigation_handle->IsSameDocument() && web_contents_) {
    auto* aw_browser_context =
        static_cast<AwBrowserContext*>(web_contents_->GetBrowserContext());
    if (aw_browser_context) {
      auto* crm_client =
          aw_browser_context->GetContentRestrictionManagerClient();
      if (crm_client && crm_client->IsContentRestrictionEnabled()) {
        base::UmaHistogramEnumeration(
            "Android.WebView.ContentRestriction."
            "RequestBypassedThrottleReason",
            ContentRestrictionRequestBypassedThrottleReason::
                kSamePageNavigation);
      }
    }
  }

  // If this request was blocked in any way, broadcast an error.
  net::Error error_code = navigation_handle->GetNetErrorCode();
  if (!net::IsRequestBlockedError(error_code) &&
      error_code != net::ERR_ABORTED) {
    return;
  }

  // We do not call OnReceivedError for requests that were blocked due to an
  // interstitial showing. OnReceivedError is handled directly by the blocking
  // page for interstitials.
  if (web_contents_) {
    // We can't be showing an interstitial if there is no web_contents.
    security_interstitials::SecurityInterstitialTabHelper*
        security_interstitial_tab_helper = security_interstitials::
            SecurityInterstitialTabHelper::FromWebContents(web_contents_.get());
    if (security_interstitial_tab_helper &&
        (security_interstitial_tab_helper->IsInterstitialPendingForNavigation(
             navigation_handle->GetNavigationId()) ||
         security_interstitial_tab_helper->IsDisplayingInterstitial())) {
      return;
    }
  }

  AwContentsClientBridge* client =
      AwContentsClientBridge::FromWebContents(web_contents_.get());
  if (!client) {
    return;
  }

  AwWebResourceRequest request(navigation_handle->GetURL().spec(),
                               navigation_handle->IsPost() ? "POST" : "GET",
                               navigation_handle->IsInPrimaryMainFrame(),
                               navigation_handle->HasUserGesture(),
                               net::HttpRequestHeaders());
  request.is_renderer_initiated = navigation_handle->IsRendererInitiated();
  client->OnReceivedError(request, error_code, false, false);
}

void AwContents::ReadyToCommitNavigation(
    content::NavigationHandle* navigation_handle) {
  // In Android WebView, mixed content auto-upgrade is determined by an
  // AwSetting. The result is computed and stored on WebPreferences. However on
  // other platforms this setting is determined on a per-navigation basis. Thus,
  // we need to propagate this information to the navigation.
  auto content_settings = blink::CreateDefaultRendererContentSettings();
  content_settings->allow_mixed_content = navigation_handle->GetWebContents()
                                              ->GetOrCreateWebPreferences()
                                              .allow_mixed_content_upgrades;
  navigation_handle->SetContentSettings(std::move(content_settings));

  // //content grants content: when a content:// page commits, but a file://
  // commit only grants file:. file:// pages can navigate to and embed
  // content:// URLs, so they need content: too. Error pages don't count as
  // local content. Use the net error code, because IsErrorPage() isn't set
  // until the navigation commits.
  const bool is_file_page_commit =
      navigation_handle->GetNetErrorCode() == net::OK &&
      navigation_handle->GetURL().SchemeIsFile();
  // This only grants permission to request content:// URLs. Commit checks are
  // separate and don't change.
  if (base::FeatureList::IsEnabled(
          features::kWebViewGrantContentSchemeOnDemand) &&
      is_file_page_commit) {
    content::ChildProcessSecurityPolicy::GetInstance()->GrantRequestScheme(
        navigation_handle->GetRenderFrameHost()
            ->GetProcess()
            ->GetDeprecatedID(),
        url::kContentScheme);
  }
}

void AwContents::RenderViewReady() {
  AwRenderProcess::SetRenderViewReady(
      web_contents_->GetPrimaryMainFrame()->GetProcess());
}

bool AwContents::CanShowInterstitial() {
  JNIEnv* env = AttachCurrentThread();
  const ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return false;
  }
  return Java_AwContents_canShowInterstitial(env, obj);
}

int AwContents::GetErrorUiType() {
  JNIEnv* env = AttachCurrentThread();
  const ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return false;
  }
  return Java_AwContents_getErrorUiType(env, obj);
}

VisibilityMetricsLogger::VisibilityInfo AwContents::GetVisibilityInfo() {
  return VisibilityMetricsLogger::VisibilityInfo{
      browser_view_renderer_.attached_to_window(),
      browser_view_renderer_.view_visible(),
      browser_view_renderer_.window_visible(),
      VisibilityMetricsLogger::SchemeStringToEnum(scheme_)};
}

void AwContents::RendererUnresponsive(
    content::RenderProcessHost* render_process_host) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  AwRenderProcess* aw_render_process =
      AwRenderProcess::GetInstanceForRenderProcessHost(render_process_host);
  Java_AwContents_onRendererUnresponsive(env, obj,
                                         aw_render_process->GetJavaObject());
}

void AwContents::RendererResponsive(
    content::RenderProcessHost* render_process_host) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return;
  }

  AwRenderProcess* aw_render_process =
      AwRenderProcess::GetInstanceForRenderProcessHost(render_process_host);
  Java_AwContents_onRendererResponsive(env, obj,
                                       aw_render_process->GetJavaObject());
}

AwContents::RenderProcessGoneResult AwContents::OnRenderProcessGone(
    int child_process_id,
    bool crashed) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> obj = java_ref_.get(env);
  if (!obj) {
    return RenderProcessGoneResult::kHandled;
  }

  bool result =
      Java_AwContents_onRenderProcessGone(env, obj, child_process_id, crashed);

  if (HasException(env)) {
    return RenderProcessGoneResult::kException;
  }

  return result ? RenderProcessGoneResult::kHandled
                : RenderProcessGoneResult::kUnhandled;
}

void AwContents::OnSafeBrowsingAllowListSet() {
  web_contents()->GetController().GetBackForwardCache().Flush(
      NotRestoredReason::kWebViewSafeBrowsingAllowlistChanged);
}
}  // namespace android_webview

DEFINE_JNI(AwContents)
DEFINE_JNI(AwSiteVisitLogger)
DEFINE_JNI(PersistentJavascriptInfo)
