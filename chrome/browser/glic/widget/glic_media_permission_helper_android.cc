// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_media_permission_helper_android.h"

#include <cstddef>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/file_select_helper.h"
#include "chrome/browser/glic/android/glic_helper_android.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "components/permissions/permission_recovery_success_rate_tracker.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/base/mime_util.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"

namespace glic {

namespace {

// Returns whether a media capture request for this file chooser would open the
// camera rather than a sound recorder: it accepts images or videos (as MIME
// types or file extensions), or any type (Android's file chooser then captures
// a photo). Matches SelectFileDialog.java.
bool IsCameraCaptureRequest(const blink::mojom::FileChooserParams& params) {
  bool has_type = false;
  for (const std::u16string& accept_type : params.accept_types) {
    // Like SelectFileDialog.java, treat anything that isn't a MIME type as a
    // file extension, and ignore it if there's no extension.
    std::string type = base::UTF16ToUTF8(accept_type);
    std::string mime_type;
    size_t slash = type.find('/');
    if (slash != std::string::npos && slash > 0 && slash + 1 < type.size()) {
      mime_type = type;
    } else {
      size_t dot = type.rfind('.');
      if (dot == std::string::npos || dot + 1 == type.size()) {
        continue;
      }
      net::GetWellKnownMimeTypeFromExtension(type.substr(dot + 1), &mime_type);
    }
    has_type = true;
    if (mime_type == "*/*" ||
        base::StartsWith(mime_type, "image/",
                         base::CompareCase::INSENSITIVE_ASCII) ||
        base::StartsWith(mime_type, "video/",
                         base::CompareCase::INSENSITIVE_ASCII)) {
      return true;
    }
  }
  return !has_type;
}

// Returns the frame of `document` if it can still show a file chooser after an
// asynchronous permission prompt, or null.
content::RenderFrameHost* GetLiveFrame(
    const content::WeakDocumentPtr& document) {
  content::RenderFrameHost* render_frame_host =
      document.AsRenderFrameHostIfValid();
  if (!render_frame_host || !render_frame_host->IsRenderFrameLive() ||
      !render_frame_host->IsActive()) {
    return nullptr;
  }
  return render_frame_host;
}

// Wraps `callback`, which is bound to a WeakPtr, for a permission prompt that
// can outlive the GlicMediaPermissionHelper. `listener` is cancelled if
// `callback` can't run.
template <typename Result>
base::OnceCallback<void(Result)> WrapCameraPermissionCallback(
    scoped_refptr<content::FileSelectListener> listener,
    base::OnceCallback<void(scoped_refptr<content::FileSelectListener>, Result)>
        callback) {
  return base::BindOnce(
      [](scoped_refptr<content::FileSelectListener> listener,
         base::OnceCallback<void(scoped_refptr<content::FileSelectListener>,
                                 Result)> callback,
         Result result) {
        if (callback.IsCancelled()) {
          listener->FileSelectionCanceled();
          return;
        }
        std::move(callback).Run(std::move(listener), result);
      },
      std::move(listener), std::move(callback));
}

}  // namespace

GlicMediaPermissionHelper::GlicMediaPermissionHelper(
    Profile* profile,
    base::RepeatingClosure on_prompt_finished)
    : profile_(profile), on_prompt_finished_(std::move(on_prompt_finished)) {
  CHECK(on_prompt_finished_);
}

GlicMediaPermissionHelper::~GlicMediaPermissionHelper() = default;

void GlicMediaPermissionHelper::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  // Keep the panel from being treated as backgrounded while a permission prompt
  // (Chrome's or the OS's) sits in front of the window. Activation is re-synced
  // once the request completes.
  is_requesting_media_permission_ = true;

  ui::WindowAndroid* window_android =
      web_contents ? web_contents->GetTopLevelNativeWindow() : nullptr;
  MicPermissionUi* mic_permission_ui = GetMicPermissionUi();
  if (window_android && mic_permission_ui &&
      blink::IsAudioInputMediaType(request.audio_type) &&
      (!IsMicSettingEnabled() ||
       !mic_permission_ui->HasMicOsPermission(window_android))) {
    // Explain why Gemini needs the microphone before asking for the OS
    // permission. Android limits how often its prompt can be shown, so get the
    // user's intent first. Chrome's dialog is dismissed before the OS prompt is
    // shown, so a user who accepts here can still deny the OS prompt.
    mic_permission_ui->ShowMicPermissionDialog(
        window_android,
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            base::BindOnce(
                &GlicMediaPermissionHelper::OnMicPermissionDialogResult,
                weak_ptr_factory_.GetWeakPtr(), web_contents->GetWeakPtr(),
                request, std::move(callback)),
            false));
    return;
  }

  if (blink::IsAudioInputMediaType(request.audio_type) &&
      !IsMicSettingEnabled()) {
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED);
    return;
  }

  RequestSystemMediaAccessPermission(web_contents, request,
                                     std::move(callback));
}

void GlicMediaPermissionHelper::OnMicPermissionDialogResult(
    base::WeakPtr<content::WebContents> web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback,
    bool allowed) {
  if (!allowed) {
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED);
    return;
  }
  MicPermissionUi* mic_permission_ui = GetMicPermissionUi();
  if (!web_contents || !mic_permission_ui) {
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER);
    return;
  }

  content::WebContents* contents = web_contents.get();
  if (mic_permission_ui->HasMicOsPermission(
          contents->GetTopLevelNativeWindow())) {
    RequestSystemMediaAccessPermission(contents, request, std::move(callback));
    return;
  }

  // Request the OS permission directly rather than through
  // MediaCaptureDevicesDispatcher: with GlicNoWebview,
  // GlicPwcPermissionDelegate grants the mic, which skips Chrome's usual prompt
  // for missing Android permissions.
  mic_permission_ui->RequestMicOsPermission(
      contents->GetTopLevelNativeWindow(),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(&GlicMediaPermissionHelper::OnMicOsPermissionResult,
                         weak_ptr_factory_.GetWeakPtr(),
                         std::move(web_contents), request, std::move(callback)),
          false));
}

void GlicMediaPermissionHelper::OnMicOsPermissionResult(
    base::WeakPtr<content::WebContents> web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback,
    bool granted) {
  if (!web_contents) {
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER);
    return;
  }
  if (!granted) {
    if (MicPermissionUi* mic_permission_ui = GetMicPermissionUi()) {
      mic_permission_ui->ShowMicDisabledSnackbar(
          web_contents->GetTopLevelNativeWindow());
    }
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
    return;
  }

  RequestSystemMediaAccessPermission(web_contents.get(), request,
                                     std::move(callback));
}

MicPermissionUi* GlicMediaPermissionHelper::GetMicPermissionUi() {
  if (mic_permission_ui_for_testing_) {
    return mic_permission_ui_for_testing_;
  }
  GlicKeyedService* service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile_);
  return service ? &service->GetMicPermissionUi() : nullptr;
}

bool GlicMediaPermissionHelper::IsMicSettingEnabled() const {
  return !GlicGlobalEnabling::IsGlicVoiceEnabled() ||
         (profile_ &&
          profile_->GetPrefs()->GetBoolean(prefs::kGlicMicrophoneEnabled));
}

void GlicMediaPermissionHelper::RequestSystemMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  if (web_contents) {
    permissions::PermissionRecoverySuccessRateTracker::CreateForWebContents(
        web_contents);
  }
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request,
      base::BindOnce(&GlicMediaPermissionHelper::OnMediaAccessPermissionResult,
                     weak_ptr_factory_.GetWeakPtr(),
                     web_contents ? web_contents->GetWeakPtr() : nullptr,
                     request.audio_type, std::move(callback)),
      nullptr);
}

void GlicMediaPermissionHelper::OnMediaAccessPermissionResult(
    base::WeakPtr<content::WebContents> web_contents,
    blink::mojom::MediaStreamType audio_type,
    content::MediaResponseCallback callback,
    const blink::mojom::StreamDevicesSet& stream_devices_set,
    blink::mojom::MediaStreamRequestResult result,
    std::unique_ptr<content::MediaStreamUI> ui) {
  is_requesting_media_permission_ = false;
  if (blink::IsAudioInputMediaType(audio_type)) {
    if (result == blink::mojom::MediaStreamRequestResult::OK) {
      if (!IsMicSettingEnabled() && profile_) {
        profile_->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, true);
        base::RecordAction(
            base::UserMetricsAction("GlicMicrophonePermissionEnabled"));
      }
    } else if (web_contents) {
      // Covers failures after the checks above, e.g. the OS permission was
      // revoked mid-request. The snackbar is only shown if the OS permission is
      // missing.
      if (MicPermissionUi* mic_permission_ui = GetMicPermissionUi()) {
        mic_permission_ui->ShowMicDisabledSnackbar(
            web_contents->GetTopLevelNativeWindow());
      }
    }
  }
  std::move(callback).Run(stream_devices_set, result, std::move(ui));
  on_prompt_finished_.Run();
}

void GlicMediaPermissionHelper::RejectMediaAccessRequest(
    content::MediaResponseCallback callback,
    blink::mojom::MediaStreamRequestResult result) {
  is_requesting_media_permission_ = false;
  std::move(callback).Run(blink::mojom::StreamDevicesSet(), result, nullptr);
  on_prompt_finished_.Run();
}

bool GlicMediaPermissionHelper::IsShowingPermissionPrompt() const {
  return is_requesting_media_permission_ || camera_permission_prompts_ > 0;
}

bool GlicMediaPermissionHelper::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  if (blink::IsAudioInputMediaType(type) && !IsMicSettingEnabled()) {
    return false;
  }
  return MediaCaptureDevicesDispatcher::GetInstance()
      ->CheckMediaAccessPermission(render_frame_host, security_origin, type);
}

void GlicMediaPermissionHelper::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  // `use_media_capture` is set by <input capture>, which the "+" menu's camera
  // option uses to open the device camera. Before opening it, ask the user to
  // turn on camera access for Glic if it's off, then make sure Android's CAMERA
  // permission is granted.
  if (!params.use_media_capture || !IsCameraCaptureRequest(params) ||
      !profile_ ||
      !base::FeatureList::IsEnabled(features::kGlicCameraSetting)) {
    FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                     params);
    return;
  }
  if (profile_->GetPrefs()->GetBoolean(prefs::kGlicCameraEnabled)) {
    RunCameraFileChooserIfOsPermitted(render_frame_host->GetWeakDocumentPtr(),
                                      std::move(listener), params.Clone());
    return;
  }
  MicPermissionUi* permission_ui = GetMicPermissionUi();
  if (!permission_ui) {
    listener->FileSelectionCanceled();
    return;
  }
  ui::WindowAndroid* window_android =
      content::WebContents::FromRenderFrameHost(render_frame_host)
          ->GetTopLevelNativeWindow();
  if (profile_->GetPrefs()->GetBoolean(
          prefs::kGlicCameraPermissionDialogDeclined)) {
    // The user already said no in Chrome's dialog, so point them to the camera
    // setting instead of asking again.
    permission_ui->ShowCameraDisabledSnackbar(window_android,
                                              /*open_glic_settings=*/true);
    listener->FileSelectionCanceled();
    return;
  }
  // Keep the dialog from being treated as backgrounding the panel.
  ++camera_permission_prompts_;
  permission_ui->ShowCameraPermissionDialog(
      window_android,
      WrapCameraPermissionCallback(
          std::move(listener),
          base::BindOnce(
              &GlicMediaPermissionHelper::OnCameraPermissionDialogResult,
              weak_ptr_factory_.GetWeakPtr(),
              render_frame_host->GetWeakDocumentPtr(), params.Clone())));
}

void GlicMediaPermissionHelper::OnCameraPermissionDialogResult(
    content::WeakDocumentPtr document,
    blink::mojom::FileChooserParamsPtr params,
    scoped_refptr<content::FileSelectListener> listener,
    CameraDialogResult result) {
  if (result != CameraDialogResult::kAllowed) {
    if (result == CameraDialogResult::kDeclined) {
      profile_->GetPrefs()->SetBoolean(
          prefs::kGlicCameraPermissionDialogDeclined, true);
    }
    listener->FileSelectionCanceled();
  } else {
    PrefService* pref_service = profile_->GetPrefs();
    pref_service->SetBoolean(prefs::kGlicCameraEnabled, true);
    pref_service->ClearPref(prefs::kGlicCameraPermissionDialogDeclined);
    RunCameraFileChooserIfOsPermitted(std::move(document), std::move(listener),
                                      std::move(params));
  }
  // Last, so that a prompt started above keeps the panel from being treated
  // as backgrounded in between.
  --camera_permission_prompts_;
  on_prompt_finished_.Run();
}

void GlicMediaPermissionHelper::RunCameraFileChooserIfOsPermitted(
    content::WeakDocumentPtr document,
    scoped_refptr<content::FileSelectListener> listener,
    blink::mojom::FileChooserParamsPtr params) {
  content::RenderFrameHost* render_frame_host = GetLiveFrame(document);
  MicPermissionUi* permission_ui = GetMicPermissionUi();
  if (!render_frame_host || !permission_ui) {
    listener->FileSelectionCanceled();
    return;
  }
  ui::WindowAndroid* window_android =
      content::WebContents::FromRenderFrameHost(render_frame_host)
          ->GetTopLevelNativeWindow();
  if (permission_ui->HasCameraOsPermission(window_android)) {
    FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                     *params);
    return;
  }
  if (!permission_ui->CanRequestCameraOsPermission(window_android)) {
    // Android won't show its prompt anymore (e.g. the user denied it twice),
    // so point the user to Android settings instead.
    permission_ui->ShowCameraDisabledSnackbar(window_android,
                                              /*open_glic_settings=*/false);
    listener->FileSelectionCanceled();
    return;
  }
  ++camera_permission_prompts_;
  permission_ui->RequestCameraOsPermission(
      window_android,
      WrapCameraPermissionCallback(
          std::move(listener),
          base::BindOnce(&GlicMediaPermissionHelper::OnCameraOsPermissionResult,
                         weak_ptr_factory_.GetWeakPtr(), std::move(document),
                         std::move(params))));
}

void GlicMediaPermissionHelper::OnCameraOsPermissionResult(
    content::WeakDocumentPtr document,
    blink::mojom::FileChooserParamsPtr params,
    scoped_refptr<content::FileSelectListener> listener,
    bool granted) {
  --camera_permission_prompts_;
  on_prompt_finished_.Run();
  content::RenderFrameHost* render_frame_host = GetLiveFrame(document);
  if (!granted || !render_frame_host) {
    listener->FileSelectionCanceled();
    return;
  }
  FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                   *params);
}

}  // namespace glic
