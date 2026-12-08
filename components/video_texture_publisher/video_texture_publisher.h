// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VIDEO_TEXTURE_PUBLISHER_VIDEO_TEXTURE_PUBLISHER_H_
#define COMPONENTS_VIDEO_TEXTURE_PUBLISHER_VIDEO_TEXTURE_PUBLISHER_H_

#include <stdint.h>

#include <memory>
#include <string>

#include "base/functional/callback_helpers.h"
#include "components/video_texture_publisher/video_texture_publisher_config.h"
#include "components/viz/host/client_frame_sink_video_capturer.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/viz/privileged/mojom/compositing/frame_sink_video_capture.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace content {
class BrowserContext;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace video_texture_publisher {

// Captures GPU-backed SharedImage frames from a `WebContents` via Viz
// `ClientFrameSinkVideoCapturer` and publishes their native OS GPU handles
// directly to local zero-copy texture receivers (Spout2 on Windows, Syphon /
// IOSurface on macOS) without CPU pixel readback.
class VideoTexturePublisher : public content::WebContentsObserver,
                              public viz::mojom::FrameSinkVideoConsumer {
 public:
  // Returns true if video texture publishing is allowed for `browser_context`.
  // Interactive Off-The-Record contexts are blocked unless running with
  // `--headless`.
  static bool IsAllowedForBrowserContext(
      content::BrowserContext& browser_context);

  // Creates a `VideoTexturePublisher` for `web_contents` when
  // `--video-texture-share-name` is passed on the process command line,
  // `IsAllowedForBrowserContext()` permits publishing, and the
  // `kVideoTexturePublisher` kill-switch is enabled. The CLI switch binds at
  // most once to the first eligible `WebContents`; subsequent calls return
  // `nullptr`.
  static std::unique_ptr<VideoTexturePublisher> MaybeCreate(
      content::WebContents& web_contents);

  // Creates a `VideoTexturePublisher` for `web_contents` using an explicit
  // `config` when `IsAllowedForBrowserContext()` permits publishing and the
  // `kVideoTexturePublisher` kill-switch is enabled.
  static std::unique_ptr<VideoTexturePublisher> MaybeCreate(
      content::WebContents& web_contents,
      VideoTexturePublisherConfig config);

  VideoTexturePublisher(content::WebContents& web_contents,
                        VideoTexturePublisherConfig config);

  VideoTexturePublisher(const VideoTexturePublisher&) = delete;
  VideoTexturePublisher& operator=(const VideoTexturePublisher&) = delete;

  ~VideoTexturePublisher() override;

  // Rebinds the publisher to a replacement `WebContents` when a tab swaps its
  // underlying `WebContents` on discard, preserving the active channel name.
  void ObserveWebContents(content::WebContents& new_contents);

  // Explicitly overrides the capture resolution constraints when a headless
  // virtual window's bounds change.
  void OnBoundsChanged(const gfx::Size& size);

  uint64_t frame_counter_for_testing() const { return frame_counter_; }
  static void ResetClaimedSwitchForTesting();

 private:
  // content::WebContentsObserver:
  void RenderViewReady() override;
  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override;
  void PrimaryMainFrameWasResized(bool width_changed) override;
  void FrameSizeChanged(content::RenderFrameHost* render_frame_host,
                        const gfx::Size& frame_size) override;

  // viz::mojom::FrameSinkVideoConsumer:
  void OnFrameCaptured(
      media::mojom::VideoBufferHandlePtr data,
      media::mojom::VideoFrameInfoPtr info,
      const gfx::Rect& content_rect,
      mojo::PendingRemote<viz::mojom::FrameSinkVideoConsumerFrameCallbacks>
          callbacks) override;
  void OnNewCaptureVersion(
      const media::CaptureVersion& capture_version) override;
  void OnFrameWithEmptyRegionCapture() override;
  void OnStopped() override;
  void OnLog(const std::string& message) override;

  void AttachToWebContents(content::WebContents& target_contents);
  void EnsureCapturerStarted();
  void UpdateCaptureSizeFromView();
  void StopCapturer();

  const VideoTexturePublisherConfig config_;
  bool explicit_bounds_set_ = false;
  bool logged_non_gpu_buffer_warning_ = false;
  gfx::Size current_capture_size_;
  uint64_t frame_counter_ = 0;
  base::ScopedClosureRunner capture_handle_;

  std::unique_ptr<viz::ClientFrameSinkVideoCapturer> capturer_;
  mojo::Remote<viz::mojom::FrameSinkVideoConsumerFrameCallbacks>
      in_flight_frame_callbacks_;
};

}  // namespace video_texture_publisher

#endif  // COMPONENTS_VIDEO_TEXTURE_PUBLISHER_VIDEO_TEXTURE_PUBLISHER_H_
