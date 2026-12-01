// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/capture/screenshot_capture_request_impl.h"

#include "content/public/browser/browser_thread.h"

namespace content::desktop_capture {

// Desktop/window screenshot capture isn't implemented on iOS/tvOS.
std::unique_ptr<ScreenshotCaptureRequest> CreateScreenshotCaptureRequest(
    DesktopMediaID source,
    base::OnceCallback<void(const ::SkBitmap&)> callback) {
  return nullptr;
}

void SetDesktopCapturerForTesting(  // IN-TEST
    std::unique_ptr<webrtc::DesktopCapturer> capturer) {}

std::unique_ptr<RetainedNativeScreenCaptureSession>
CreateRetainedNativeScreenCaptureSession(DesktopMediaID source,
                                         base::TimeDelta idle_timeout) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  return nullptr;
}

}  // namespace content::desktop_capture
