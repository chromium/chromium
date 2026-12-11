// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_DESKTOP_CAPTURE_H_
#define CONTENT_PUBLIC_BROWSER_DESKTOP_CAPTURE_H_

class SkBitmap;

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "content/common/content_export.h"
#include "content/public/browser/desktop_media_id.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_options.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"

#if BUILDFLAG(IS_MAC)
#include <sys/types.h>

#include <string>
#endif

namespace content::desktop_capture {

// Creates a DesktopCaptureOptions with required settings.
CONTENT_EXPORT webrtc::DesktopCaptureOptions CreateDesktopCaptureOptions();

// Creates specific DesktopCapturer with required settings.
CONTENT_EXPORT std::unique_ptr<webrtc::DesktopCapturer> CreateScreenCapturer(
    webrtc::DesktopCaptureOptions options,
    bool for_snapshot);
CONTENT_EXPORT std::unique_ptr<webrtc::DesktopCapturer> CreateWindowCapturer(
    webrtc::DesktopCaptureOptions options);

// Returns whether we can use PipeWire capturer based on:
// 1) We run Linux Wayland session
// 2) WebRTC is built with PipeWire enabled
CONTENT_EXPORT bool CanUsePipeWire();

// Whether the capturer should find windows owned by the current process.
CONTENT_EXPORT bool ShouldEnumerateCurrentProcessWindows();

// Opens the native screen capture picker dialog.
// `type` is the type of the source being selected (screen, window, tab).
// `created_callback` is called after the picker is created to pass the created
// source_id back to the DelegatedSourceListCapturer.
// `picker_callback` is called when a source has been selected.
// `cancel_callback` is called when the picker is closed without selecting a
// source.
// `error_callback` is called if an error occurs when opening the picker.
// Exactly one of `picker_callback`, `cancel_callback` and `error_callback` will
// be called.
CONTENT_EXPORT void OpenNativeScreenCapturePicker(
    content::DesktopMediaID::Type type,
    base::OnceCallback<void(DesktopMediaID::Id)> created_callback,
    base::OnceCallback<void(webrtc::DesktopCapturer::Source)> picker_callback,
    base::OnceCallback<void()> cancel_callback,
    base::OnceCallback<void()> error_callback);

// Makes the native screen capture picker dialog stop observing `source_id` and
// closes the picker dialog if it is not observing anything else.
CONTENT_EXPORT void CloseNativeScreenCapturePicker(DesktopMediaID source_id);

#if BUILDFLAG(IS_MAC)
struct ApplicationAudioCaptureId {
  std::string bundle_id;
  std::optional<pid_t> pid;

  bool operator==(const ApplicationAudioCaptureId& other) const = default;
};

using GetApplicationAudioCaptureIdCallback =
    base::OnceCallback<void(const std::optional<ApplicationAudioCaptureId>&)>;

// Resolves a DesktopMediaID (session or native) into its main
// ApplicationAudioCaptureId. Must be called from a sequenced
// thread. Callback will be invoked on the calling sequence.
CONTENT_EXPORT void GetApplicationAudioCaptureId(
    DesktopMediaID desktop_media_id,
    GetApplicationAudioCaptureIdCallback callback);
#endif  // #if BUILDFLAG(IS_MAC)

// An opaque RAII handle representing an in-flight screenshot capture request.
// Callers retain ownership of this object for the duration of the capture.
// Destroying the handle aborts any pending capture operation and guarantees
// that the completion callback will not be invoked.
class CONTENT_EXPORT ScreenshotCaptureRequest {
 public:
  virtual ~ScreenshotCaptureRequest() = default;
};

// Captures a screenshot from the specified desktop media source. Returns an
// RAII handle representing the in-flight capture request, or nullptr if
// initialization failed (in which case `callback` will not be executed).
// Destructing the handle cancels the capture and prevents `callback` from
// being called.
CONTENT_EXPORT std::unique_ptr<ScreenshotCaptureRequest> CaptureScreenshot(
    DesktopMediaID source,
    base::OnceCallback<void(const ::SkBitmap&)> callback);

// A handle that keeps a native screen capture picker session alive, so that
// the source the user picked can be captured more than once without showing
// the picker again.
//
// Destroying the handle releases the session. Must be used and destroyed on
// the UI thread.
class CONTENT_EXPORT RetainedNativeScreenCaptureSession {
 public:
  virtual ~RetainedNativeScreenCaptureSession() = default;

  // Captures a fresh screenshot of the session, with the same contract as the
  // free function CaptureScreenshot() above (including returning nullptr
  // without invoking `callback` if initialization fails).
  //
  // When a non-null `ScreenshotCaptureRequest` is returned, `callback` is
  // always invoked asynchronously on the UI thread (never synchronously before
  // `CaptureScreenshot()` returns), and the returned request must be destroyed
  // on the UI thread.
  //
  // `callback` receives an empty bitmap if the session can no longer be
  // captured, in which case the caller should destroy this handle and have the
  // user pick a source again.
  //
  // The returned request may outlive this session. Destroying this session does
  // not cancel an in-flight request (only destroying the returned request
  // guarantees `callback` will not run), though releasing the session may cause
  // an in-flight capture to complete with an empty bitmap.
  virtual std::unique_ptr<ScreenshotCaptureRequest> CaptureScreenshot(
      base::OnceCallback<void(const ::SkBitmap&)> callback) = 0;
};

// Retains the native screen capture picker session `source` so that it can be
// captured repeatedly through the returned handle.
//
// The session is released when the handle is destroyed, or once it has gone
// unused for `idle_timeout` (which the platform may shorten). Each
// `CaptureScreenshot()` call resets the `idle_timeout` inactivity window.
//
// Returns nullptr if `source` is not a valid native picker session
// (`IdType::kNativePickerSession` with a non-null id), if `idle_timeout` is not
// positive or is infinite (`base::TimeDelta::Max()`), if `source` is already
// retained, or if the session cannot be retained (in which case the caller
// should capture it once with CaptureScreenshot() instead). Must be called on
// the UI thread.
CONTENT_EXPORT std::unique_ptr<RetainedNativeScreenCaptureSession>
RetainNativeScreenCaptureSession(DesktopMediaID source,
                                 base::TimeDelta idle_timeout);

}  // namespace content::desktop_capture

#endif  // CONTENT_PUBLIC_BROWSER_DESKTOP_CAPTURE_H_
