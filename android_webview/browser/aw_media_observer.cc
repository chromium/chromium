// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_media_observer.h"

#include "android_webview/browser/aw_contents.h"
#include "android_webview/browser/aw_media_capture_controller.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/media_request_state.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/child_process_id.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"

namespace android_webview {

namespace {

void OnMediaRequestStateChangedOnUIThread(
    content::GlobalRenderFrameHostId render_frame_host_id,
    int page_request_id,
    blink::mojom::MediaStreamType stream_type,
    content::MediaRequestState state) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromID(render_frame_host_id);
  if (!rfh) {
    return;
  }
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    return;
  }
  AwContents* aw_contents = AwContents::FromWebContents(web_contents);
  if (!aw_contents) {
    return;
  }
  aw_contents->media_capture_controller().OnMediaRequestStateChanged(
      render_frame_host_id, page_request_id, stream_type, state);
}

}  // namespace

// static
AwMediaObserver& AwMediaObserver::GetInstance() {
  static base::NoDestructor<AwMediaObserver> instance;
  return *instance;
}

AwMediaObserver::AwMediaObserver() = default;
AwMediaObserver::~AwMediaObserver() = default;

void AwMediaObserver::OnAudioCaptureDevicesChanged() {}

void AwMediaObserver::OnVideoCaptureDevicesChanged() {}

void AwMediaObserver::OnMediaRequestStateChanged(
    int render_process_id,
    int render_frame_id,
    int page_request_id,
    const GURL& security_origin,
    blink::mojom::MediaStreamType stream_type,
    content::MediaRequestState state) {
  if ((stream_type != blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE &&
       stream_type != blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE) ||
      (state != content::MEDIA_REQUEST_STATE_CLOSING &&
       state != content::MEDIA_REQUEST_STATE_ERROR)) {
    return;
  }

  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&OnMediaRequestStateChangedOnUIThread,
                                content::GlobalRenderFrameHostId(
                                    render_process_id, render_frame_id),
                                page_request_id, stream_type, state));
}

void AwMediaObserver::OnCreatingAudioStream(
    content::ChildProcessId render_process_id,
    int render_frame_id) {}

void AwMediaObserver::OnSetCapturingLinkSecured(
    int render_process_id,
    int render_frame_id,
    int page_request_id,
    blink::mojom::MediaStreamType stream_type,
    bool is_secure) {}

}  // namespace android_webview
