// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_MEDIA_OBSERVER_H_
#define ANDROID_WEBVIEW_BROWSER_AW_MEDIA_OBSERVER_H_

#include "content/public/browser/media_observer.h"

namespace base {
template <typename T>
class NoDestructor;
}  // namespace base

namespace android_webview {

// Forwards per-device media capture teardown events from content's IO thread to
// the corresponding AwContents's AwMediaCaptureController on the UI thread.
class AwMediaObserver : public content::MediaObserver {
 public:
  static AwMediaObserver& GetInstance();

  AwMediaObserver(const AwMediaObserver&) = delete;
  AwMediaObserver& operator=(const AwMediaObserver&) = delete;

  // content::MediaObserver:
  void OnAudioCaptureDevicesChanged() override;
  void OnVideoCaptureDevicesChanged() override;
  void OnMediaRequestStateChanged(int render_process_id,
                                  int render_frame_id,
                                  int page_request_id,
                                  const GURL& security_origin,
                                  blink::mojom::MediaStreamType stream_type,
                                  content::MediaRequestState state) override;
  void OnCreatingAudioStream(content::ChildProcessId render_process_id,
                             int render_frame_id) override;
  void OnSetCapturingLinkSecured(int render_process_id,
                                 int render_frame_id,
                                 int page_request_id,
                                 blink::mojom::MediaStreamType stream_type,
                                 bool is_secure) override;

 private:
  friend class base::NoDestructor<AwMediaObserver>;

  AwMediaObserver();
  ~AwMediaObserver() override;
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_MEDIA_OBSERVER_H_
