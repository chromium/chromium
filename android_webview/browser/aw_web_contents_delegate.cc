// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_web_contents_delegate.h"

#include <optional>
#include <string_view>
#include <utility>

#include "android_webview/browser/aw_browser_context.h"
#include "android_webview/browser/aw_contents.h"
#include "android_webview/browser/aw_contents_io_thread_client.h"
#include "android_webview/browser/aw_javascript_dialog_manager.h"
#include "android_webview/browser/aw_media_capture_controller.h"
#include "android_webview/browser/aw_permission_manager.h"
#include "android_webview/browser/permission/media_access_permission_request.h"
#include "android_webview/browser/permission/permission_request_handler.h"
#include "android_webview/common/aw_features.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "components/navigation_interception/intercept_navigation_delegate.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/permission_controller_delegate.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/filename_util.h"
#include "net/base/is_potentially_trustworthy.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwWebContentsDelegate_jni.h"

using blink::mojom::FileChooserFileInfo;
using blink::mojom::FileChooserFileInfoPtr;
using blink::mojom::FileChooserParams;
using content::GlobalRenderFrameHostId;
using content::WebContents;
using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace android_webview {

namespace {

bool IsMediaAccessOriginPotentiallyTrustworthy(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& requesting_origin) {
  if (!render_frame_host ||
      !net::IsOriginPotentiallyTrustworthy(requesting_origin)) {
    return false;
  }
  for (content::RenderFrameHost* frame = render_frame_host; frame;
       frame = frame->GetParentOrOuterDocument()) {
    if (!net::IsOriginPotentiallyTrustworthy(frame->GetLastCommittedOrigin())) {
      return false;
    }
  }
  return true;
}

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(WebViewMediaAccessPermissionsPolicyResult)
enum class WebViewMediaAccessPermissionsPolicyResult {
  kAllowed = 0,
  kBlockedAll = 1,
  kBlockedPartial = 2,
  kMissingRenderFrameHost = 3,
  kMaxValue = kMissingRenderFrameHost,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:WebViewMediaAccessPermissionsPolicyResult)

bool IsMediaAccessAllowedByPermissionsPolicy(
    content::RenderFrameHost* render_frame_host,
    blink::mojom::MediaStreamType type) {
  if (!render_frame_host) {
    return false;
  }
  switch (type) {
    case blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE:
      return render_frame_host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kMicrophone);
    case blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE:
      return render_frame_host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kCamera);
    default:
      return true;
  }
}

}  // namespace

AwWebContentsDelegate::AwWebContentsDelegate(
    JNIEnv* env,
    jni_zero::JavaRef<JAwWebContentsDelegate> obj)
    // JNI mirror types have a flat hierarchy, and AwWebContentsDelegate extends
    // WebContentsDelegateAndroid.
    : WebContentsDelegateAndroid(env, obj.As<JWebContentsDelegateAndroid>()) {}

AwWebContentsDelegate::~AwWebContentsDelegate() = default;

void AwWebContentsDelegate::RendererUnresponsive(
    content::WebContents* source,
    content::RenderWidgetHost* render_widget_host,
    base::RepeatingClosure hang_monitor_restarter) {
  AwContents* aw_contents = AwContents::FromWebContents(source);
  if (!aw_contents)
    return;

  content::RenderProcessHost* render_process_host =
      render_widget_host->GetProcess();
  if (render_process_host->IsInitializedAndNotDead()) {
    aw_contents->RendererUnresponsive(render_widget_host->GetProcess());
    hang_monitor_restarter.Run();
  }
}

void AwWebContentsDelegate::RendererResponsive(
    content::WebContents* source,
    content::RenderWidgetHost* render_widget_host) {
  AwContents* aw_contents = AwContents::FromWebContents(source);
  if (!aw_contents)
    return;

  content::RenderProcessHost* render_process_host =
      render_widget_host->GetProcess();
  if (render_process_host->IsInitializedAndNotDead()) {
    aw_contents->RendererResponsive(render_widget_host->GetProcess());
  }
}

content::JavaScriptDialogManager*
AwWebContentsDelegate::GetJavaScriptDialogManager(WebContents* source) {
  static base::NoDestructor<AwJavaScriptDialogManager>
      javascript_dialog_manager;
  return javascript_dialog_manager.get();
}

void AwWebContentsDelegate::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const FileChooserParams& params) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JAwWebContentsDelegate> java_delegate =
      GetJavaDelegate(env).As<JAwWebContentsDelegate>();
  if (!java_delegate.obj()) {
    listener->FileSelectionCanceled();
    return;
  }

  // Only allow Open, OpenMultiple and UploadFolder for pre-FSA code.
  if (!base::FeatureList::IsEnabled(features::kWebViewFileSystemAccess) &&
      params.mode != FileChooserParams::Mode::kOpen &&
      params.mode != FileChooserParams::Mode::kOpenMultiple &&
      params.mode != FileChooserParams::Mode::kUploadFolder) {
    listener->FileSelectionCanceled();
    return;
  }
  DCHECK(!file_select_listener_)
      << "Multiple concurrent FileChooser requests are not supported.";
  file_select_listener_ = std::move(listener);
  // WebChromeClient.FileChooserParams exposes null rather than empty strings
  // for an unset title or filename hint.
  java_delegate->runFileChooser(
      env, render_frame_host->GetProcess()->GetDeprecatedID(),
      render_frame_host->GetRoutingID(), params.mode, params.open_writable,
      base::JoinString(params.accept_types, u","),
      params.title.empty() ? std::nullopt
                           : std::optional<std::u16string_view>(params.title),
      params.default_file_name.empty()
          ? std::nullopt
          : std::optional<std::string_view>(params.default_file_name.value()),
      params.use_media_capture);
}

bool AwWebContentsDelegate::UseFileChooserForFileSystemAccess() const {
  return true;
}

WebContents* AwWebContentsDelegate::AddNewContents(
    WebContents* source,
    std::unique_ptr<WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  JNIEnv* env = AttachCurrentThread();

  bool is_dialog = disposition == ui::mojom::WindowOpenDisposition::kNewPopup;
  ScopedJavaLocalRef<JAwWebContentsDelegate> java_delegate =
      GetJavaDelegate(env).As<JAwWebContentsDelegate>();
  bool create_popup = false;
  // Guard against pre-existing re-entrancy where the embedder destroys
  // `source` synchronously during the `onCreateWindow()` JNI callback.
  base::WeakPtr<WebContents> weak_source =
      source ? source->GetWeakPtr() : nullptr;

  if (java_delegate.obj()) {
    create_popup = java_delegate->addNewContents(env, is_dialog, user_gesture);
  }

  AwContents* source_aw_contents =
      weak_source ? AwContents::FromWebContents(weak_source.get()) : nullptr;
  if (!source_aw_contents) {
    create_popup = false;
  } else if (create_popup &&
             source_aw_contents->HasPendingWebContentsForPopup()) {
    // TODO(crbug.com/593430497): Support holding multiple pop up window
    // requests.
    LOG(WARNING) << "Blocking popup window creation as an outstanding "
                 << "popup window is still pending.";
    create_popup = false;
  }

  if (create_popup) {
    // The embedder would like to display the popup and we will receive
    // a callback from them later with an AwContents to use to display
    // it. The source AwContents takes ownership of the new WebContents
    // until then, and when the callback is made we will swap the
    // WebContents out into the new AwContents.
    WebContents* raw_new_contents = new_contents.get();
    source_aw_contents->SetPendingWebContentsForPopup(std::move(new_contents));
    // Hide the WebContents for the pop up now, we will show it again
    // when the user calls us back with an AwContents to use to show it.
    raw_new_contents->WasHidden();
  } else if (!base::FeatureList::IsEnabled(
                 features::kWebViewSynchronouslyDeleteRejectedPopups)) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(new_contents));
  }
  // Otherwise, if the popup was rejected or another popup is already pending,
  // `new_contents` is destroyed synchronously when it goes out of scope.

  if (was_blocked) {
    *was_blocked = !create_popup;
  }
  return nullptr;
}

void AwWebContentsDelegate::SetContentsBounds(content::WebContents* source,
                                              const gfx::Rect& bounds) {
  // Do nothing.
}

void AwWebContentsDelegate::NavigationStateChanged(
    content::WebContents* source,
    content::InvalidateTypes changed_flags) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JAwWebContentsDelegate> java_delegate =
      GetJavaDelegate(env).As<JAwWebContentsDelegate>();
  if (java_delegate.obj()) {
    java_delegate->navigationStateChanged(env, changed_flags);
  }
}

// Notifies the delegate about the creation of a new WebContents. This
// typically happens when popups are created.
void AwWebContentsDelegate::WebContentsCreated(
    WebContents* source_contents,
    const GlobalRenderFrameHostId& opener_id,
    const std::string& frame_name,
    const GURL& target_url,
    content::WebContents* new_contents) {
  if (new_contents && base::FeatureList::IsEnabled(
                          features::kWebViewDeferPendingPopupRequests)) {
    AwContentsIoThreadClient::MarkPendingPopup(*new_contents);
  }
}

void AwWebContentsDelegate::CloseContents(WebContents* source) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JAwWebContentsDelegate> java_delegate =
      GetJavaDelegate(env).As<JAwWebContentsDelegate>();
  if (java_delegate.obj()) {
    java_delegate->closeContents(env);
  }
}

void AwWebContentsDelegate::ActivateContents(WebContents* contents) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JAwWebContentsDelegate> java_delegate =
      GetJavaDelegate(env).As<JAwWebContentsDelegate>();
  if (java_delegate.obj()) {
    java_delegate->activateContents(env);
  }
}

void AwWebContentsDelegate::LoadingStateChanged(WebContents* source,
                                                bool to_different_document) {
  // Page title may have changed, need to inform the embedder.
  // |source| may be null if loading has started.
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JAwWebContentsDelegate> java_delegate =
      GetJavaDelegate(env).As<JAwWebContentsDelegate>();
  if (java_delegate.obj()) {
    java_delegate->loadingStateChanged(env);
  }
}

bool AwWebContentsDelegate::ShouldResumeRequestsForCreatedWindow() {
  // Always return false here since we need to defer loading the created window
  // until after we have attached a new delegate to the new webcontents (which
  // happens asynchronously).
  return false;
}

void AwWebContentsDelegate::RequestMediaAccessPermission(
    WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  AwContents* aw_contents = AwContents::FromWebContents(web_contents);
  if (!aw_contents) {
    std::move(callback).Run(
        blink::mojom::StreamDevicesSet(),
        blink::mojom::MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER,
        nullptr);
    return;
  }
  if (base::FeatureList::IsEnabled(
          features::kWebViewMediaAccessRequiresSecureOrigin)) {
    content::RenderFrameHost* render_frame_host =
        content::RenderFrameHost::FromID(request.render_process_id,
                                         request.render_frame_id);
    if (!IsMediaAccessOriginPotentiallyTrustworthy(render_frame_host,
                                                   request.url_origin)) {
      std::move(callback).Run(
          blink::mojom::StreamDevicesSet(),
          blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED, nullptr);
      return;
    }
  }
  const bool requests_audio =
      request.audio_type == blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE;
  const bool requests_video =
      request.video_type == blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE;
  if (requests_audio || requests_video) {
    content::RenderFrameHost* render_frame_host =
        content::RenderFrameHost::FromID(request.render_process_id,
                                         request.render_frame_id);
    WebViewMediaAccessPermissionsPolicyResult policy_result;
    if (!render_frame_host) {
      policy_result =
          WebViewMediaAccessPermissionsPolicyResult::kMissingRenderFrameHost;
    } else {
      const bool audio_blocked =
          requests_audio && !IsMediaAccessAllowedByPermissionsPolicy(
                                render_frame_host, request.audio_type);
      const bool video_blocked =
          requests_video && !IsMediaAccessAllowedByPermissionsPolicy(
                                render_frame_host, request.video_type);
      if (!audio_blocked && !video_blocked) {
        policy_result = WebViewMediaAccessPermissionsPolicyResult::kAllowed;
      } else if ((!requests_audio || audio_blocked) &&
                 (!requests_video || video_blocked)) {
        policy_result = WebViewMediaAccessPermissionsPolicyResult::kBlockedAll;
      } else {
        policy_result =
            WebViewMediaAccessPermissionsPolicyResult::kBlockedPartial;
      }
    }
    base::UmaHistogramEnumeration(
        "Android.WebView.MediaAccess.PermissionsPolicyResult", policy_result);
    if (policy_result != WebViewMediaAccessPermissionsPolicyResult::kAllowed &&
        base::FeatureList::IsEnabled(
            features::kWebViewMediaAccessEnforcePermissionsPolicy)) {
      std::move(callback).Run(
          blink::mojom::StreamDevicesSet(),
          blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED, nullptr);
      return;
    }
  }
  AwSettings* aw_settings = AwSettings::FromWebContents(web_contents);
  bool allow_file_access_from_file_urls =
      aw_settings->GetAllowFileAccessFromFileURLs();
  aw_contents->GetPermissionRequestHandler()->SendRequest(
      std::make_unique<MediaAccessPermissionRequest>(
          request, std::move(callback),
          *AwBrowserContext::FromWebContents(web_contents)
               ->GetPermissionControllerDelegate(),
          allow_file_access_from_file_urls,
          aw_contents->media_capture_controller().GetWeakPtr()));
}

bool AwWebContentsDelegate::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  WebContents* web_contents =
      WebContents::FromRenderFrameHost(render_frame_host);
  if (!web_contents) {
    return false;
  }
  if (base::FeatureList::IsEnabled(
          features::kWebViewMediaAccessRequiresSecureOrigin) &&
      !IsMediaAccessOriginPotentiallyTrustworthy(render_frame_host,
                                                 security_origin)) {
    return false;
  }
  if (base::FeatureList::IsEnabled(
          features::kWebViewMediaAccessEnforcePermissionsPolicy) &&
      !IsMediaAccessAllowedByPermissionsPolicy(render_frame_host, type)) {
    return false;
  }
  AwSettings* aw_settings = AwSettings::FromWebContents(web_contents);
  if (!aw_settings->GetAllowFileAccessFromFileURLs() &&
      security_origin.scheme() == url::kFileScheme) {
    return false;
  }
  AwPermissionManager* pm = AwBrowserContext::FromWebContents(web_contents)
                                ->GetPermissionControllerDelegate();
  switch (type) {
    case blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE:
      return pm->ShouldShowEnumerateDevicesAudioLabels(security_origin);
    case blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE:
      return pm->ShouldShowEnumerateDevicesVideoLabels(security_origin);
    default:
      return false;
  }
}

void AwWebContentsDelegate::EnterFullscreenModeForTab(
    content::RenderFrameHost* requesting_frame,
    const blink::mojom::FullscreenOptions& options) {
  WebContentsDelegateAndroid::EnterFullscreenModeForTab(requesting_frame,
                                                        options);
  is_fullscreen_ = true;
  requesting_frame->GetRenderViewHost()
      ->GetWidget()
      ->SynchronizeVisualProperties();
}

void AwWebContentsDelegate::ExitFullscreenModeForTab(
    content::WebContents* web_contents) {
  WebContentsDelegateAndroid::ExitFullscreenModeForTab(web_contents);
  is_fullscreen_ = false;
  web_contents->GetRenderViewHost()->GetWidget()->SynchronizeVisualProperties();
}

bool AwWebContentsDelegate::IsFullscreenForTabOrPending(
    const content::WebContents* web_contents) {
  return is_fullscreen_;
}

void AwWebContentsDelegate::UpdateUserGestureCarryoverInfo(
    content::WebContents* web_contents) {
  auto* intercept_navigation_delegate =
      navigation_interception::InterceptNavigationDelegate::Get(web_contents);
  if (intercept_navigation_delegate)
    intercept_navigation_delegate->OnResourceRequestWithGesture();
}

bool AwWebContentsDelegate::IsBackForwardCacheSupported(
    content::WebContents& web_contents) {
  AwSettings* aw_settings = AwSettings::FromWebContents(&web_contents);
  return base::FeatureList::IsEnabled(features::kWebViewBackForwardCache) ||
         aw_settings->IsBackForwardCacheEnabled();
}

content::PreloadingEligibility AwWebContentsDelegate::IsPrerender2Supported(
    content::WebContents& web_contents,
    content::PreloadingTriggerType trigger_type) {
  // Allow when prerendering is triggered by the WebView Prerender API.
  if (trigger_type == content::PreloadingTriggerType::kEmbedder) {
    return content::PreloadingEligibility::kEligible;
  }

  AwSettings* aw_settings = AwSettings::FromWebContents(&web_contents);
  if (aw_settings->IsPrerender2Allowed()) {
    return content::PreloadingEligibility::kEligible;
  }

  return content::PreloadingEligibility::kPreloadingUnsupportedByWebContents;
}

int AwWebContentsDelegate::AllowedPrerenderingCount(
    content::WebContents& web_contents) {
  return AwBrowserContext::FromWebContents(&web_contents)
      ->AllowedPrerenderingCount();
}

content::NavigationController::UserAgentOverrideOption
AwWebContentsDelegate::ShouldOverrideUserAgentForPreloading(const GURL& url) {
  // For WebView, always use the user agent override, which is set every time
  // the user agent in AwSettings is modified.
  return content::NavigationController::UA_OVERRIDE_TRUE;
}

bool AwWebContentsDelegate::ShouldAllowPartialParamMismatchOfPrerender2(
    content::NavigationHandle& navigation_handle) {
  // We relax initiator checks on WebView first, but continue to discuss.
  //
  // TODO(https://crbug.com/340416082): Relax initiator check for all platforms.

  // `ui::PAGE_TRANSITION_FROM_API` bit distinguishes that the activation
  // navigation is triggered by `WebView.loadUrl()`, which is always
  // browser-initiated.
  return !navigation_handle.IsRendererInitiated() &&
         (navigation_handle.GetPageTransition() & ui::PAGE_TRANSITION_FROM_API);
}

bool AwWebContentsDelegate::isModalContextMenu() const {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JAwWebContentsDelegate> java_delegate =
      GetJavaDelegate(env).As<JAwWebContentsDelegate>();
  if (java_delegate.is_null()) {
    return true;
  }

  // Feature is behind a flag which is disabled by default.
  // TODO(crbug/408234669): remove this check once flag is no longer needed.
  if (!base::FeatureList::IsEnabled(features::kWebViewHyperlinkContextMenu)) {
    return false;
  }

  return !java_delegate->isPopupSupported(env);
}

scoped_refptr<content::FileSelectListener>
AwWebContentsDelegate::TakeFileSelectListener() {
  return std::move(file_select_listener_);
}

static void JNI_AwWebContentsDelegate_FilesSelectedInChooser(
    int32_t process_id,
    int32_t render_id,
    int32_t mode_flags,
    const std::vector<std::string>& file_paths,
    const std::vector<std::u16string>& display_names) {
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromID(process_id, render_id);
  auto* web_contents = WebContents::FromRenderFrameHost(rfh);
  if (!web_contents)
    return;
  auto* delegate =
      static_cast<AwWebContentsDelegate*>(web_contents->GetDelegate());
  if (!delegate)
    return;
  scoped_refptr<content::FileSelectListener> listener =
      delegate->TakeFileSelectListener();

  if (file_paths.empty()) {
    listener->FileSelectionCanceled();
    return;
  }

  std::vector<FileChooserFileInfoPtr> files;
  files.reserve(file_paths.size());
  for (size_t i = 0; i < file_paths.size(); ++i) {
    GURL url(file_paths[i]);
    if (!url.is_valid()) {
      LOG(ERROR) << "The file choice request has an invalid Uri: "
                 << file_paths[i];
      continue;
    }
    base::FilePath path;
    if (url.SchemeIsFile()) {
      if (!net::FileURLToFilePath(url, &path))
        continue;
    } else {
      path = base::FilePath(file_paths[i]);
    }
    auto file_info = blink::mojom::NativeFileInfo::New();
    file_info->file_path = path;
    if (!display_names[i].empty()) {
      file_info->display_name = display_names[i];
    }
    files.push_back(FileChooserFileInfo::NewNativeFile(std::move(file_info)));
  }
  base::FilePath base_dir;
  FileChooserParams::Mode mode;
  // We'd like to set |base_dir| to a folder which a user selected. But it's
  // impossible with WebChromeClient API in the current Android.
  if (mode_flags == static_cast<int>(FileChooserParams::Mode::kOpenMultiple)) {
    mode = FileChooserParams::Mode::kOpenMultiple;
  } else {
    mode = FileChooserParams::Mode::kOpen;
  }
  DVLOG(0) << "File Chooser result: mode = " << mode
           << ", file paths = " << base::JoinString(file_paths, ":");
  listener->FileSelected(std::move(files), base_dir, mode);
}

}  // namespace android_webview

DEFINE_JNI(AwWebContentsDelegate)
