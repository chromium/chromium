// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/webrtc/desktop_capture_access_handler.h"

#include <memory>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/media/webrtc/capture_policy_utils.h"
#include "chrome/browser/media/webrtc/desktop_capture_devices_util.h"
#include "chrome/browser/media/webrtc/desktop_media_picker_controller.h"
#include "chrome/browser/media/webrtc/desktop_media_picker_factory_impl.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/media/webrtc/native_desktop_media_list.h"
#include "chrome/browser/media/webrtc/tab_desktop_media_list.h"
#include "chrome/browser/ui/screen_capture_notification_ui.h"
#include "chrome/browser/ui/simple_message_box.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/desktop_streams_registry.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "extensions/browser/app_window/app_window.h"
#include "extensions/browser/app_window/app_window_registry.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/switches.h"
#include "media/base/media_switches.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_types.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/native_ui_types.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/shell.h"
#include "chrome/browser/ash/policy/dlp/dlp_content_manager.h"
#include "ui/base/ui_base_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/media/webrtc/desktop_media_picker_utils.h"
#include "chrome/browser/media/webrtc/system_media_capture_permissions_mac.h"
#endif  // BUILDFLAG(IS_MAC)

using ::blink::mojom::MediaStreamRequestResult;
using ::content::BrowserThread;
using ::extensions::mojom::ManifestLocation;

namespace {

// Helper to get title of the calling application shown in the screen capture
// notification.
std::u16string GetApplicationTitle(content::WebContents* web_contents,
                                   const extensions::Extension* extension) {
  // Use extension name as title for extensions and host/origin for drive-by
  // web.
  if (extension)
    return base::UTF8ToUTF16(extension->name());

  return url_formatter::FormatOriginForSecurityDisplay(
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
      url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC);
}

// Returns whether an on-screen notification should appear after desktop capture
// is approved for |extension|.  Component extensions do not display a
// notification.
bool ShouldDisplayNotification(const extensions::Extension* extension) {
  return !(extension &&
           (extension->location() == ManifestLocation::kComponent ||
            extension->location() == ManifestLocation::kExternalComponent));
}

// Returns true if an on-screen notification should not be displayed after
// desktop capture is taken for the |url|.
bool HasNotificationExemption(const GURL& url) {
  return url.spec() == chrome::kChromeUIFeedbackURL;
}

#if !BUILDFLAG(IS_ANDROID)
// Find browser or app window from a given |web_contents|.
gfx::NativeWindow FindParentWindowForWebContents(
    content::WebContents* web_contents) {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  if (browser && browser->GetWindow()) {
    return browser->GetWindow()->GetNativeWindow();
  }

  const extensions::AppWindowRegistry::AppWindowList& window_list =
      extensions::AppWindowRegistry::Get(web_contents->GetBrowserContext())
          ->app_windows();
  for (extensions::AppWindow* app_window : window_list) {
    if (app_window->web_contents() == web_contents)
      return app_window->GetNativeWindow();
  }

  return gfx::NativeWindow();
}
#endif

// Checks whether audio should be captured for the given |media_id| and
// |request|.
bool ShouldCaptureAudio(const content::DesktopMediaID& media_id,
                        const content::MediaStreamRequest& request) {
  // This value is essentially from the checkbox on picker window, so it
  // corresponds to user permission.
  const bool audio_permitted = media_id.audio_share;

  // This value is essentially from whether getUserMedia requests audio stream.
  const bool audio_requested =
      request.audio_type ==
      blink::mojom::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE;

  // This value shows for a given capture type, whether the system or our code
  // can support audio sharing. Currently audio is only supported for screen and
  // tab/webcontents capture streams.
  const bool audio_supported =
      (media_id.type == content::DesktopMediaID::TYPE_SCREEN &&
       DesktopMediaPickerController::IsSystemAudioCaptureSupported(
           DesktopMediaPicker::Params::RequestSource::kExtension)) ||
      media_id.type == content::DesktopMediaID::TYPE_WEB_CONTENTS;

  return audio_permitted && audio_requested && audio_supported;
}

bool ShouldCaptureSystemAudioForGumRequest(
    const content::MediaStreamRequest& request) {
  return request.audio_type ==
             blink::mojom::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE &&
         DesktopMediaPickerController::IsSystemAudioCaptureSupported(
             DesktopMediaPicker::Params::RequestSource::kExtension);
}

// Checks whether the request is approved.
// If it is approved, returns MediaStreamRequestResult::OK.
// If not approved, returns the relevant MediaStreamRequestResult error code.
MediaStreamRequestResult CheckIfRequestApproved(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    const extensions::Extension* extension,
    bool is_allowlisted_extension) {
  // Component extensions and some external extensions are approved by default.
  if (extension &&
      (extension->location() == ManifestLocation::kComponent ||
       extension->location() == ManifestLocation::kExternalComponent ||
       is_allowlisted_extension)) {
    return MediaStreamRequestResult::OK;
  }

  // chrome://feedback/ is allowed by default.
  // The user can still decide whether the screenshot taken is shared or not.
  if (request.security_origin.spec() == chrome::kChromeUIFeedbackURL) {
    return MediaStreamRequestResult::OK;
  }

#if !BUILDFLAG(IS_ANDROID)
  gfx::NativeWindow parent_window =
      FindParentWindowForWebContents(web_contents);
#else
  gfx::NativeWindow parent_window = gfx::NativeWindow();
#endif
  const std::u16string application_name = base::UTF8ToUTF16(
      extension ? extension->name() : request.security_origin.spec());
  const std::u16string confirmation_text = l10n_util::GetStringFUTF16(
      request.audio_type == blink::mojom::MediaStreamType::NO_SERVICE
          ? IDS_MEDIA_SCREEN_CAPTURE_CONFIRMATION_TEXT
          : IDS_MEDIA_SCREEN_AND_AUDIO_CAPTURE_CONFIRMATION_TEXT,
      application_name);
  // TODO(crbug.com/405218400): Show a message box on desktop Android.
  // chrome::ShowQuestionMessageBoxSync() is a stub on Android that always
  // returns no.
  const chrome::MessageBoxResult mb_result = chrome::ShowQuestionMessageBoxSync(
      parent_window,
      l10n_util::GetStringFUTF16(IDS_MEDIA_SCREEN_CAPTURE_CONFIRMATION_TITLE,
                                 application_name),
      confirmation_text);
  switch (mb_result) {
    case chrome::MESSAGE_BOX_RESULT_NO:
      return MediaStreamRequestResult::PERMISSION_DENIED_BY_USER;
    case chrome::MESSAGE_BOX_RESULT_YES:
      return MediaStreamRequestResult::OK;
    case chrome::MESSAGE_BOX_RESULT_DEFERRED:
      break;
  }
  NOTREACHED();
}

#if BUILDFLAG(IS_CHROMEOS)
// Rejects the request with `PERMISSION_DENIED_BY_SYSTEM` and returns true if
// `web_contents` is null or does not belong to the active ChromeOS user in an
// `ACTIVE` session.
[[nodiscard]] bool RejectIfNotActiveUserSession(
    content::WebContents* web_contents,
    content::MediaResponseCallback& callback) {
  if (!base::FeatureList::IsEnabled(kDesktopCaptureRequireActiveUserSession)) {
    return false;
  }
  if (web_contents &&
      capture_policy::IsActiveUserSession(web_contents->GetBrowserContext())) {
    return false;
  }
  if (callback) {
    std::move(callback).Run(
        blink::mojom::StreamDevicesSet(),
        MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
        /*ui=*/nullptr);
  }
  return true;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

#if BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kDesktopCaptureRequireActiveUserSession,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_CHROMEOS)

DesktopCaptureAccessHandler::DesktopCaptureAccessHandler()
    : picker_factory_(new DesktopMediaPickerFactoryImpl()),
      display_notification_(true),
      web_contents_collection_(this) {}

DesktopCaptureAccessHandler::DesktopCaptureAccessHandler(
    std::unique_ptr<DesktopMediaPickerFactory> picker_factory)
    : picker_factory_(std::move(picker_factory)),
      display_notification_(false),
      web_contents_collection_(this) {}

DesktopCaptureAccessHandler::~DesktopCaptureAccessHandler() = default;

void DesktopCaptureAccessHandler::ProcessScreenCaptureAccessRequest(
    content::WebContents* web_contents,
    const extensions::Extension* extension,
    std::unique_ptr<PendingAccessRequest> pending_request) {
  CHECK_EQ(pending_request->request.video_type,
           blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
           base::NotFatalUntil::M161);

  UpdateExtensionTrusted(pending_request->request,
                         pending_request->is_allowlisted_extension);

  const bool screen_capture_enabled =
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kEnableUserMediaScreenCapturing) ||
      pending_request->is_allowlisted_extension ||
      IsBuiltInFeedbackUI(pending_request->request.security_origin);

  if (!screen_capture_enabled) {
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(),
             MediaStreamRequestResult::CAPTURE_NOT_ENABLED, /*ui=*/nullptr);
    return;
  }

  const bool origin_is_secure =
      network::IsUrlPotentiallyTrustworthy(
          pending_request->request.security_origin) ||
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kAllowHttpScreenCapture);

  if (!origin_is_secure) {
    // TODO(crbug.com/453600255): Use result INVALID_SECURITY_ORIGIN instead of
    // INVALID_STATE once all new enum values are added.
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(),
             MediaStreamRequestResult::INVALID_STATE,
             /*ui=*/nullptr);
    return;
  }

#if BUILDFLAG(IS_MAC)
  if (system_media_permissions::CheckSystemScreenCapturePermission() !=
      system_permission_settings::SystemPermission::kAllowed) {
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(),
             MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
             /*ui=*/nullptr);
    return;
  }
#endif

  if (!request_approved_for_test_) {
    // May spawn a modal dialog synchronously.
    const MediaStreamRequestResult request_result = CheckIfRequestApproved(
        web_contents, pending_request->request, extension,
        pending_request->is_allowlisted_extension);
    if (request_result != MediaStreamRequestResult::OK) {
      std::move(pending_request->callback)
          .Run(blink::mojom::StreamDevicesSet(), request_result,
               /*ui=*/nullptr);
      return;
    }
  }

  if (!content::WebContents::FromRenderFrameHost(
          content::RenderFrameHost::FromID(
              pending_request->request.render_process_id,
              pending_request->request.render_frame_id))) {
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(),
             MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER,
             /*ui=*/nullptr);
    return;
  }

  const bool capture_audio =
      ShouldCaptureSystemAudioForGumRequest(pending_request->request);

#if BUILDFLAG(IS_CHROMEOS)
  if (RejectIfNotActiveUserSession(web_contents, pending_request->callback)) {
    return;
  }

  const content::DesktopMediaID screen_id =
      content::DesktopMediaID::RegisterNativeWindow(
          content::DesktopMediaID::TYPE_SCREEN,
          primary_root_window_for_testing_
              ? primary_root_window_for_testing_.get()
              : ash::Shell::Get()->GetPrimaryRootWindow());

  // base::Unretained(this) is safe because DesktopCaptureAccessHandler is owned
  // by MediaCaptureDevicesDispatcher, which is a lazy singleton which is
  // destroyed when the browser process terminates.
  policy::DlpContentManager::Get()->CheckScreenShareRestriction(
      screen_id, GetApplicationTitle(web_contents, extension),
      base::BindOnce(&DesktopCaptureAccessHandler::OnDlpRestrictionChecked,
                     base::Unretained(this), web_contents->GetWeakPtr(),
                     std::move(pending_request), screen_id, capture_audio));
  return;
#else   // BUILDFLAG(IS_CHROMEOS)
  const content::DesktopMediaID screen_id = content::DesktopMediaID(
      content::DesktopMediaID::TYPE_SCREEN, webrtc::kFullDesktopScreenId);
  AcceptRequest(web_contents, std::move(pending_request), screen_id,
                capture_audio);
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

bool DesktopCaptureAccessHandler::SupportsStreamType(
    content::RenderFrameHost* render_frame_host,
    const blink::mojom::MediaStreamType type,
    const extensions::Extension* extension) {
  return type == blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE ||
         type == blink::mojom::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE;
}

bool DesktopCaptureAccessHandler::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type,
    const extensions::Extension* extension) {
  return false;
}

void DesktopCaptureAccessHandler::HandleRequest(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback,
    const extensions::Extension* extension) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  const bool is_allowlisted_extension =
      IsExtensionAllowedForScreenCapture(extension);
  const bool should_display_notification =
      display_notification_ && ShouldDisplayNotification(extension) &&
      !HasNotificationExemption(request.security_origin);
  std::unique_ptr<PendingAccessRequest> pending_request =
      std::make_unique<PendingAccessRequest>(
          /*picker=*/nullptr, request, std::move(callback),
          GetApplicationTitle(web_contents, extension),
          should_display_notification, is_allowlisted_extension);

  if (request.video_type !=
      blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE) {
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(),
             MediaStreamRequestResult::INVALID_EXTENSION_TYPE_REQUEST,
             /*ui=*/nullptr);
    return;
  }

  AllowedScreenCaptureLevel allowed_capture_level =
      capture_policy::GetAllowedCaptureLevel(request.security_origin,
                                             web_contents);

  if (allowed_capture_level == AllowedScreenCaptureLevel::kDisallowed) {
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(),
             MediaStreamRequestResult::CAPTURE_NOT_ALLOWED_BY_POLICY,
             /*ui=*/nullptr);
    return;
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (RejectIfNotActiveUserSession(web_contents, pending_request->callback)) {
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (request.request_type == blink::MEDIA_DEVICE_UPDATE) {
    ProcessChangeSourceRequest(web_contents, std::move(pending_request));
    return;
  }

  // If the device id wasn't specified then this is a screen capture request
  // (i.e. chooseDesktopMedia() API wasn't used to generate device id).
  if (request.requested_video_device_ids.empty() ||
      request.requested_video_device_ids.front().empty()) {
    if (allowed_capture_level < AllowedScreenCaptureLevel::kDesktop) {
      std::move(pending_request->callback)
          .Run(blink::mojom::StreamDevicesSet(),
               MediaStreamRequestResult::CAPTURE_NOT_ALLOWED_BY_POLICY,
               /*ui=*/nullptr);
      return;
    }
#if BUILDFLAG(IS_MAC)
    if (IsFeedbackRequestWithSckPicker(request.security_origin)) {
      ProcessChangeSourceRequest(web_contents, std::move(pending_request));
      return;
    }
#endif
    ProcessScreenCaptureAccessRequest(web_contents, extension,
                                      std::move(pending_request));
    return;
  }

  // Resolve DesktopMediaID for the specified device id.
  content::DesktopMediaID media_id;
  // TODO(crbug.com/469624802): Replace "main RenderFrame" IDs with the
  // request's actual RenderFrame IDs once the desktop capture extension API
  // implementation is fixed.
  content::WebContents* const web_contents_for_stream =
      content::WebContents::FromRenderFrameHost(
          content::RenderFrameHost::FromID(request.render_process_id,
                                           request.render_frame_id));
  content::RenderFrameHost* const main_frame =
      web_contents_for_stream ? web_contents_for_stream->GetPrimaryMainFrame()
                              : nullptr;
  if (!main_frame) {
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(),
             MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER,
             /*ui=*/nullptr);
    return;
  }

  // This function would have already returned if this vector was empty.
  CHECK(!request.requested_video_device_ids.empty());
  media_id =
      content::DesktopStreamsRegistry::GetInstance()->RequestMediaForStreamId(
          request.requested_video_device_ids.front(),
          main_frame->GetProcess()->GetDeprecatedID(),
          main_frame->GetRoutingID(),
          url::Origin::Create(request.security_origin),
          content::kRegistryStreamTypeDesktop);

  // Received invalid device id.
  if (media_id.type == content::DesktopMediaID::TYPE_NONE) {
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(),
             MediaStreamRequestResult::STREAM_NOT_FOUND_IN_REGISTRY,
             /*ui=*/nullptr);
    return;
  }

  const MediaStreamRequestResult policy_result =
      capture_policy::ValidateSelectedMediaId(
          media_id, url::Origin::Create(request.security_origin),
          allowed_capture_level);
  if (policy_result != MediaStreamRequestResult::OK) {
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(), policy_result,
             /*ui=*/nullptr);
    return;
  }
#if BUILDFLAG(IS_MAC)
  if (system_media_permissions::NeedsSystemScreenCapturePermission(media_id) &&
      system_media_permissions::CheckSystemScreenCapturePermission() !=
          system_permission_settings::SystemPermission::kAllowed) {
    std::move(pending_request->callback)
        .Run(blink::mojom::StreamDevicesSet(),
             MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
             /*ui=*/nullptr);
    return;
  }
#endif

#if BUILDFLAG(IS_CHROMEOS)
  const std::u16string application_title = pending_request->application_title;
  // base::Unretained(this) is safe because DesktopCaptureAccessHandler is owned
  // by MediaCaptureDevicesDispatcher, which is a lazy singleton which is
  // destroyed when the browser process terminates.
  policy::DlpContentManager::Get()->CheckScreenShareRestriction(
      media_id, application_title,
      base::BindOnce(&DesktopCaptureAccessHandler::OnDlpRestrictionChecked,
                     base::Unretained(this), web_contents->GetWeakPtr(),
                     std::move(pending_request), media_id,
                     ShouldCaptureAudio(media_id, request)));
#else  // BUILDFLAG(IS_CHROMEOS)
  AcceptRequest(web_contents, std::move(pending_request), media_id,
                ShouldCaptureAudio(media_id, request));

#endif  // !BUILDFLAG(IS_CHROMEOS)
}

void DesktopCaptureAccessHandler::ProcessChangeSourceRequest(
    content::WebContents* web_contents,
    std::unique_ptr<PendingAccessRequest> pending_request) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK_EQ(pending_request->request.video_type,
           blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
           base::NotFatalUntil::M161);

#if BUILDFLAG(IS_MAC)
  if (request_approved_for_test_) {
    const content::DesktopMediaID screen_id = content::DesktopMediaID(
        content::DesktopMediaID::TYPE_SCREEN, webrtc::kFullDesktopScreenId);
    const bool capture_audio =
        ShouldCaptureSystemAudioForGumRequest(pending_request->request);
    AcceptRequest(web_contents, std::move(pending_request), screen_id,
                  capture_audio);
    return;
  }
#endif

  if (pending_request->request.requested_video_device_ids.empty() ||
      pending_request->request.requested_video_device_ids.front().empty()) {
    // Passing nullptr selects the default picker (DesktopMediaPickerImpl).
    pending_request->picker = picker_factory_->CreatePicker(nullptr);
    if (!pending_request->picker) {
      std::move(pending_request->callback)
          .Run(blink::mojom::StreamDevicesSet(),
               MediaStreamRequestResult::NOT_SUPPORTED,
               /*ui=*/nullptr);
      return;
    }
  }

  // Ensure we are observing the deletion of |web_contents|.
  web_contents_collection_.StartObserving(web_contents);

  RequestsQueue& queue = pending_requests_[web_contents];
  queue.push_back(std::move(pending_request));
  // If this is the only request then pop picker UI.
  if (queue.size() == 1)
    ProcessQueuedAccessRequest(queue, web_contents);
}

void DesktopCaptureAccessHandler::UpdateMediaRequestState(
    int render_process_id,
    int render_frame_id,
    int page_request_id,
    blink::mojom::MediaStreamType stream_type,
    content::MediaRequestState state) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  if (state != content::MEDIA_REQUEST_STATE_DONE &&
      state != content::MEDIA_REQUEST_STATE_CLOSING) {
    return;
  }

  if (state == content::MEDIA_REQUEST_STATE_CLOSING) {
    DeletePendingAccessRequest(render_process_id, render_frame_id,
                               page_request_id);
  }
  CaptureAccessHandlerBase::UpdateMediaRequestState(
      render_process_id, render_frame_id, page_request_id, stream_type, state);

  // This method only gets called with the above checked states when all
  // requests are to be canceled. Therefore, we don't need to process the
  // next queued request.
}

void DesktopCaptureAccessHandler::ProcessQueuedAccessRequest(
    const RequestsQueue& queue,
    content::WebContents* web_contents) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  const PendingAccessRequest& pending_request = *queue.front();

  content::RenderFrameHost* const rfh = content::RenderFrameHost::FromID(
      pending_request.request.render_process_id,
      pending_request.request.render_frame_id);
  if (!rfh || !rfh->IsActive()) {
    RejectRequest(web_contents, blink::mojom::MediaStreamRequestResult::
                                    FAILED_DUE_TO_SHUTDOWN_NO_RFH_IN_HANDLER);
    return;
  }
  if (rfh->GetLastCommittedOrigin() != pending_request.request.url_origin) {
    RejectRequest(web_contents,
                  blink::mojom::MediaStreamRequestResult::INVALID_STATE);
    return;
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (base::FeatureList::IsEnabled(kDesktopCaptureRequireActiveUserSession) &&
      !capture_policy::IsActiveUserSession(web_contents->GetBrowserContext())) {
    RejectRequest(web_contents,
                  MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (!pending_request.picker) {
    CHECK(!pending_request.request.requested_video_device_ids.empty(),
          base::NotFatalUntil::M161);
    content::WebContentsMediaCaptureId web_contents_id;
    if (!content::WebContentsMediaCaptureId::Parse(
            pending_request.request.requested_video_device_ids.front(),
            &web_contents_id)) {
      RejectRequest(
          web_contents,
          blink::mojom::MediaStreamRequestResult::INVALID_VIDEO_DEVICE_ID);
      return;
    }
    content::DesktopMediaID media_id(content::DesktopMediaID::TYPE_WEB_CONTENTS,
                                     content::DesktopMediaID::kNullId,
                                     web_contents_id);
    media_id.audio_share = pending_request.request.audio_type !=
                           blink::mojom::MediaStreamType::NO_SERVICE;
    OnPickerDialogResults(web_contents->GetWeakPtr(),
                          pending_request.application_title, media_id);
    return;
  }

  const GURL& request_origin = pending_request.request.security_origin;
  AllowedScreenCaptureLevel capture_level =
      capture_policy::GetAllowedCaptureLevel(request_origin, web_contents);
  auto includable_web_contents_filter =
      capture_policy::GetIncludableWebContentsFilter(request_origin,
                                                     capture_level);

  std::vector<DesktopMediaList::Type> media_types;
  if (IsFeedbackRequestWithSckPicker(request_origin)) {
    media_types = {DesktopMediaList::Type::kWebContents,
                   DesktopMediaList::Type::kWindow,
                   DesktopMediaList::Type::kScreen};
  } else {
    media_types = {DesktopMediaList::Type::kWebContents};
  }

  auto source_lists = picker_factory_->CreateMediaList(
      media_types, web_contents, includable_web_contents_filter);

  // base::Unretained(this) is safe because DesktopCaptureAccessHandler is owned
  // by MediaCaptureDevicesDispatcher, which is a lazy singleton which is
  // destroyed when the browser process terminates.
  DesktopMediaPicker::DoneCallback done_callback =
      base::BindOnce(&DesktopCaptureAccessHandler::OnPickerDialogResults,
                     base::Unretained(this), web_contents->GetWeakPtr(),
                     pending_request.application_title);
  DesktopMediaPicker::Params picker_params(
      DesktopMediaPicker::Params::RequestSource::kExtension);
  if (IsFeedbackRequestWithSckPicker(request_origin)) {
    picker_params.preferred_display_surface =
        blink::mojom::PreferredDisplaySurface::MONITOR;
  }
  picker_params.web_contents = web_contents;
  gfx::NativeWindow parent_window = web_contents->GetTopLevelNativeWindow();
  picker_params.context = parent_window;
  picker_params.parent = parent_window;
  picker_params.app_name = pending_request.application_title;
  picker_params.target_name = picker_params.app_name;
  picker_params.request_audio = pending_request.request.audio_type !=
                                blink::mojom::MediaStreamType::NO_SERVICE;
  picker_params.exclude_system_audio =
      pending_request.request.exclude_system_audio;
  picker_params.window_audio_preference =
      pending_request.request.window_audio_preference;
  picker_params.restricted_by_policy =
      (capture_level != AllowedScreenCaptureLevel::kUnrestricted);
#if BUILDFLAG(IS_ANDROID)
  picker_params.capture_this_tab =
      pending_request.request.video_type ==
      blink::mojom::MediaStreamType::DISPLAY_VIDEO_CAPTURE_THIS_TAB;
  picker_params.exclude_self_browser_surface =
      pending_request.request.exclude_self_browser_surface;
  picker_params.exclude_monitor_type_surfaces =
      pending_request.request.exclude_monitor_type_surfaces;
  picker_params.allowed_capture_level = capture_level;
  picker_params.includable_web_contents_filter = includable_web_contents_filter;
#endif

  pending_request.picker->Show(picker_params, std::move(source_lists),
                               std::move(done_callback));

  // Focus on the tab with the picker for easy access.
  if (auto* delegate = web_contents->GetDelegate())
    delegate->ActivateContents(web_contents);
}

void DesktopCaptureAccessHandler::RejectRequest(
    content::WebContents* web_contents,
    blink::mojom::MediaStreamRequestResult result) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(web_contents, base::NotFatalUntil::M161);

  auto it = pending_requests_.find(web_contents);
  if (it == pending_requests_.end()) {
    return;
  }
  RequestsQueue& mutable_queue = it->second;
  if (mutable_queue.empty()) {
    return;
  }
  PendingAccessRequest& mutable_request = *mutable_queue.front();
  if (mutable_request.callback) {
    std::move(mutable_request.callback)
        .Run(blink::mojom::StreamDevicesSet(), result, /*ui=*/nullptr);
  }
  mutable_queue.pop_front();
  if (!mutable_queue.empty()) {
    ProcessQueuedAccessRequest(mutable_queue, web_contents);
  }
}

void DesktopCaptureAccessHandler::OnPickerDialogResults(
    base::WeakPtr<content::WebContents> web_contents,
    const std::u16string& application_title,
    base::expected<content::DesktopMediaID,
                   blink::mojom::MediaStreamRequestResult> result) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  if (!web_contents) {
    // If `pending_requests_` contained the old value of `pending_requests_`
    // before it got nulled out, then WebContentsDestroyed() will be
    // called with the value and evict the request from `pending_requests_`.
    return;
  }

  auto it = pending_requests_.find(web_contents.get());
  if (it == pending_requests_.end())
    return;
  RequestsQueue& queue = it->second;
  if (queue.empty()) {
    // UpdateMediaRequestState() called with MEDIA_REQUEST_STATE_CLOSING. Don't
    // need to do anything.
    return;
  }

  std::unique_ptr<PendingAccessRequest> pending_request =
      std::move(queue.front());
  queue.pop_front();

  if (!result.has_value()) {
    if (pending_request->callback) {
      std::move(pending_request->callback)
          .Run(blink::mojom::StreamDevicesSet(), result.error(),
               /*ui=*/nullptr);
    }
  } else {
    const content::DesktopMediaID media_id = result.value();
    CHECK(!media_id.is_null());

    const GURL& request_origin = pending_request->request.security_origin;
    AllowedScreenCaptureLevel capture_level =
        capture_policy::GetAllowedCaptureLevel(request_origin,
                                               web_contents.get());
    const MediaStreamRequestResult policy_result =
        capture_policy::ValidateSelectedMediaId(
            media_id, url::Origin::Create(request_origin), capture_level);
    if (policy_result != MediaStreamRequestResult::OK) {
      if (pending_request->callback) {
        std::move(pending_request->callback)
            .Run(blink::mojom::StreamDevicesSet(), policy_result,
                 /*ui=*/nullptr);
      }
    } else {
#if BUILDFLAG(IS_CHROMEOS)
      // Do not early-return on rejection so remaining queued requests for
      // `web_contents` are still drained below.
      if (!RejectIfNotActiveUserSession(web_contents.get(),
                                        pending_request->callback)) {
        // base::Unretained(this) is safe because DesktopCaptureAccessHandler is
        // owned by MediaCaptureDevicesDispatcher, which is a lazy singleton
        // which is destroyed when the browser process terminates.
        policy::DlpContentManager::Get()->CheckScreenShareRestriction(
            media_id, application_title,
            base::BindOnce(
                &DesktopCaptureAccessHandler::OnDlpRestrictionChecked,
                base::Unretained(this), web_contents,
                std::move(pending_request), media_id, media_id.audio_share));
      }
#else   // BUILDFLAG(IS_CHROMEOS)
      AcceptRequest(web_contents.get(), std::move(pending_request), media_id,
                    media_id.audio_share);
#endif  // !BUILDFLAG(IS_CHROMEOS)
    }
  }

  if (!queue.empty()) {
    ProcessQueuedAccessRequest(queue, web_contents.get());
  }
}

void DesktopCaptureAccessHandler::WebContentsDestroyed(
    content::WebContents* web_contents) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  pending_requests_.erase(web_contents);
}

void DesktopCaptureAccessHandler::DeletePendingAccessRequest(
    int render_process_id,
    int render_frame_id,
    int page_request_id) {
  for (auto& queue_it : pending_requests_) {
    RequestsQueue& queue = queue_it.second;
    for (auto it = queue.begin(); it != queue.end(); ++it) {
      const PendingAccessRequest& pending_request = **it;
      if (pending_request.request.render_process_id == render_process_id &&
          pending_request.request.render_frame_id == render_frame_id &&
          pending_request.request.page_request_id == page_request_id) {
        queue.erase(it);
        return;
      }
    }
  }
}

void DesktopCaptureAccessHandler::AcceptRequest(
    content::WebContents* web_contents,
    std::unique_ptr<PendingAccessRequest> pending_request,
    const content::DesktopMediaID& media_id,
    bool capture_audio) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(web_contents, base::NotFatalUntil::M161);

  // TODO(crbug.com/40216442): Generalize to multiple streams.
  // Create the callback before `pending_request` is moved to ensure that we
  // have access to the `pending_request`'s variables' values.
  auto get_devices_for_desktop_capture_callback = base::BindOnce(
      &GetDevicesForDesktopCapture, web_contents, media_id,
      pending_request->request.video_type, pending_request->request.audio_type,
      pending_request->request.security_origin, capture_audio,
      pending_request->request.disable_local_echo,
      /*suppress_local_audio_playback=*/false,
      /*restrict_own_audio=*/false,
      pending_request->should_display_notification,
      pending_request->application_title,
      pending_request->request.captured_surface_control_active);

  // base::Unretained(this) is safe because DesktopCaptureAccessHandler is owned
  // by MediaCaptureDevicesDispatcher, which is a lazy singleton which is
  // destroyed when the browser process terminates.
  auto on_desktop_capture_devices_obtained_callback = base::BindOnce(
      &DesktopCaptureAccessHandler::OnDesktopCaptureDevicesObtained,
      base::Unretained(this), web_contents->GetWeakPtr(),
      std::move(pending_request), media_id);
  std::move(get_devices_for_desktop_capture_callback)
      .Run(std::move(on_desktop_capture_devices_obtained_callback));
}

void DesktopCaptureAccessHandler::OnDesktopCaptureDevicesObtained(
    base::WeakPtr<content::WebContents> web_contents,
    std::unique_ptr<PendingAccessRequest> pending_request,
    const content::DesktopMediaID& media_id,
    blink::mojom::StreamDevices devices,
    std::unique_ptr<content::MediaStreamUI> ui) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  if (!web_contents) {
    return;
  }

  CHECK(devices.audio_device.has_value() || devices.video_device.has_value(),
        base::NotFatalUntil::M161);

  UpdateExtensionTrusted(pending_request->request,
                         pending_request->is_allowlisted_extension);
  UpdateTarget(pending_request->request, media_id);

  blink::mojom::StreamDevicesSet stream_devices_set;
  stream_devices_set.stream_devices.emplace_back(
      blink::mojom::StreamDevices::New());
  *(stream_devices_set.stream_devices[0]) = std::move(devices);
  if (pending_request->callback) {
    std::move(pending_request->callback)
        .Run(stream_devices_set, MediaStreamRequestResult::OK, std::move(ui));
  }
}

#if BUILDFLAG(IS_CHROMEOS)
void DesktopCaptureAccessHandler::OnDlpRestrictionChecked(
    base::WeakPtr<content::WebContents> web_contents,
    std::unique_ptr<PendingAccessRequest> pending_request,
    const content::DesktopMediaID& media_id,
    bool capture_audio,
    bool is_dlp_allowed) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  if (!web_contents) {
    // No need to do anything since WebContents is already destroyed by the time
    // this is invoked.
    return;
  }

  if (RejectIfNotActiveUserSession(web_contents.get(),
                                   pending_request->callback)) {
    return;
  }

  if (!is_dlp_allowed) {
    if (pending_request->callback) {
      std::move(pending_request->callback)
          .Run(blink::mojom::StreamDevicesSet(),
               MediaStreamRequestResult::DLP_PERMISSION_DENIED,
               /*ui=*/nullptr);
    }
    return;
  }

  AcceptRequest(web_contents.get(), std::move(pending_request), media_id,
                capture_audio);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void DesktopCaptureAccessHandler::SetRequestApprovedForTest(bool approved) {
  request_approved_for_test_ = approved;
}

bool DesktopCaptureAccessHandler::IsFeedbackRequestWithSckPicker(
    const GURL& origin) const {
#if BUILDFLAG(IS_MAC)
  return IsBuiltInFeedbackUI(origin) && ShouldUseSCContentSharingPicker();
#else
  return false;
#endif
}
