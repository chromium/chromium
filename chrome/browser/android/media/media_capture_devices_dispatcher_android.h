// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_MEDIA_MEDIA_CAPTURE_DEVICES_DISPATCHER_ANDROID_H_
#define CHROME_BROWSER_ANDROID_MEDIA_MEDIA_CAPTURE_DEVICES_DISPATCHER_ANDROID_H_

namespace content {
class WebContents;
}  // namespace content

namespace media_capture_devices_dispatcher_android {

// Stops active media capture for `web_contents` and clears any source-switching
// state.
void NotifyStopped(content::WebContents* web_contents);

// Blocks or unblocks media capture requests on `web_contents` (e.g. while its
// host activity is finishing).
void SetMediaCaptureBlocked(content::WebContents* web_contents, bool blocked);

// Returns true if media capture is blocked on `web_contents` (e.g. while its
// host activity is finishing).
bool IsMediaCaptureBlocked(content::WebContents* web_contents);

}  // namespace media_capture_devices_dispatcher_android

#endif  // CHROME_BROWSER_ANDROID_MEDIA_MEDIA_CAPTURE_DEVICES_DISPATCHER_ANDROID_H_
