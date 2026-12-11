// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_WIDGET_GLIC_MEDIA_PERMISSION_HELPER_ANDROID_H_
#define CHROME_BROWSER_GLIC_WIDGET_GLIC_MEDIA_PERMISSION_HELPER_ANDROID_H_

#include <cstdint>
#include <memory>

#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "content/public/browser/media_stream_request.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom-forward.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom-forward.h"

class Profile;

namespace content {
class FileSelectListener;
class RenderFrameHost;
class WeakDocumentPtr;
class WebContents;
}  // namespace content

namespace url {
class Origin;
}  // namespace url

namespace glic {

class MicPermissionUi;
enum class CameraDialogResult : int32_t;

// Handles Android microphone and camera permission flows and file chooser
// camera capture requests.
class GlicMediaPermissionHelper {
 public:
  // `profile` may be null. `on_prompt_finished` must be non-null; it runs each
  // time a prompt closes and may run while another prompt (e.g. the follow-up
  // Android camera prompt) is still showing, so callers should check
  // IsShowingPermissionPrompt().
  GlicMediaPermissionHelper(Profile* profile,
                            base::RepeatingClosure on_prompt_finished);
  GlicMediaPermissionHelper(const GlicMediaPermissionHelper&) = delete;
  GlicMediaPermissionHelper& operator=(const GlicMediaPermissionHelper&) =
      delete;
  ~GlicMediaPermissionHelper();

  void RequestMediaAccessPermission(content::WebContents* web_contents,
                                    const content::MediaStreamRequest& request,
                                    content::MediaResponseCallback callback);
  bool CheckMediaAccessPermission(content::RenderFrameHost* render_frame_host,
                                  const url::Origin& security_origin,
                                  blink::mojom::MediaStreamType type);
  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params);

  // Whether a microphone or camera permission prompt is in front of the window.
  bool IsShowingPermissionPrompt() const;

  void SetMicPermissionUiForTesting(MicPermissionUi* mic_permission_ui) {
    mic_permission_ui_for_testing_ = mic_permission_ui;
  }

 private:
  FRIEND_TEST_ALL_PREFIXES(GlicMediaPermissionHelperAndroidTest,
                           MicPermissionDialogAcceptedAndSystemGranted);
  FRIEND_TEST_ALL_PREFIXES(
      GlicMediaPermissionHelperAndroidTest,
      MicPermissionDialogAcceptedAndSystemGrantedUpdatesMicPref);
  FRIEND_TEST_ALL_PREFIXES(GlicMediaPermissionHelperAndroidTest,
                           MicPermissionDialogAcceptedButSystemDenied);
  FRIEND_TEST_ALL_PREFIXES(
      GlicMediaPermissionHelperAndroidTest,
      MicPermissionDialogAcceptedButSystemDeniedDoesNotUpdateMicPref);

  // Called with the user's answer to Chrome's microphone pre-prompt. Requests
  // the Android RECORD_AUDIO permission when `allowed`, otherwise fails the
  // request.
  void OnMicPermissionDialogResult(
      base::WeakPtr<content::WebContents> web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback,
      bool allowed);

  // Called with the result of the Android RECORD_AUDIO permission request.
  // Continues the request when `granted`, otherwise shows the "microphone
  // disabled" snackbar and fails the request.
  void OnMicOsPermissionResult(base::WeakPtr<content::WebContents> web_contents,
                               const content::MediaStreamRequest& request,
                               content::MediaResponseCallback callback,
                               bool granted);

  // Called with the user's answer to Chrome's camera pre-prompt. Turns the Glic
  // camera setting on and continues to the Android CAMERA permission check if
  // allowed. Otherwise cancels the file chooser, and remembers a "Don't allow"
  // so the next request shows a snackbar instead of the dialog.
  void OnCameraPermissionDialogResult(
      content::WeakDocumentPtr document,
      blink::mojom::FileChooserParamsPtr params,
      scoped_refptr<content::FileSelectListener> listener,
      CameraDialogResult result);

  // Opens the camera if the Android CAMERA permission is granted. Otherwise
  // shows Android's prompt if it can still be shown, or the "camera disabled"
  // snackbar if it can't, and cancels the file chooser.
  void RunCameraFileChooserIfOsPermitted(
      content::WeakDocumentPtr document,
      scoped_refptr<content::FileSelectListener> listener,
      blink::mojom::FileChooserParamsPtr params);

  // Called with the result of the Android CAMERA permission request. Opens the
  // camera when `granted`, otherwise cancels the file chooser.
  void OnCameraOsPermissionResult(
      content::WeakDocumentPtr document,
      blink::mojom::FileChooserParamsPtr params,
      scoped_refptr<content::FileSelectListener> listener,
      bool granted);

  // Returns the GlicKeyedService's microphone and camera permission UI, or null
  // if there is no service.
  MicPermissionUi* GetMicPermissionUi();

  // Returns true when GlicVoice is not enabled on this device or the Glic
  // microphone setting is on.
  bool IsMicSettingEnabled() const;

  // Forwards `request` to MediaCaptureDevicesDispatcher. For the mic, the OS
  // permission is requested beforehand (see OnMicPermissionDialogResult()).
  void RequestSystemMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback);

  // Handles the outcome of the OS permission flow, updating the Glic microphone
  // pref if granted or showing a snackbar if microphone access ended up denied.
  void OnMediaAccessPermissionResult(
      base::WeakPtr<content::WebContents> web_contents,
      blink::mojom::MediaStreamType audio_type,
      content::MediaResponseCallback callback,
      const blink::mojom::StreamDevicesSet& stream_devices_set,
      blink::mojom::MediaStreamRequestResult result,
      std::unique_ptr<content::MediaStreamUI> ui);

  // Fails `callback` with `result` without consulting the OS.
  void RejectMediaAccessRequest(content::MediaResponseCallback callback,
                                blink::mojom::MediaStreamRequestResult result);

  raw_ptr<Profile> profile_;
  base::RepeatingClosure on_prompt_finished_;
  raw_ptr<MicPermissionUi> mic_permission_ui_for_testing_ = nullptr;

  // True while a microphone/camera permission prompt is in front of the
  // window. Deactivation notifications are suppressed during this time so the
  // panel is not treated as backgrounded by the prompt itself.
  bool is_requesting_media_permission_ = false;
  // Number of camera permission prompts for the "+" menu's camera in front of
  // the window, for the same purpose.
  int camera_permission_prompts_ = 0;

  base::WeakPtrFactory<GlicMediaPermissionHelper> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_WIDGET_GLIC_MEDIA_PERMISSION_HELPER_ANDROID_H_
