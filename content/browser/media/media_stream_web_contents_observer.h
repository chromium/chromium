// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_MEDIA_MEDIA_STREAM_WEB_CONTENTS_OBSERVER_H_
#define CONTENT_BROWSER_MEDIA_MEDIA_STREAM_WEB_CONTENTS_OBSERVER_H_

#include "base/functional/callback.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"

namespace content {

// Runs `focus_callback` when the WebContents of a `RenderFrameHost` gets focus.
// `MediaStreamDispatcherHost` uses it to start the requests that wait for
// focus. The callback only runs while the `RenderFrameHost` identified by
// `render_frame_host_id` is active, so that the requests of a document that is
// not active, such as one in the back/forward cache, are not started.
class MediaStreamWebContentsObserver final : public WebContentsObserver {
 public:
  MediaStreamWebContentsObserver(GlobalRenderFrameHostId render_frame_host_id,
                                 WebContents* web_contents,
                                 base::RepeatingClosure focus_callback);
  ~MediaStreamWebContentsObserver() override;

  // WebContentsObserver implementation.
  void OnWebContentsFocused(RenderWidgetHost* render_widget_host) override;

 private:
  const GlobalRenderFrameHostId render_frame_host_id_;
  base::RepeatingClosure on_focus_callback_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_MEDIA_MEDIA_STREAM_WEB_CONTENTS_OBSERVER_H_
