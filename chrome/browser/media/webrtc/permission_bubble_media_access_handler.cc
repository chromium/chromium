// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/webrtc/permission_bubble_media_access_handler.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial.h"
#include "build/build_config.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/media/webrtc/media_stream_device_permissions.h"
#include "chrome/browser/profiles/profile.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/permissions/permission_util.h"
#include "components/permissions/permissions_client.h"
#include "components/prefs/pref_service.h"
#include "components/webrtc/media_stream_devices_controller.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/user_browser_context.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"

#if BUILDFLAG(IS_MAC)
#include "base/metrics/histogram_macros.h"
#include "chrome/browser/content_settings/chrome_content_settings_utils.h"
#include "chrome/browser/media/webrtc/system_media_capture_permissions_stats_mac.h"
#include "chrome/browser/permissions/system/system_media_capture_permissions_mac.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/media/webrtc/capture_policy_utils.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"
#include "components/session_manager/core/session_manager.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

using content::BrowserThread;

using MediaResponseCallback =
    base::OnceCallback<void(const blink::mojom::StreamDevicesSet& devices,
                            blink::mojom::MediaStreamRequestResult result,
                            std::unique_ptr<content::MediaStreamUI> ui)>;

#if BUILDFLAG(IS_MAC)
using system_permission_settings::SystemPermission;
#endif

namespace {

void UpdatePageSpecificContentSettings(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    ContentSetting audio_setting,
    ContentSetting video_setting) {
  if (!web_contents)
    return;

  content::RenderFrameHost* const render_frame_host =
      content::RenderFrameHost::FromID(request.render_process_id,
                                       request.render_frame_id);
  auto* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          render_frame_host);
  if (!content_settings)
    return;

  content_settings::PageSpecificContentSettings::MicrophoneCameraState
      microphone_camera_state;

  if (audio_setting != CONTENT_SETTING_DEFAULT) {
    microphone_camera_state.Put(
        content_settings::PageSpecificContentSettings::kMicrophoneAccessed);
    if (audio_setting != CONTENT_SETTING_ALLOW) {
      microphone_camera_state.Put(
          content_settings::PageSpecificContentSettings::kMicrophoneBlocked);
    }
  }

  if (video_setting != CONTENT_SETTING_DEFAULT) {
    microphone_camera_state.Put(
        content_settings::PageSpecificContentSettings::kCameraAccessed);
    if (video_setting != CONTENT_SETTING_ALLOW) {
      microphone_camera_state.Put(
          content_settings::PageSpecificContentSettings::kCameraBlocked);
    }
  }

  GURL embedding_origin =
      permissions::PermissionsClient::Get()
          ->GetEmbeddingOriginOverride(request.security_origin,
                                       render_frame_host)
          .value_or(permissions::PermissionUtil::GetLastCommittedOriginAsURL(
              render_frame_host->GetMainFrame()));

  content_settings->OnMediaStreamPermissionSet(
      permissions::PermissionUtil::GetCanonicalOrigin(
          *content::GetUserBrowserContext(*web_contents),
          ContentSettingsType::MEDIASTREAM_CAMERA, request.security_origin,
          embedding_origin),
      microphone_camera_state);
}

// Returns true if a capture request from `web_contents` may proceed in the
// current session. On ChromeOS, this is the case if
// `capture_policy::IsActiveUserSessionOrNotRequired()` returns true, or if the
// request comes from the Shimless RMA diagnostics app while the session is in
// the `RMA` state.
bool IsCaptureAllowedForSession(content::WebContents* web_contents) {
#if BUILDFLAG(IS_CHROMEOS)
  if (capture_policy::IsActiveUserSessionOrNotRequired(web_contents)) {
    return true;
  }
  const auto* session_manager = session_manager::SessionManager::Get();
  return web_contents && session_manager &&
         session_manager->session_state() ==
             session_manager::SessionState::RMA &&
         ash::IsShimlessRmaAppBrowserContext(web_contents->GetBrowserContext());
#else
  return true;
#endif  // BUILDFLAG(IS_CHROMEOS)
}

}  // namespace

struct PermissionBubbleMediaAccessHandler::PendingAccessRequest {
  PendingAccessRequest(const content::MediaStreamRequest& request,
                       MediaResponseCallback callback)
      : request(request), callback(std::move(callback)) {}

  // TODO(gbillock): make the MediaStreamDevicesController owned by
  // this object when we're using bubbles.
  content::MediaStreamRequest request;
  MediaResponseCallback callback;
};

PermissionBubbleMediaAccessHandler::PermissionBubbleMediaAccessHandler()
    : web_contents_collection_(this) {}

PermissionBubbleMediaAccessHandler::~PermissionBubbleMediaAccessHandler() =
    default;

bool PermissionBubbleMediaAccessHandler::SupportsStreamType(
    content::RenderFrameHost* render_frame_host,
    const blink::mojom::MediaStreamType type,
    const extensions::Extension* extension) {
  return type == blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE ||
         type == blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE;
}

bool PermissionBubbleMediaAccessHandler::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type,
    const extensions::Extension* extension) {
  blink::PermissionType permission_type =
      type == blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE
          ? blink::PermissionType::AUDIO_CAPTURE
          : blink::PermissionType::VIDEO_CAPTURE;

  // TODO(crbug.com/40223767): Remove `security_origin`.
  if (render_frame_host->GetLastCommittedOrigin() != security_origin) {
    return false;
  }
  // It is OK to ignore `security_origin` because it will be calculated from
  // `render_frame_host` and we always ignore `requesting_origin` for
  // `AUDIO_CAPTURE` and `VIDEO_CAPTURE`.
  // `render_frame_host->GetMainFrame()->GetLastCommittedOrigin()` will be used
  // instead.
  return render_frame_host->GetBrowserContext()
             ->GetPermissionController()
             ->GetPermissionStatusForCurrentDocument(
                 content::PermissionDescriptorUtil::
                     CreatePermissionDescriptorForPermissionType(
                         permission_type),
                 render_frame_host) == blink::mojom::PermissionStatus::GRANTED;
}

void PermissionBubbleMediaAccessHandler::HandleRequest(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback,
    const extensions::Extension* extension) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  if (!IsCaptureAllowedForSession(web_contents)) {
    std::move(callback).Run(
        blink::mojom::StreamDevicesSet(),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
        /*ui=*/nullptr);
    return;
  }

  // Ensure we are observing the deletion of |web_contents|.
  web_contents_collection_.StartObserving(web_contents);

  // Add 500 ms cooldown rate limiter for permission prompts of current web
  // contents without a user gesture to show again (although not all
  // user-initiated requests will be marked as `user_gestures`='true', so it is
  // important to keep a quick rate limiter to block automatic requests only).
  // This is to prevent duplicate permission prompts if speech API and mojo both
  // send prompt requests. Only limit dismissals since dismissals lead to more
  // prompts while acceptances mean no more permission prompts.
  auto dismissal_it = recent_dismissals_.find(web_contents);
  if (dismissal_it != recent_dismissals_.end()) {
    base::TimeTicks now = base::TimeTicks::Now();
    auto& records = dismissal_it->second;
    // Erase if not within rate limit window.
    std::erase_if(records, [now](const DismissalRecord& record) {
      return now - record.timestamp >= base::Milliseconds(500);
    });

    if (records.empty()) {
      recent_dismissals_.erase(dismissal_it);
    } else if (!request.user_gesture) {
      // If audio/video are requested in this prompt.
      bool target_audio =
          request.audio_type != blink::mojom::MediaStreamType::NO_SERVICE;
      bool target_video =
          request.video_type != blink::mojom::MediaStreamType::NO_SERVICE;
      // Check if all requested media device types were covered by recently
      // dismissed prompts at least once.
      bool dismissed_audio = false;
      bool dismissed_video = false;
      blink::mojom::MediaStreamRequestResult last_result =
          blink::mojom::MediaStreamRequestResult::PERMISSION_DISMISSED;
      for (const auto& record : records) {
        if (record.origin == request.security_origin) {
          dismissed_audio |= record.has_audio;
          dismissed_video |= record.has_video;
          last_result = record.result;
        }
      }
      // If audio or video are covered in this request (meaning either
      // are not required, or have been recently asked in a past prompt and
      // dismissed), then dismiss this new prompt request.
      bool audio_covered = !target_audio || dismissed_audio;
      bool video_covered = !target_video || dismissed_video;
      if ((target_audio || target_video) && audio_covered && video_covered) {
        std::move(callback).Run(blink::mojom::StreamDevicesSet(), last_result,
                                nullptr);
        return;
      }
    }
  }

  RequestsMap& requests_map = pending_requests_[web_contents];
  requests_map.emplace(next_request_id_++,
                       PendingAccessRequest(request, std::move(callback)));

  // If this is the only request then show the infobar.
  if (requests_map.size() == 1)
    ProcessQueuedAccessRequest(web_contents);
}

void PermissionBubbleMediaAccessHandler::ProcessQueuedAccessRequest(
    MayBeDangling<content::WebContents> web_contents) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // The queue is iterated through using a chain of PostTasks, and between these
  // executions, `web_contents` might have been destroyed. In that case, the
  // observer will have removed it from the map. Because all the accesses to the
  // pending_requests_ map are made from the UI thread, we do not need to use a
  // lock and simply verify that the WebContents is still there.
  auto it = pending_requests_.find(web_contents);
  if (it == pending_requests_.end() || it->second.empty()) {
    // Don't do anything if the tab was closed.
    return;
  }

  DCHECK(!it->second.empty());

  const int64_t request_id = it->second.begin()->first;
  if (!IsCaptureAllowedForSession(web_contents)) {
    OnAccessRequestResponse(
        web_contents, request_id, blink::mojom::StreamDevicesSet(),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
        /*ui=*/nullptr);
    return;
  }

  const content::MediaStreamRequest& request =
      it->second.begin()->second.request;

  webrtc::MediaStreamDevicesController::RequestPermissions(
      request, MediaCaptureDevicesDispatcher::GetInstance(),
      base::BindOnce(
          &PermissionBubbleMediaAccessHandler::OnMediaStreamRequestResponse,
          weak_factory_.GetWeakPtr(), web_contents, request_id, request));
}

void PermissionBubbleMediaAccessHandler::UpdateMediaRequestState(
    int render_process_id,
    int render_frame_id,
    int page_request_id,
    blink::mojom::MediaStreamType stream_type,
    content::MediaRequestState state) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (state != content::MEDIA_REQUEST_STATE_CLOSING)
    return;

  bool found = false;
  for (auto requests_it = pending_requests_.begin();
       requests_it != pending_requests_.end(); ++requests_it) {
    RequestsMap& requests_map = requests_it->second;
    for (RequestsMap::iterator it = requests_map.begin();
         it != requests_map.end(); ++it) {
      if (it->second.request.render_process_id == render_process_id &&
          it->second.request.render_frame_id == render_frame_id &&
          it->second.request.page_request_id == page_request_id) {
        requests_map.erase(it);
        found = true;
        break;
      }
    }
    if (found)
      break;
  }
}

void PermissionBubbleMediaAccessHandler::OnMediaStreamRequestResponse(
    content::WebContents* web_contents,
    int64_t request_id,
    content::MediaStreamRequest request,
    const blink::mojom::StreamDevicesSet& stream_devices_set,
    blink::mojom::MediaStreamRequestResult result,
    bool blocked_by_permissions_policy,
    ContentSetting audio_setting,
    ContentSetting video_setting) {
  if (pending_requests_.find(web_contents) == pending_requests_.end()) {
    // WebContents has been destroyed. Don't need to do anything.
    return;
  }

  if (result == blink::mojom::MediaStreamRequestResult::OK &&
      !IsCaptureAllowedForSession(web_contents)) {
    OnAccessRequestResponse(
        web_contents, request_id, blink::mojom::StreamDevicesSet(),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM,
        /*ui=*/nullptr);
    return;
  }

  // If the kill switch is, or the request was blocked because of permissions
  // policy we don't update the tab context.
  if (result != blink::mojom::MediaStreamRequestResult::KILL_SWITCH_ON &&
      !blocked_by_permissions_policy) {
    UpdatePageSpecificContentSettings(web_contents, request, audio_setting,
                                      video_setting);
  }

  // At most one stream is expected as this function is not used with the
  // getAllScreensMedia API (only used with getUserMedia).
  DCHECK_LE(stream_devices_set.stream_devices.size(), 1u);
  blink::mojom::StreamDevices devices;
  if (!stream_devices_set.stream_devices.empty()) {
    devices = *stream_devices_set.stream_devices[0];
  }

  std::unique_ptr<content::MediaStreamUI> ui;
  if (!stream_devices_set.stream_devices.empty() &&
      (stream_devices_set.stream_devices[0]->audio_device.has_value() ||
       stream_devices_set.stream_devices[0]->video_device.has_value())) {
    ui = MediaCaptureDevicesDispatcher::GetInstance()
             ->GetMediaStreamCaptureIndicator()
             ->RegisterMediaStream(web_contents, devices);
  }
  OnAccessRequestResponse(web_contents, request_id, stream_devices_set, result,
                          std::move(ui));
}

void PermissionBubbleMediaAccessHandler::OnAccessRequestResponseForBinding(
    MayBeDangling<content::WebContents> web_contents,
    int64_t request_id,
    blink::mojom::StreamDevicesSetPtr stream_devices_set,
    blink::mojom::MediaStreamRequestResult result,
    std::unique_ptr<content::MediaStreamUI> ui) {
  DCHECK(stream_devices_set);
  DCHECK(ui);
  OnAccessRequestResponse(web_contents, request_id, *stream_devices_set, result,
                          std::move(ui));
}

void PermissionBubbleMediaAccessHandler::OnAccessRequestResponse(
    content::WebContents* web_contents,
    int64_t request_id,
    const blink::mojom::StreamDevicesSet& stream_devices_set,
    blink::mojom::MediaStreamRequestResult result,
    std::unique_ptr<content::MediaStreamUI> ui) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  auto request_maps_it = pending_requests_.find(web_contents);
  if (request_maps_it == pending_requests_.end()) {
    // WebContents has been destroyed. Don't need to do anything.
    return;
  }

  RequestsMap& requests_map(request_maps_it->second);
  if (requests_map.empty())
    return;

  auto request_it = requests_map.find(request_id);
  if (request_it == requests_map.end())
    return;

  // Automatically resolve any other pending requests in the queue that are from
  // the same frame and request the same media device types (e.g.
  // microphone/camera). This avoids duplicate permission prompts when WebUI
  // pages (like voice search) generate concurrent media access and stream
  // generation requests. One case is when `SpeechRecognitionManagerImpl`
  // requests permission when speech API is used, but the usual mojo microphone
  // is requested when the browser uses the microphone (for the speech API),
  // causing duplicate permission prompts if not handled.
  // Requests from other frames, even same-origin ones, are not resolved here
  // since they need to go through the permission checks for their own frame.
  std::vector<MediaResponseCallback> callbacks_to_run;
  const GURL& target_origin = request_it->second.request.security_origin;
  bool target_audio = request_it->second.request.audio_type !=
                      blink::mojom::MediaStreamType::NO_SERVICE;
  bool target_video = request_it->second.request.video_type !=
                      blink::mojom::MediaStreamType::NO_SERVICE;

  // Match other requests with the pending request from target. This is to
  // de-duplicate pending requests.
  for (auto it = requests_map.begin(); it != requests_map.end();) {
    if (it->first != request_id &&
        it->second.request.render_process_id ==
            request_it->second.request.render_process_id &&
        it->second.request.render_frame_id ==
            request_it->second.request.render_frame_id &&
        it->second.request.security_origin == target_origin) {
      bool it_audio = it->second.request.audio_type !=
                      blink::mojom::MediaStreamType::NO_SERVICE;
      bool it_video = it->second.request.video_type !=
                      blink::mojom::MediaStreamType::NO_SERVICE;
      bool should_deduplicate = false;
      if (result == blink::mojom::MediaStreamRequestResult::OK) {
        // Strict match required for success to differentiate requests.
        should_deduplicate =
            (it_audio == target_audio) && (it_video == target_video);
      } else {
        // In declined request path: only deduplicate if the target covered all
        // media types requested by the pending request.
        bool audio_covered = !it_audio || target_audio;
        bool video_covered = !it_video || target_video;
        should_deduplicate =
            (it_audio || it_video) && audio_covered && video_covered;
      }
      if (should_deduplicate) {
        callbacks_to_run.push_back(std::move(it->second.callback));
        it = requests_map.erase(it);
        continue;
      }
    }
    ++it;
  }

  // Pre-calculate whether any capture devices exist one time.
  bool has_devices = false;
  if (result == blink::mojom::MediaStreamRequestResult::OK &&
      !stream_devices_set.stream_devices.empty()) {
    const blink::mojom::StreamDevices& devices =
        *stream_devices_set.stream_devices[0];
    has_devices =
        devices.audio_device.has_value() || devices.video_device.has_value();
  }

  // Run after the above for loop to prevent re-entrant calls that modify
  // `requests_map`, which is being iterated in the above for loop.
  for (auto& cb : callbacks_to_run) {
    if (result == blink::mojom::MediaStreamRequestResult::OK) {
      std::unique_ptr<content::MediaStreamUI> stream_ui;
      if (has_devices) {
        stream_ui =
            MediaCaptureDevicesDispatcher::GetInstance()
                ->GetMediaStreamCaptureIndicator()
                ->RegisterMediaStream(web_contents,
                                      *stream_devices_set.stream_devices[0]);
      }
      std::move(cb).Run(stream_devices_set, result, std::move(stream_ui));
    } else {
      std::move(cb).Run(blink::mojom::StreamDevicesSet(), result, nullptr);
    }
  }

  blink::mojom::MediaStreamRequestResult final_result = result;

#if BUILDFLAG(IS_MAC)
  // If the request was approved, ask for system permissions if needed, and run
  // this function again when done.
  if (result == blink::mojom::MediaStreamRequestResult::OK) {
    const content::MediaStreamRequest& request = request_it->second.request;
    if (request.audio_type ==
        blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE) {
      const SystemPermission system_audio_permission =
          system_permission_settings::CheckSystemAudioCapturePermission();
      UMA_HISTOGRAM_ENUMERATION(
          "Media.Audio.Capture.Mac.MicSystemPermission.UserMedia",
          system_audio_permission);
      if (system_audio_permission == SystemPermission::kNotDetermined) {
        // Using WeakPtr since callback can come at any time and we might be
        // destroyed.
        system_permission_settings::RequestSystemAudioCapturePermission(
            base::BindOnce(&PermissionBubbleMediaAccessHandler::
                               OnAccessRequestResponseForBinding,
                           weak_factory_.GetWeakPtr(),
                           base::UnsafeDangling(web_contents), request_id,
                           stream_devices_set.Clone(), result, std::move(ui)));
        return;
      } else if (system_audio_permission == SystemPermission::kRestricted ||
                 system_audio_permission == SystemPermission::kDenied) {
        content_settings::UpdateLocationBarUiForWebContents(web_contents);
        final_result =
            blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM;
        system_media_permissions::SystemAudioCapturePermissionBlocked();
      } else {
        DCHECK_EQ(system_audio_permission, SystemPermission::kAllowed);
        content_settings::UpdateLocationBarUiForWebContents(web_contents);
      }
    }
    if (request.video_type ==
        blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE) {
      const SystemPermission system_video_permission =
          system_permission_settings::CheckSystemVideoCapturePermission();
      UMA_HISTOGRAM_ENUMERATION(
          "Media.Video.Capture.Mac.CameraSystemPermission.UserMedia",
          system_video_permission);
      if (system_video_permission == SystemPermission::kNotDetermined) {
        // Using WeakPtr since callback can come at any time and we might be
        // destroyed.
        system_permission_settings::RequestSystemVideoCapturePermission(
            base::BindOnce(&PermissionBubbleMediaAccessHandler::
                               OnAccessRequestResponseForBinding,
                           weak_factory_.GetWeakPtr(),
                           base::UnsafeDangling(web_contents), request_id,
                           stream_devices_set.Clone(), result, std::move(ui)));
        return;
      } else if (system_video_permission == SystemPermission::kRestricted ||
                 system_video_permission == SystemPermission::kDenied) {
        content_settings::UpdateLocationBarUiForWebContents(web_contents);
        final_result =
            blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM;
        system_media_permissions::SystemVideoCapturePermissionBlocked();
      } else {
        DCHECK_EQ(system_video_permission, SystemPermission::kAllowed);
        content_settings::UpdateLocationBarUiForWebContents(web_contents);
      }
    }
  }
#endif  // BUILDFLAG(IS_MAC)

  // Add dismissed requests to `recent_dismissals_`.
  if (final_result ==
      blink::mojom::MediaStreamRequestResult::PERMISSION_DISMISSED) {
    bool has_audio = request_it->second.request.audio_type !=
                     blink::mojom::MediaStreamType::NO_SERVICE;
    bool has_video = request_it->second.request.video_type !=
                     blink::mojom::MediaStreamType::NO_SERVICE;
    recent_dismissals_[web_contents].push_back(
        {request_it->second.request.security_origin, final_result,
         base::TimeTicks::Now(), has_audio, has_video});
  }

  MediaResponseCallback callback = std::move(request_it->second.callback);
  requests_map.erase(request_it);

  if (!requests_map.empty()) {
    // Post a task to process next queued request. It has to be done
    // asynchronously to make sure that calling infobar is not destroyed until
    // after this function returns.
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(
            &PermissionBubbleMediaAccessHandler::ProcessQueuedAccessRequest,
            weak_factory_.GetWeakPtr(), base::UnsafeDangling(web_contents)));
  }

  if (final_result != blink::mojom::MediaStreamRequestResult::OK) {
    std::move(callback).Run(blink::mojom::StreamDevicesSet(), final_result,
                            std::move(ui));
    return;
  }

  std::move(callback).Run(stream_devices_set, final_result, std::move(ui));
}

void PermissionBubbleMediaAccessHandler::WebContentsDestroyed(
    content::WebContents* web_contents) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  pending_requests_.erase(web_contents);
  recent_dismissals_.erase(web_contents);
}
