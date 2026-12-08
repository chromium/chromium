// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_MEDIA_CAPTURE_SCREENSHOT_CAPTURE_REQUEST_IMPL_H_
#define CONTENT_BROWSER_MEDIA_CAPTURE_SCREENSHOT_CAPTURE_REQUEST_IMPL_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "content/common/content_export.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/desktop_media_id.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"

namespace content::desktop_capture {

// Internal factory that creates an in-flight screenshot capture request.
CONTENT_EXPORT std::unique_ptr<ScreenshotCaptureRequest>
CreateScreenshotCaptureRequest(
    DesktopMediaID source,
    base::OnceCallback<void(const ::SkBitmap&)> callback);

// Internal factory that retains a native screen capture picker session.
CONTENT_EXPORT std::unique_ptr<RetainedNativeScreenCaptureSession>
CreateRetainedNativeScreenCaptureSession(DesktopMediaID source,
                                         base::TimeDelta idle_timeout);

// Sets a custom DesktopCapturer implementation for testing.
CONTENT_EXPORT void SetDesktopCapturerForTesting(  // IN-TEST
    std::unique_ptr<webrtc::DesktopCapturer> capturer);

using OpenNativePickerCallbackForTesting = base::RepeatingCallback<void(
    content::DesktopMediaID::Type type,
    base::OnceCallback<void(DesktopMediaID::Id)> created_callback,
    base::OnceCallback<void(webrtc::DesktopCapturer::Source)> picker_callback,
    base::OnceCallback<void()> cancel_callback,
    base::OnceCallback<void()> error_callback)>;

// Sets a custom OpenNativeScreenCapturePicker callback implementation for
// testing.
CONTENT_EXPORT void
SetOpenNativeScreenCapturePickerCallbackForTesting(  // IN-TEST
    OpenNativePickerCallbackForTesting callback);

#if !BUILDFLAG(IS_IOS)
using RetainNativeScreenCaptureSessionCallbackForTesting =
    base::RepeatingCallback<std::unique_ptr<RetainedNativeScreenCaptureSession>(
        DesktopMediaID source,
        base::TimeDelta idle_timeout)>;

// Sets a custom RetainNativeScreenCaptureSession() implementation for testing.
//
// Preconditions (enforced via `CHECK`):
// - Must be called on `BrowserThread::UI` whenever `BrowserThread::UI` is
//   initialized.
// - A non-null `callback` must not be installed while another callback is
//   already active; pass a null callback to clear it first.
CONTENT_EXPORT void
SetRetainNativeScreenCaptureSessionCallbackForTesting(  // IN-TEST
    RetainNativeScreenCaptureSessionCallbackForTesting callback);
#endif  // !BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_MAC)
// Scoped override of the `base::mac::MacOSVersion()` value checked by
// `CreateRetainedNativeScreenCaptureSession()` for testing. Passing
// `std::nullopt` restores the host's real OS version for the lifetime of this
// object; destroying it restores whatever override (if any) was active before.
// Instances must be constructed and destroyed on `BrowserThread::UI` (whenever
// `BrowserThread::UI` is initialized) in reverse construction (LIFO) order so
// overlapping lifetimes cannot clobber an outer override.
class CONTENT_EXPORT ScopedMacOSVersionOverrideForTesting {
 public:
  explicit ScopedMacOSVersionOverrideForTesting(
      std::optional<int> macos_version);
  ScopedMacOSVersionOverrideForTesting(
      const ScopedMacOSVersionOverrideForTesting&) = delete;
  ScopedMacOSVersionOverrideForTesting& operator=(
      const ScopedMacOSVersionOverrideForTesting&) = delete;
  ~ScopedMacOSVersionOverrideForTesting();

 private:
  const std::optional<int> previous_version_;
};
#endif  // BUILDFLAG(IS_MAC)

}  // namespace content::desktop_capture

#endif  // CONTENT_BROWSER_MEDIA_CAPTURE_SCREENSHOT_CAPTURE_REQUEST_IMPL_H_
