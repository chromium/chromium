// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/tab_web_contents_delegate_android.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/content_uri_utils.h"
#include "base/android/jni_string.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/rand_util.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/javascript_dialog_interceptor.h"
#include "chrome/browser/android/customtabs/client_data_header_web_contents_observer.h"
#include "chrome/browser/android/devtools_manager_delegate_android.h"
#include "chrome/browser/android/framebust_intervention/framebust_blocked_delegate_android.h"
#include "chrome/browser/android/media/media_capture_devices_dispatcher_android.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/content_settings/request_desktop_site_web_contents_observer_android.h"
#include "chrome/browser/content_settings/sound_content_setting_observer.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/file_select_helper.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/history/history_tab_helper.h"
#include "chrome/browser/media/protected_media_identifier_permission_context.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/optimization_guide/optimization_guide_web_contents_observer.h"
#include "chrome/browser/page_load_metrics/page_load_metrics_initialize.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/navigation_observer/safe_browsing_navigation_observer_manager_factory.h"
#include "chrome/browser/safe_browsing/password_protection/chrome_password_reuse_detection_manager_client.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#include "chrome/browser/sessions/session_tab_helper_factory.h"
#include "chrome/browser/subresource_filter/chrome_content_subresource_filter_web_contents_helper_factory.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/blocked_content/chrome_popup_navigation_delegate.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/prefs/prefs_tab_helper.h"
#include "chrome/browser/vr/vr_tab_helper.h"
#include "chrome/browser/webapps/installable/installed_webapp_bridge.h"
#include "chrome/browser/webapps/installable/installed_webapp_geolocation_context.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/url_constants.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/content_autofill_driver_factory.h"
#include "components/blocked_content/popup_blocker.h"
#include "components/blocked_content/popup_tracker.h"
#include "components/browser_ui/util/android/url_constants.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/external_intents/android/external_intents_features.h"
#include "components/find_in_page/find_notification_details.h"
#include "components/find_in_page/find_tab_helper.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/infobar.h"
#include "components/javascript_dialogs/app_modal_dialog_manager.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/navigation_interception/intercept_navigation_delegate.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_manager.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/paint_preview/buildflags/buildflags.h"
#include "components/pdf/common/constants.h"
#include "components/safe_browsing/content/browser/navigation_observer/safe_browsing_navigation_observer.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/download_manager_delegate.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/initiator_navigation_state.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/common/content_features.h"
#include "media/mojo/mojom/media_types.mojom.h"
#include "net/base/filename_util.h"
#include "net/base/mime_util.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"
#include "skia/ext/region_ops.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "third_party/blink/public/mojom/frame/blocked_navigation_types.mojom.h"
#include "third_party/blink/public/mojom/input/pointer_lock_result.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "third_party/blink/public/mojom/picture_in_picture/picture_in_picture.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkRegion.h"
#include "ui/android/ui_android_features.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/android/rect_jni_conversion.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"
#if BUILDFLAG(ENABLE_PAINT_PREVIEW)
#include "components/paint_preview/browser/paint_preview_client.h"
#endif

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/tab_web_contents_delegate_jni/TabWebContentsDelegateAndroidImpl_jni.h"

using blink::mojom::FileChooserParams;
using content::WebContents;
using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace {

static ScopedJavaLocalRef<JWindowFeatures>
JNI_TabWebContentsDelegateAndroidImpl_CreateJavaWindowFeatures(
    JNIEnv* env,
    const blink::mojom::WindowFeatures& window_features) {
  return TabWebContentsDelegateAndroidImplJni::createWindowFeatures(
      env, window_features.bounds.x(), window_features.bounds.y(),
      window_features.bounds.width(), window_features.bounds.height(),
      window_features.has_x, window_features.has_y, window_features.has_width,
      window_features.has_height);
}

static ScopedJavaLocalRef<JPictureInPictureWindowOptions>
JNI_TabWebContentsDelegateAndroidImpl_CreateJavaPictureInPictureWindowOptions(
    JNIEnv* env,
    const display::Display& display,
    const blink::mojom::PictureInPictureWindowOptions& options) {
  gfx::Rect bounds =
      PictureInPictureWindowManager::GetInstance()
          ->CalculateInitialPictureInPictureWindowBounds(options, display);

  return TabWebContentsDelegateAndroidImplJni::
      createPictureInPictureWindowOptions(env, bounds,
                                          options.disallow_return_to_opener);
}

void ShowFramebustBlockMessageInternal(
    content::WebContents* web_contents,
    const GURL& url,
    const url::Origin& initiator_origin,
    scoped_refptr<content::InitiatorNavigationState>
        initiator_navigation_state) {
  blocked_content::FramebustBlockedMessageDelegate::CreateForWebContents(
      web_contents);
  blocked_content::FramebustBlockedMessageDelegate*
      framebust_blocked_message_delegate =
          blocked_content::FramebustBlockedMessageDelegate::FromWebContents(
              web_contents);
  framebust_blocked_message_delegate->ShowMessage(
      url, initiator_origin, std::move(initiator_navigation_state),
      HostContentSettingsMapFactory::GetForProfile(
          web_contents->GetBrowserContext()),
      base::NullCallback());
}

// Returns whether an active actor task should redirect a new-tab navigation
// from `rfh` into the same tab.
bool ShouldForceSameTabForActor(content::RenderFrameHost* rfh) {
  if (!rfh || !actor::HasActorTaskPreventingNewWebContents(rfh)) {
    return false;
  }

  // If the initiating frame is sandboxed and restricted from top-level
  // navigation, we cannot force a same-tab redirection as it would violate the
  // sandbox. Instead, allow the browser to safely open a new popup/tab (since
  // kPopups is allowed).
  if (rfh->IsSandboxed(network::mojom::WebSandboxFlags::kTopNavigation)) {
    return false;
  }
  return true;
}

constexpr char kPdfPageUrlPrefix[] = "chrome-native://pdf/link?url=";

// Returns the MIME type of the file selected in the file picker, which may be
// either a content URI or a regular file path.
std::string GetSelectedFileMimeType(const base::FilePath& file_path) {
  if (file_path.IsContentUri()) {
    return base::GetContentUriMimeType(file_path);
  }
  std::string mime_type;
  net::GetMimeTypeFromFile(file_path, &mime_type);
  return mime_type;
}

// Returns whether a PDF selected via the open file dialog should be shown in
// the inline PDF viewer. Respects the existing platform support and incognito
// checks.
bool ShouldOpenSelectedPdfInline(content::BrowserContext* browser_context) {
  content::DownloadManagerDelegate* delegate =
      browser_context->GetDownloadManagerDelegate();
  return delegate && delegate->ShouldOpenPdfInline();
}

class OpenFileSelectListener : public content::FileSelectListener {
 public:
  explicit OpenFileSelectListener(content::WebContents* web_contents)
      : web_contents_(web_contents->GetWeakPtr()) {}

  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {
    // The Ctrl+O shortcut requests Mode::kOpen, which never enables
    // multi-selection in the Android file picker, so only one file is expected.
    CHECK_LE(files.size(), 1u, base::NotFatalUntil::M161);

    if (!web_contents_ || files.empty() || !files[0]->is_native_file()) {
      return;
    }

    const base::FilePath& file_path = files[0]->get_native_file()->file_path;
    GURL url;
    if (file_path.IsContentUri()) {
      url = GURL(file_path.value());
    } else if (file_path.IsAbsolute()) {
      url = net::FilePathToFileURL(file_path);
    }
    if (!url.is_valid() ||
        (!url.SchemeIsFile() && !url.SchemeIs(url::kContentScheme))) {
      return;
    }

    if (!ShouldOpenSelectedPdfInline(web_contents_->GetBrowserContext())) {
      OnMimeTypeResolved(std::move(url), std::string());
      return;
    }

    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
        base::BindOnce(&GetSelectedFileMimeType, file_path),
        base::BindOnce(&OpenFileSelectListener::OnMimeTypeResolved,
                       base::WrapRefCounted(this), std::move(url)));
  }

  void OnMimeTypeResolved(GURL url, const std::string& mime_type) {
    // The WebContents may have been destroyed while resolving the MIME type.
    if (!web_contents_) {
      return;
    }

    // LoadURL() from C++ bypasses TabImpl#loadUrl(), which is where PDF
    // navigations are detected and the PDF native page is shown. When inline
    // PDF viewing is enabled, wrap the URL in a chrome-native://pdf/ URL so the
    // tab shows the PDF native page, mirroring PdfUtils#encodePdfPageUrl.
    // Otherwise, load the raw URL to keep the original behavior.
    if (url.is_valid() &&
        base::EqualsCaseInsensitiveASCII(mime_type, pdf::kPDFMimeType)) {
      url = GURL(base::StrCat(
          {kPdfPageUrlPrefix,
           base::EscapeQueryParamValue(url.spec(), /*use_plus=*/true)}));

      base::UmaHistogramBoolean("Android.Pdf.DownloadUrlEncoded",
                                url.is_valid());
    }

    if (url.is_valid()) {
      web_contents_->GetController().LoadURL(
          url, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
    }
  }

  void FileSelectionCanceled() override {}

 protected:
  ~OpenFileSelectListener() override = default;

 private:
  base::WeakPtr<content::WebContents> web_contents_;
};

// Marks a WebContents whose next `beforeunload` completion must not let Content
// close the page automatically. Keyed on the WebContents, so the mark dies with
// it and can never be observed by an unrelated later closure.
//
// A mark covers exactly one completion. A dispatch that completes consumes it
// in BeforeUnloadFired(); one that can no longer complete drops it here, when
// the primary page changes. TabAndroid drops it when the WebContents leaves
// its tab.
//
// A gone renderer is deliberately not one of those signals. It does not stop
// RenderFrameHostImpl's `beforeunload` timeout, so a completion still arrives
// roughly half a second later and must find the mark still here; without it
// Content would close a tab whose closure Java has already resolved. The
// reload that follows a crash changes the primary page, which both stops that
// timer and drops the mark.
//
// Compare ActorTabCloseSkipBeforeUnloadUserData, which tags a WebContents to
// skip the `beforeunload` prompt altogether.
class SuppressBeforeUnloadAutoCloseUserData
    : public content::WebContentsUserData<
          SuppressBeforeUnloadAutoCloseUserData>,
      public content::WebContentsObserver {
 public:
  ~SuppressBeforeUnloadAutoCloseUserData() override = default;

 private:
  explicit SuppressBeforeUnloadAutoCloseUserData(
      content::WebContents* web_contents)
      : content::WebContentsUserData<SuppressBeforeUnloadAutoCloseUserData>(
            *web_contents),
        content::WebContentsObserver(web_contents) {}

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override { DeleteSelf(); }

  // Deletes `this`, so nothing may touch the object afterwards.
  void DeleteSelf() { web_contents()->RemoveUserData(UserDataKey()); }

  friend WebContentsUserData;
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(SuppressBeforeUnloadAutoCloseUserData);

// Whether `web_contents` currently carries the mark. A null WebContents is
// never marked.
bool IsBeforeUnloadAutoCloseSuppressed(
    const content::WebContents* web_contents) {
  return web_contents &&
         SuppressBeforeUnloadAutoCloseUserData::FromWebContents(web_contents);
}

void OnMediaAccessPermissionResponse(
    base::WeakPtr<content::WebContents> web_contents,
    content::MediaResponseCallback callback,
    const blink::mojom::StreamDevicesSet& stream_devices_set,
    blink::mojom::MediaStreamRequestResult result,
    std::unique_ptr<content::MediaStreamUI> ui) {
  if (result == blink::mojom::MediaStreamRequestResult::OK &&
      (!web_contents ||
       media_capture_devices_dispatcher_android::IsMediaCaptureBlocked(
           web_contents.get()))) {
    if (web_contents) {
      media_capture_devices_dispatcher_android::NotifyStopped(
          web_contents.get());
    }
    std::move(callback).Run(
        blink::mojom::StreamDevicesSet(),
        blink::mojom::MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER,
        nullptr);
    return;
  }
  std::move(callback).Run(stream_devices_set, result, std::move(ui));
}

}  // anonymous namespace

namespace android {

TabWebContentsDelegateAndroid::TabWebContentsDelegateAndroid(
    JNIEnv* env,
    jni_zero::JavaRef<JTabWebContentsDelegateAndroidImpl> obj,
    content::WebContents* web_contents)
    : WebContentsDelegateAndroid(env, obj.As<JWebContentsDelegateAndroid>()),
      content::WebContentsObserver(web_contents) {
  // `web_contents` may be null if this delegate is being constructed before
  // any WebContents exists yet, to be attached to one later via SetDelegate().
  if (!web_contents) {
    return;
  }

  // FindTabHelper may already exist if this delegate is replacing an earlier
  // one on a WebContents that has already had its tab helpers attached (see
  // TabAndroid::UpdateDelegates()). In that case, register with it right
  // away: DidReceiveFindReply()'s lazy registration only works when this
  // observer is added before FindTabHelper's own, which holds for the usual
  // construction order (this delegate before AttachTabHelpers()) but not for
  // a later re-attachment.
  if (find_in_page::FindTabHelper* find_tab_helper =
          find_in_page::FindTabHelper::FromWebContents(web_contents)) {
    find_result_observations_.AddObservation(find_tab_helper);
  }
}

TabWebContentsDelegateAndroid::~TabWebContentsDelegateAndroid() = default;

// static
void TabWebContentsDelegateAndroid::SetSuppressBeforeUnloadAutoClose(
    content::WebContents* web_contents,
    bool suppress) {
  if (!web_contents) {
    return;
  }
  if (suppress) {
    SuppressBeforeUnloadAutoCloseUserData::CreateForWebContents(web_contents);
  } else {
    web_contents->RemoveUserData(
        SuppressBeforeUnloadAutoCloseUserData::UserDataKey());
  }
}

// static
bool TabWebContentsDelegateAndroid::
    ShouldSuppressBeforeUnloadAutoCloseForTesting(
        const content::WebContents* web_contents) {
  return IsBeforeUnloadAutoCloseSuppressed(web_contents);
}

void TabWebContentsDelegateAndroid::BeforeUnloadFired(
    content::WebContents* web_contents,
    bool proceed,
    bool* proceed_to_fire_unload) {
  // `*proceed_to_fire_unload` decides whether Content goes on to call
  // RenderFrameHostImpl::ClosePage(), which reaches CloseContents() and closes
  // the tab in the TabModel. The caller initialises it to false, so this method
  // must always answer; falling through without writing suppresses every
  // auto-close on Android.

  // A marked WebContents keeps its page open however `beforeunload` resolved,
  // because Java's TabRemover owns the closure and completes it once every tab
  // in the batch has answered. Desktop withholds the auto-close the same way
  // while UnloadController sequences a batch. Consuming the mark here is what
  // holds it to the single completion it was set for.
  if (IsBeforeUnloadAutoCloseSuppressed(web_contents)) {
    SetSuppressBeforeUnloadAutoClose(web_contents, /*suppress=*/false);
    *proceed_to_fire_unload = false;
  } else {
    // Otherwise the page closes only if the user agreed to leave. Android keeps
    // no state across the dispatch, so a false `proceed` needs no cleanup.
    *proceed_to_fire_unload = proceed;
  }

  // Java hears about every completion, marked or not, so that
  // TabObserver::onBeforeUnloadFired means what its name says. This is the
  // last statement of the method so that `*proceed_to_fire_unload` is already
  // written when Java runs. An observer must not destroy the Tab or its
  // WebContents before returning: Content keeps using this frame after this
  // method returns, in
  // RenderFrameHostImpl::ProcessBeforeUnloadCompletedFromFrame and in
  // RenderFrameHostManager::BeforeUnloadCompleted.
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return;
  }
  obj->onBeforeUnloadFired(env, proceed);
}

void TabWebContentsDelegateAndroid::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const FileChooserParams& params) {
  FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                   params);
}

bool TabWebContentsDelegateAndroid::ShouldFocusLocationBarByDefault(
    WebContents* source) {
  content::NavigationEntry* entry = source->GetController().GetActiveEntry();
  if (entry) {
    GURL url = entry->GetURL();
    GURL virtual_url = entry->GetVirtualURL();
    if ((url.SchemeIs(browser_ui::kChromeUINativeScheme) &&
         url.host() == chrome::kChromeUINewTabHost) ||
        (virtual_url.SchemeIs(browser_ui::kChromeUINativeScheme) &&
         virtual_url.host() == chrome::kChromeUINewTabHost)) {
      return true;
    }
  }
  return false;
}

void TabWebContentsDelegateAndroid::NavigationStateChanged(
    WebContents* source,
    content::InvalidateTypes changed_flags) {
  if ((changed_flags & content::INVALIDATE_TYPE_TAB) &&
      media_capture_devices_dispatcher_android::IsMediaCaptureBlocked(source)) {
    // Post asynchronously so stopping capture does not re-enter
    // MediaStreamCaptureIndicator while it is notifying navigation state.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<content::WebContents> weak_source) {
              if (weak_source && media_capture_devices_dispatcher_android::
                                     IsMediaCaptureBlocked(weak_source.get())) {
                media_capture_devices_dispatcher_android::NotifyStopped(
                    weak_source.get());
              }
            },
            source->GetWeakPtr()));
  }
  if (base::FeatureList::IsEnabled(
          chrome::android::kDeferNavigationStateChanged)) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &TabWebContentsDelegateAndroid::NavigationStateChangedDeferred,
            weak_ptr_factory_.GetWeakPtr(), source, changed_flags));
    return;
  }
  NavigationStateChangedDeferred(source, changed_flags);
}

void TabWebContentsDelegateAndroid::NavigationStateChangedDeferred(
    WebContents* source,
    content::InvalidateTypes changed_flags) {
  WebContentsDelegateAndroid::NavigationStateChanged(source, changed_flags);
}

void TabWebContentsDelegateAndroid::FindMatchRectsReply(
    WebContents* web_contents,
    int version,
    const std::vector<gfx::RectF>& rects,
    const gfx::RectF& active_rect) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return;
  }

  obj->onFindMatchRectsAvailable(env, version, rects, active_rect);
}

// TODO(b/420669167): Remove this once actor tasks don't need to suppress new
// tabs on Android.
bool TabWebContentsDelegateAndroid::IsWebContentsCreationOverridden(
    content::RenderFrameHost* opener,
    content::SiteInstance* source_site_instance,
    content::mojom::WindowContainerType window_container_type,
    const GURL& opener_url,
    const std::string& frame_name,
    const GURL& target_url) {
  if (ShouldForceSameTabForActor(opener)) {
    // If an ExecutionEngine is acting on the opener, prevent it from creating a
    // new WebContents. We'll instead force the navigation to happen in the same
    // tab. Note, we do this even if the task isn't active (e.g. paused) so that
    // a user action on behalf of the actor has the same behavior since the
    // resumed task will still be fixed to the tab.
    return true;
  }

  return WebContentsDelegateAndroid::IsWebContentsCreationOverridden(
      opener, source_site_instance, window_container_type, opener_url,
      frame_name, target_url);
}

// TODO(b/420669167): Remove this once actor tasks don't need to suppress new
// tabs on Android.
content::WebContents* TabWebContentsDelegateAndroid::CreateCustomWebContents(
    content::RenderFrameHost* opener,
    content::SiteInstance* source_site_instance,
    bool is_new_browsing_instance,
    const GURL& opener_url,
    const std::string& frame_name,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    const content::StoragePartitionConfig& partition_config,
    content::SessionStorageNamespaceHandle* session_storage_namespace) {
  if (ShouldForceSameTabForActor(opener)) {
    // If an ExecutionEngine is acting on the opener, we force the navigation
    // to happen in the same tab.
    content::NavigationController::LoadURLParams params(target_url);
    params.initiator_frame_token = opener->GetFrameToken();
    params.initiator_process_id = opener->GetProcess()->GetID();
    params.initiator_origin = opener->GetLastCommittedOrigin();
    params.source_site_instance = source_site_instance;
    params.transition_type = ui::PAGE_TRANSITION_LINK;
    params.is_renderer_initiated = true;
    auto* opener_contents = content::WebContents::FromRenderFrameHost(opener);
    opener_contents->GetController().LoadURLWithParams(params);
    VLOG(1) << "Actor treated window open as same tab navigation. "
            << target_url;
    return nullptr;
  }

  return WebContentsDelegateAndroid::CreateCustomWebContents(
      opener, source_site_instance, is_new_browsing_instance, opener_url,
      frame_name, target_url, disposition, window_features, partition_config,
      session_storage_namespace);
}

content::JavaScriptDialogManager*
TabWebContentsDelegateAndroid::GetJavaScriptDialogManager(WebContents* source) {
  if (content::JavaScriptDialogManager* interceptor =
          actor::JavaScriptDialogInterceptor::MaybeGetForWebContents(source)) {
    return interceptor;
  }
  if (TabAndroid* tab = TabAndroid::FromWebContents(source);
      tab && tab->IsOffscreenRendering()) {
    return nullptr;
  }
  return javascript_dialogs::TabModalDialogManager::FromWebContents(source);
}

void TabWebContentsDelegateAndroid::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  if (!web_contents ||
      media_capture_devices_dispatcher_android::IsMediaCaptureBlocked(
          web_contents)) {
    std::move(callback).Run(
        blink::mojom::StreamDevicesSet(),
        blink::mojom::MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER,
        nullptr);
    return;
  }
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request,
      base::BindOnce(&OnMediaAccessPermissionResponse,
                     web_contents->GetWeakPtr(), std::move(callback)),
      nullptr);
}

bool TabWebContentsDelegateAndroid::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  if (media_capture_devices_dispatcher_android::IsMediaCaptureBlocked(
          content::WebContents::FromRenderFrameHost(render_frame_host))) {
    return false;
  }
  return MediaCaptureDevicesDispatcher::GetInstance()
      ->CheckMediaAccessPermission(render_frame_host, security_origin, type);
}

void TabWebContentsDelegateAndroid::SetOverlayMode(bool use_overlay_mode) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return;
  }

  obj->setOverlayMode(env, use_overlay_mode);
}

WebContents* TabWebContentsDelegateAndroid::OpenURLFromTab(
    WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  // If `source` is a DevTools frontend (`AsDevToolsWindow` is non-null),
  // let `DevToolsWindow` handle external navigations so they open in the
  // inspected tab rather than navigating the DevTools frontend itself.
  if (DevToolsWindow* window = DevToolsWindow::AsDevToolsWindow(source)) {
    return window->OpenURLFromTab(source, params,
                                  std::move(navigation_handle_callback));
  }

  ui::mojom::WindowOpenDisposition disposition = params.disposition;
  if (!source ||
      (disposition != ui::mojom::WindowOpenDisposition::kCurrentTab &&
       disposition != ui::mojom::WindowOpenDisposition::kNewForegroundTab &&
       disposition != ui::mojom::WindowOpenDisposition::kNewBackgroundTab &&
       disposition != ui::mojom::WindowOpenDisposition::kOffTheRecord &&
       disposition != ui::mojom::WindowOpenDisposition::kNewPopup &&
       disposition != ui::mojom::WindowOpenDisposition::kNewWindow)) {
    // We can't handle this here.  Give the parent a chance.
    return WebContentsDelegateAndroid::OpenURLFromTab(
        source, params, std::move(navigation_handle_callback));
  }

  Profile* profile = Profile::FromBrowserContext(source->GetBrowserContext());
  NavigateParams nav_params(profile, params.url, params.transition);
  nav_params.FillNavigateParamsFromOpenURLParams(params);
  nav_params.source_contents = source;
  nav_params.window_action = NavigateParams::WindowAction::kShowWindow;
  auto popup_delegate =
      std::make_unique<ChromePopupNavigationDelegate>(std::move(nav_params));
  if (blocked_content::ConsiderForPopupBlocking(params.disposition)) {
    popup_delegate.reset(static_cast<ChromePopupNavigationDelegate*>(
        blocked_content::MaybeBlockPopup(
            source, nullptr, std::move(popup_delegate), &params,
            blink::mojom::WindowFeatures(),
            HostContentSettingsMapFactory::GetForProfile(
                source->GetBrowserContext()))
            .release()));
    if (!popup_delegate) {
      return nullptr;
    }
  }

  if (disposition != ui::mojom::WindowOpenDisposition::kCurrentTab &&
      params.is_renderer_initiated) {
    // Do not fall back to `source->GetPrimaryMainFrame()`: a detached or
    // unknown subframe must not bypass `kTopNavigation` sandboxing.
    content::RenderFrameHost* source_rfh = content::RenderFrameHost::FromID(
        params.source_render_process_id, params.source_render_frame_id);
    if (ShouldForceSameTabForActor(source_rfh)) {
      content::OpenURLParams updated_params(params);
      updated_params.disposition =
          ui::mojom::WindowOpenDisposition::kCurrentTab;
      // Clear `frame_tree_node_id` so a subframe navigation redirects the main
      // tab, matching `CreateCustomWebContents`, and ensure it pushes a new
      // history entry rather than replacing the current one.
      updated_params.frame_tree_node_id = content::FrameTreeNodeId();
      updated_params.should_replace_current_entry = false;
      return WebContentsDelegateAndroid::OpenURLFromTab(
          source, updated_params, std::move(navigation_handle_callback));
    }
  }

  if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    // Ask the parent to handle in-place opening.
    return WebContentsDelegateAndroid::OpenURLFromTab(
        source, params, std::move(navigation_handle_callback));
  }

  popup_delegate->nav_params()->opened_by_another_window = true;
  TabModelList::HandlePopupNavigation(popup_delegate->nav_params());
  return nullptr;
}

bool TabWebContentsDelegateAndroid::ShouldResumeRequestsForCreatedWindow() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return true;
  }

  return obj->shouldResumeRequestsForCreatedWindow(env);
}

bool TabWebContentsDelegateAndroid::ShouldAllowRunningInsecureContent(
    content::WebContents* web_contents,
    bool allowed_per_prefs,
    const url::Origin& origin,
    const GURL& resource_url) {
  if (allowed_per_prefs) {
    return true;
  }
  if (!web_contents) {
    return false;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return false;
  }
  HostContentSettingsMap* content_settings =
      HostContentSettingsMapFactory::GetForProfile(profile);
  if (!content_settings) {
    return false;
  }
  return content_settings->GetContentSetting(
             web_contents->GetLastCommittedURL(), GURL(),
             ContentSettingsType::MIXEDSCRIPT) == CONTENT_SETTING_ALLOW;
}

WebContents* TabWebContentsDelegateAndroid::AddNewContents(
    WebContents* source,
    std::unique_ptr<WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  // No code for this yet.
  CHECK_NE(disposition, ui::mojom::WindowOpenDisposition::kSaveToDisk,
           base::NotFatalUntil::M161);
  // Can't create a new contents for the current tab - invalid case.
  CHECK_NE(disposition, ui::mojom::WindowOpenDisposition::kCurrentTab,
           base::NotFatalUntil::M161);

  if (disposition == ui::mojom::WindowOpenDisposition::kNewPictureInPicture) {
    if (!source || PictureInPictureWindowManager::IsChildWebContents(source) ||
        !PictureInPictureWindowManager::IsSupportedForDocumentPictureInPicture(
            source->GetLastCommittedURL())) {
      if (was_blocked) {
        *was_blocked = true;
      }
      return nullptr;
    }
  }

  // At this point the |new_contents| is beyond the popup blocker, but we use
  // the same logic for determining if the popup tracker needs to be attached.
  if (source && blocked_content::ConsiderForPopupBlocking(disposition)) {
    blocked_content::PopupTracker::CreateForWebContents(new_contents.get(),
                                                        source, disposition);
  }

  // Add the CCT header observer if it was present on the source contents.
  if (source) {
    auto* source_observer =
        customtabs::ClientDataHeaderWebContentsObserver::FromWebContents(
            source);
    if (source_observer) {
      customtabs::ClientDataHeaderWebContentsObserver::CreateForWebContents(
          new_contents.get());
      customtabs::ClientDataHeaderWebContentsObserver::FromWebContents(
          new_contents.get())
          ->SetHeader(source_observer->header());
    }
  }

  CreateSessionServiceTabHelper(new_contents.get());
  CreateSubresourceFilterWebContentsHelper(new_contents.get());
  content_settings::PageSpecificContentSettings::CreateForWebContents(
      new_contents.get(), std::make_unique<PageSpecificContentSettingsDelegate>(
                              new_contents.get()));
  Profile* profile =
      Profile::FromBrowserContext(new_contents->GetBrowserContext());
  if (!profile->IsOffTheRecord()) {
    HistoryTabHelper::GetOrCreateForWebContents(new_contents.get());
  }
  if (optimization_guide::features::IsOptimizationHintsEnabled()) {
    OptimizationGuideWebContentsObserver::CreateForWebContents(
        new_contents.get());
  }
  InitializePageLoadMetricsForWebContents(new_contents.get());
  RequestDesktopSiteWebContentsObserverAndroid::CreateForWebContents(
      new_contents.get());

  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  bool handled = false;
  if (!obj.is_null()) {
    ScopedJavaLocalRef<JWindowFeatures> jwindow_features =
        JNI_TabWebContentsDelegateAndroidImpl_CreateJavaWindowFeatures(
            env, window_features);

    ScopedJavaLocalRef<JPictureInPictureWindowOptions>
        jpicture_in_picture_options;
    if (new_contents->GetPictureInPictureOptions().has_value()) {
      const display::Screen* screen = display::Screen::Get();
      const display::Display display =
          screen->GetDisplayNearestWindow(source->GetTopLevelNativeWindow());

      jpicture_in_picture_options =
          JNI_TabWebContentsDelegateAndroidImpl_CreateJavaPictureInPictureWindowOptions(
              env, display, new_contents->GetPictureInPictureOptions().value());
    }

    handled =
        obj->addNewContents(env, source, new_contents.get(), target_url,
                            static_cast<int32_t>(disposition), jwindow_features,
                            user_gesture, jpicture_in_picture_options);
  }

  if (was_blocked) {
    *was_blocked = !handled;
  }

  // When handled is |true|, ownership has been passed to java, which in turn
  // creates a new TabAndroid instance to own the WebContents.
  if (handled) {
    if (source &&
        DevToolsManagerDelegateAndroid::IsCreatedByDevTools(*source) &&
        !DevToolsManagerDelegateAndroid::IsCreatedByDevTools(*new_contents)) {
      DevToolsManagerDelegateAndroid::MarkCreatedByDevTools(*new_contents);
    }
    if (disposition == ui::mojom::WindowOpenDisposition::kNewPictureInPicture) {
      // For Document PiP, immediately enter PiP mode on the native side so that
      // we start observing the opener for navigations immediately.
      PictureInPictureWindowManager::GetInstance()
          ->EnterDocumentPictureInPicture(source, new_contents.get());
    }
    return new_contents.release();
  }

  return nullptr;
}

void TabWebContentsDelegateAndroid::OnDidBlockNavigation(
    content::WebContents* web_contents,
    const GURL& blocked_url,
    const GURL& initiator_url,
    const url::Origin& initiator_origin,
    scoped_refptr<content::InitiatorNavigationState> initiator_navigation_state,
    blink::mojom::NavigationBlockedReason reason) {
  ShowFramebustBlockMessageInternal(web_contents, blocked_url, initiator_origin,
                                    std::move(initiator_navigation_state));
}

void TabWebContentsDelegateAndroid::UpdateUserGestureCarryoverInfo(
    content::WebContents* web_contents) {
  auto* intercept_navigation_delegate =
      navigation_interception::InterceptNavigationDelegate::Get(web_contents);
  if (intercept_navigation_delegate) {
    intercept_navigation_delegate->OnResourceRequestWithGesture();
  }
}

content::PictureInPictureResult
TabWebContentsDelegateAndroid::EnterPictureInPicture(
    content::WebContents* web_contents) {
  return PictureInPictureWindowManager::GetInstance()
      ->EnterVideoPictureInPicture(web_contents);
}

void TabWebContentsDelegateAndroid::ExitPictureInPicture() {
  PictureInPictureWindowManager::GetInstance()->ExitPictureInPicture();
}

bool TabWebContentsDelegateAndroid::IsBackForwardCacheSupported(
    content::WebContents& web_contents) {
  return true;
}

content::PreloadingEligibility
TabWebContentsDelegateAndroid::IsPrerender2Supported(
    content::WebContents& web_contents,
    content::PreloadingTriggerType trigger_type) {
  Profile* profile =
      Profile::FromBrowserContext(web_contents.GetBrowserContext());
  return prefetch::IsSomePreloadingEnabled(*profile->GetPrefs());
}

device::mojom::GeolocationContext*
TabWebContentsDelegateAndroid::GetInstalledWebappGeolocationContext() {
  if (!IsInstalledWebappDelegateGeolocation()) {
    return nullptr;
  }

  if (!installed_webapp_geolocation_context_) {
    installed_webapp_geolocation_context_ =
        std::make_unique<InstalledWebappGeolocationContext>();
  }
  return installed_webapp_geolocation_context_.get();
}

#if BUILDFLAG(ENABLE_PAINT_PREVIEW)
void TabWebContentsDelegateAndroid::CapturePaintPreviewOfSubframe(
    content::WebContents* web_contents,
    const gfx::Rect& rect,
    const base::UnguessableToken& guid,
    content::RenderFrameHost* render_frame_host) {
  auto* client =
      paint_preview::PaintPreviewClient::FromWebContents(web_contents);
  if (client) {
    client->CaptureSubframePaintPreview(guid, rect, render_frame_host);
  }
}
#endif

void TabWebContentsDelegateAndroid::OnFindResultAvailable(
    WebContents* web_contents) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return;
  }

  const find_in_page::FindNotificationDetails& find_result =
      find_in_page::FindTabHelper::FromWebContents(web_contents)->find_result();

  obj->onFindResultAvailable(
      env, find_result.number_of_matches(), find_result.selection_rect(),
      find_result.active_match_ordinal(), find_result.final_update());
}

void TabWebContentsDelegateAndroid::OnFindTabHelperDestroyed(
    find_in_page::FindTabHelper* helper) {
  find_result_observations_.RemoveObservation(helper);
}

void TabWebContentsDelegateAndroid::DidReceiveFindReply(
    int request_id,
    int number_of_matches,
    const gfx::Rect& selection_rect,
    int active_match_ordinal,
    bool final_update) {
  // FindTabHelper itself now handles the reply; this just lazily starts
  // observing it for the higher-level OnFindResultAvailable() notification.
  find_in_page::FindTabHelper* find_tab_helper =
      find_in_page::FindTabHelper::FromWebContents(web_contents());
  if (!find_result_observations_.IsObservingSource(find_tab_helper)) {
    find_result_observations_.AddObservation(find_tab_helper);
  }
}

bool TabWebContentsDelegateAndroid::ShouldEnableEmbeddedMediaExperience()
    const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return false;
  }
  return obj->shouldEnableEmbeddedMediaExperience(env);
}

bool TabWebContentsDelegateAndroid::IsDocumentPictureInPictureBlockedBySystem()
    const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return false;
  }

  return obj->isDocumentPictureInPictureBlockedBySystem(env);
}

bool TabWebContentsDelegateAndroid::IsPictureInPictureEnabled() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return false;
  }
  return obj->isPictureInPictureEnabled(env);
}

bool TabWebContentsDelegateAndroid::CanShowAppBanners() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return false;
  }
  return obj->canShowAppBanners(env);
}

const GURL TabWebContentsDelegateAndroid::GetManifestScope() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return GURL();
  }
  return GURL(obj->getManifestScope(env));
}

bool TabWebContentsDelegateAndroid::IsCustomTab() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return false;
  }
  return obj->isCustomTab(env);
}

bool TabWebContentsDelegateAndroid::IsInstalledWebappDelegateGeolocation()
    const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return false;
  }
  return obj->isInstalledWebappDelegateGeolocation(env);
}

bool TabWebContentsDelegateAndroid::IsModalContextMenu() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return true;
  }
  return obj->isModalContextMenu(env);
}

bool TabWebContentsDelegateAndroid::IsDynamicSafeAreaInsetsEnabled() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return false;
  }
  return obj->isDynamicSafeAreaInsetsEnabled(env);
}

content::KeyboardEventProcessingResult
TabWebContentsDelegateAndroid::PreHandleKeyboardEvent(
    WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (event.windows_key_code == ui::VKEY_ESCAPE &&
      (!base::FeatureList::IsEnabled(ui::kAndroidUnifiedKeyboardShortcuts) ||
       event.os_event.is_null())) {
    JNIEnv* env = AttachCurrentThread();
    ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
        GetJavaDelegateImpl(env);

    if (!obj.is_null() &&
        obj->preHandleKeyboardEvent(env, reinterpret_cast<intptr_t>(&event))) {
      return content::KeyboardEventProcessingResult::HANDLED;
    }
  }

  return WebContentsDelegateAndroid::PreHandleKeyboardEvent(source, event);
}

void TabWebContentsDelegateAndroid::RequestPointerLock(
    WebContents* web_contents,
    bool user_gesture,
    bool last_unlocked_by_target) {
  if (!base::FeatureList::IsEnabled(blink::features::kPointerLockOnAndroid)) {
    WebContentsDelegateAndroid::RequestPointerLock(web_contents, user_gesture,
                                                   last_unlocked_by_target);
    return;
  }

  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return;
  }

  obj->requestPointerLock(env, web_contents, user_gesture,
                          last_unlocked_by_target);
}

void TabWebContentsDelegateAndroid::LostPointerLock() {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return;
  }

  obj->lostPointerLock(env);
}

void TabWebContentsDelegateAndroid::DraggableRegionsChanged(
    const std::vector<blink::mojom::DraggableRegionPtr>& regions,
    WebContents* contents) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return;
  }

  // See AppBrowserController::DraggableRegionsChanged in
  // chrome/browser/ui/web_applications/app_browser_controller.cc.
  // This is inverted from that logic. On most OSes, we're doing a hit test to
  // determine whether we should allow a region to be dragged. On android, we
  // need to provide a list of *undraggable* Rects.
  float dip_scale = contents->GetNativeView()->GetDipScale();
  const gfx::Rect& wco_rect = contents->GetWindowsControlsOverlayRect();
  // That is the overlay rect plus every rect the page reported, minus what
  // the page left draggable.
  auto to_pixels = [dip_scale](const gfx::Rect& rect) {
    return SkIRect::MakeLTRB(static_cast<int>(rect.x() * dip_scale),
                             static_cast<int>(rect.y() * dip_scale),
                             static_cast<int>(rect.right() * dip_scale),
                             static_cast<int>(rect.bottom() * dip_scale));
  };
  std::vector<SkIRect> covered_rects;
  std::vector<skia::RegionRectOp> ops;
  covered_rects.reserve(regions.size() + 1);
  ops.reserve(regions.size());
  covered_rects.push_back(to_pixels(wco_rect));
  for (const auto& region : regions) {
    covered_rects.push_back(to_pixels(region->bounds));
    ops.push_back({covered_rects.back(), !region->draggable});
  }
  SkRegion sk_region;
  sk_region.setRects(covered_rects);
  sk_region.op(skia::RegionFromRectOps(ops), SkRegion::kDifference_Op);

  std::vector<gfx::Rect> non_draggable_rects;
  for (SkRegion::Iterator i(sk_region); !i.done(); i.next()) {
    non_draggable_rects.push_back(gfx::SkIRectToRect(i.rect()));
  }

  obj->nonDraggableRegionsChanged(env, non_draggable_rects);
}

bool TabWebContentsDelegateAndroid::IsImmersivePlaybackEnabled() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl> obj =
      GetJavaDelegateImpl(env);
  if (obj.is_null()) {
    return false;
  }
  return obj->isImmersivePlaybackEnabled(env);
}

ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl>
TabWebContentsDelegateAndroid::GetJavaDelegateImpl(JNIEnv* env) const {
  // The constructor only accepts a `TabWebContentsDelegateAndroidImpl`;
  // JNI mirror types have a flat hierarchy.
  return GetJavaDelegate(env).As<JTabWebContentsDelegateAndroidImpl>();
}

}  // namespace android

static void JNI_TabWebContentsDelegateAndroidImpl_OnRendererUnresponsive(
    content::WebContents* web_contents) {
  // Rate limit the number of stack dumps so we don't overwhelm our crash
  // reports.
  if (web_contents && web_contents->GetPrimaryMainFrame() &&
      web_contents->GetPrimaryMainFrame()->GetProcess() &&
      base::RandDouble() < 0.01) {
    web_contents->GetPrimaryMainFrame()->GetProcess()->DumpProcessStack();
  }
}

static void JNI_TabWebContentsDelegateAndroidImpl_OpenFile(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }

  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  if (!rfh) {
    return;
  }

  blink::mojom::FileChooserParams params;
  params.mode = blink::mojom::FileChooserParams::Mode::kOpen;

  auto listener = base::MakeRefCounted<OpenFileSelectListener>(web_contents);
  if (auto* delegate = web_contents->GetDelegate()) {
    delegate->RunFileChooser(rfh, std::move(listener), params);
  }
}

static void
JNI_TabWebContentsDelegateAndroidImpl_SetSuppressBeforeUnloadAutoClose(
    content::WebContents* web_contents,
    bool suppress) {
  android::TabWebContentsDelegateAndroid::SetSuppressBeforeUnloadAutoClose(
      web_contents, suppress);
}

DEFINE_JNI(TabWebContentsDelegateAndroidImpl)
