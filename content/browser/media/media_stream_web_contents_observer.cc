// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/media_stream_web_contents_observer.h"

#include <utility>

#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"

namespace content {

MediaStreamWebContentsObserver::MediaStreamWebContentsObserver(
    GlobalRenderFrameHostId render_frame_host_id,
    WebContents* web_contents,
    base::RepeatingClosure focus_callback)
    : WebContentsObserver(web_contents),
      render_frame_host_id_(render_frame_host_id),
      on_focus_callback_(std::move(focus_callback)) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
}

MediaStreamWebContentsObserver::~MediaStreamWebContentsObserver() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  on_focus_callback_.Reset();
  Observe(nullptr);
}

void MediaStreamWebContentsObserver::OnWebContentsFocused(
    RenderWidgetHost* render_widget_host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  RenderFrameHost* const render_frame_host =
      RenderFrameHost::FromID(render_frame_host_id_);
  if (render_frame_host && render_frame_host->IsActive() &&
      on_focus_callback_) {
    on_focus_callback_.Run();
  }
}

}  // namespace content
