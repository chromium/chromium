// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_MEDIA_CAPTURE_SCREEN_CAPTURE_KIT_DEVICE_MAC_H_
#define CONTENT_BROWSER_MEDIA_CAPTURE_SCREEN_CAPTURE_KIT_DEVICE_MAC_H_

#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include "base/functional/callback_helpers.h"
#include "content/browser/media/capture/desktop_capture_device_uma_types.h"
#include "content/browser/media/capture/native_screen_capture_picker.h"
#include "content/browser/media/capture/pip_screen_capture_coordinator_proxy.h"
#include "content/common/content_export.h"
#include "content/public/browser/desktop_media_id.h"

namespace media {
class VideoCaptureDevice;
}  // namespace media

namespace content {

// `stop_callback` runs after the stream has finished stopping (or immediately
// when stopped if no stream was started). It does not run if the device is
// destroyed before the stream finishes stopping.
// `teardown_callback` is posted once to the device's task runner when the
// device stops (or is destroyed without stopping), so owners can release
// per-device state even if the launch was aborted.
std::unique_ptr<media::VideoCaptureDevice> CONTENT_EXPORT
CreateScreenCaptureKitDeviceMac(
    const DesktopMediaID& source,
    bool is_native_picker,
    SCContentFilter* filter,
    base::OnceCallback<void(content::DesktopMediaID::Id, SCStream*)>
        stream_created_callback,
    std::unique_ptr<PipScreenCaptureCoordinatorProxy>
        pip_screen_capture_coordinator_proxy,
    base::OnceClosure stop_callback = base::DoNothing(),
    base::OnceClosure teardown_callback = base::NullCallback())
    API_AVAILABLE(macos(13.2));

}  // namespace content

#endif  // CONTENT_BROWSER_MEDIA_CAPTURE_SCREEN_CAPTURE_KIT_DEVICE_MAC_H_
