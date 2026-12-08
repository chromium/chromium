// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/video_texture_publisher/video_texture_publisher.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "components/video_texture_publisher/switches.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "media/base/video_types.h"
#include "media/capture/mojom/video_capture_buffer.mojom.h"
#include "media/capture/mojom/video_capture_types.mojom.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/switches.h"

namespace video_texture_publisher {

namespace {

// Fallback capture resolution range (64x64 up to 8K UHD) used only when the
// initial `RenderWidgetHostView` viewport bounds are not yet populated at
// start.
constexpr gfx::Size kDefaultMinCaptureSize(64, 64);
constexpr gfx::Size kDefaultMaxCaptureSize(7680, 4320);

bool g_cli_share_name_claimed = false;

}  // namespace

// static
void VideoTexturePublisher::ResetClaimedSwitchForTesting() {
  g_cli_share_name_claimed = false;
}

// static
bool VideoTexturePublisher::IsAllowedForBrowserContext(
    content::BrowserContext& browser_context) {
  if (!browser_context.IsOffTheRecord()) {
    return true;
  }
  const base::CommandLine& command_line =
      CHECK_DEREF(base::CommandLine::ForCurrentProcess());
  return command_line.HasSwitch(::switches::kHeadless);
}

// static
std::unique_ptr<VideoTexturePublisher> VideoTexturePublisher::MaybeCreate(
    content::WebContents& web_contents) {
  if (g_cli_share_name_claimed) {
    return nullptr;
  }
  CHECK(web_contents.GetBrowserContext());
  if (!IsAllowedForBrowserContext(*web_contents.GetBrowserContext())) {
    return nullptr;
  }

  std::optional<VideoTexturePublisherConfig> config =
      VideoTexturePublisherConfig::CreateFromCommandLine();
  if (!config) {
    return nullptr;
  }

  // Check the Finch kill-switch only after confirming texture sharing was
  // requested so normal tabs without `--video-texture-share-name` do not
  // query `FeatureList` or activate a field trial group.
  if (!base::FeatureList::IsEnabled(features::kVideoTexturePublisher)) {
    return nullptr;
  }

  g_cli_share_name_claimed = true;
  return std::make_unique<VideoTexturePublisher>(web_contents,
                                                 std::move(*config));
}

// static
std::unique_ptr<VideoTexturePublisher> VideoTexturePublisher::MaybeCreate(
    content::WebContents& web_contents,
    VideoTexturePublisherConfig config) {
  CHECK(web_contents.GetBrowserContext());
  if (!IsAllowedForBrowserContext(*web_contents.GetBrowserContext())) {
    return nullptr;
  }

  if (!base::FeatureList::IsEnabled(features::kVideoTexturePublisher)) {
    return nullptr;
  }

  return std::make_unique<VideoTexturePublisher>(web_contents,
                                                 std::move(config));
}

VideoTexturePublisher::VideoTexturePublisher(content::WebContents& web_contents,
                                             VideoTexturePublisherConfig config)
    : config_(std::move(config)) {
  AttachToWebContents(web_contents);
}

VideoTexturePublisher::~VideoTexturePublisher() {
  StopCapturer();
  capture_handle_.RunAndReset();
}

void VideoTexturePublisher::ObserveWebContents(
    content::WebContents& new_contents) {
  if (web_contents() == &new_contents) {
    return;
  }
  StopCapturer();
  capture_handle_.RunAndReset();
  AttachToWebContents(new_contents);
}

void VideoTexturePublisher::AttachToWebContents(
    content::WebContents& target_contents) {
  Observe(&target_contents);
  // Allow transparent CSS backgrounds to pass alpha through to GPU texture
  // receivers.
  target_contents.SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
  capture_handle_ = target_contents.IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/true,
      /*is_activity=*/true);
  EnsureCapturerStarted();
}

void VideoTexturePublisher::OnBoundsChanged(const gfx::Size& size) {
  if (size.IsEmpty()) {
    return;
  }
  explicit_bounds_set_ = true;
  if (size == current_capture_size_) {
    return;
  }
  current_capture_size_ = size;
  if (web_contents()) {
    if (content::RenderWidgetHostView* rwhv =
            web_contents()->GetRenderWidgetHostView()) {
      rwhv->SetSize(size);
    }
  }
  if (capturer_) {
    capturer_->SetResolutionConstraints(size, size,
                                        /*use_fixed_aspect_ratio=*/false);
    capturer_->RequestRefreshFrame();
  } else {
    EnsureCapturerStarted();
  }
}

void VideoTexturePublisher::RenderViewReady() {
  EnsureCapturerStarted();
}

void VideoTexturePublisher::RenderFrameHostChanged(
    content::RenderFrameHost* old_host,
    content::RenderFrameHost* new_host) {
  StopCapturer();
  EnsureCapturerStarted();
}

void VideoTexturePublisher::PrimaryMainFrameWasResized(bool width_changed) {
  UpdateCaptureSizeFromView();
}

void VideoTexturePublisher::FrameSizeChanged(
    content::RenderFrameHost* render_frame_host,
    const gfx::Size& frame_size) {
  if (render_frame_host && render_frame_host->IsInPrimaryMainFrame()) {
    UpdateCaptureSizeFromView();
  }
}

void VideoTexturePublisher::UpdateCaptureSizeFromView() {
  if (explicit_bounds_set_ || !web_contents()) {
    return;
  }
  content::RenderWidgetHostView* rwhv =
      web_contents()->GetRenderWidgetHostView();
  if (!rwhv) {
    return;
  }

  gfx::Size view_size = rwhv->GetVisibleViewportSizeDevicePx();
  if (view_size.IsEmpty()) {
    view_size = web_contents()->GetContainerBounds().size();
  }
  if (view_size.IsEmpty() || view_size == current_capture_size_) {
    return;
  }

  current_capture_size_ = view_size;
  if (capturer_) {
    capturer_->SetResolutionConstraints(view_size, view_size,
                                        /*use_fixed_aspect_ratio=*/false);
    capturer_->RequestRefreshFrame();
  } else {
    EnsureCapturerStarted();
  }
}

void VideoTexturePublisher::EnsureCapturerStarted() {
  if (capturer_ || !web_contents()) {
    return;
  }

  content::RenderWidgetHostView* rwhv =
      web_contents()->GetRenderWidgetHostView();
  if (!rwhv) {
    return;
  }

  gfx::Size view_size = current_capture_size_;
  if (explicit_bounds_set_ && !view_size.IsEmpty()) {
    // In standalone headless_shell (especially on macOS where there is no
    // NSWindow), newly created RenderWidgetHostViews after navigation need
    // explicit bounds propagation to produce compositor frames.
    rwhv->SetSize(view_size);
  } else {
    view_size = rwhv->GetVisibleViewportSizeDevicePx();
    if (view_size.IsEmpty()) {
      view_size = web_contents()->GetContainerBounds().size();
    }
    if (!view_size.IsEmpty()) {
      current_capture_size_ = view_size;
    }
  }
  web_contents()->WasShown();

  capturer_ = rwhv->CreateVideoCapturer();
  CHECK(capturer_);

  capturer_->SetFormat(media::PIXEL_FORMAT_ARGB);
  capturer_->SetMinCapturePeriod(base::Microseconds(
      base::Time::kMicrosecondsPerSecond / config_.target_fps()));
  capturer_->SetMinSizeChangePeriod(base::TimeDelta());
  capturer_->SetAutoThrottlingEnabled(false);

  if (!view_size.IsEmpty()) {
    capturer_->SetResolutionConstraints(view_size, view_size,
                                        /*use_fixed_aspect_ratio=*/false);
  } else {
    capturer_->SetResolutionConstraints(kDefaultMinCaptureSize,
                                        kDefaultMaxCaptureSize,
                                        /*use_fixed_aspect_ratio=*/false);
  }

  // Request GPU-backed SharedImage native handles (DXGI_SHARED_HANDLE on
  // Windows, IOSurfaceRef on macOS, NativePixmap DMA-BUF on Linux) without
  // CPU-mappable linear buffer constraints.
  capturer_->Start(
      this,
      viz::mojom::BufferFormatPreference::kPreferSharedImageWithNativeHandle);
  capturer_->RequestRefreshFrame();
}

void VideoTexturePublisher::StopCapturer() {
  if (in_flight_frame_callbacks_.is_bound()) {
    in_flight_frame_callbacks_->Done();
    in_flight_frame_callbacks_.reset();
  }
  if (capturer_) {
    capturer_->StopAndResetConsumer();
    capturer_.reset();
  }
}

void VideoTexturePublisher::OnFrameCaptured(
    media::mojom::VideoBufferHandlePtr data,
    media::mojom::VideoFrameInfoPtr info,
    const gfx::Rect& content_rect,
    mojo::PendingRemote<viz::mojom::FrameSinkVideoConsumerFrameCallbacks>
        callbacks) {
  CHECK(data);
  CHECK(info);
  TRACE_EVENT2("gpu.capture", "VideoTexturePublisher::OnFrameCaptured", "width",
               info->coded_size.width(), "height", info->coded_size.height());
  mojo::Remote<viz::mojom::FrameSinkVideoConsumerFrameCallbacks>
      callbacks_remote(std::move(callbacks));

  if (content_rect.IsEmpty()) {
    if (callbacks_remote.is_bound()) {
      callbacks_remote->Done();
    }
    return;
  }

  if (data->is_gpu_memory_buffer_handle()) {
    ++frame_counter_;
  } else if (!logged_non_gpu_buffer_warning_) {
    logged_non_gpu_buffer_warning_ = true;
    LOG(WARNING) << "Received non-GPU VideoBufferHandle (which="
                 << static_cast<int>(data->which()) << ") for '"
                 << config_.sender_name() << "'.";
  }

  if (callbacks_remote.is_bound()) {
    callbacks_remote->Done();
  }
}

void VideoTexturePublisher::OnNewCaptureVersion(
    const media::CaptureVersion& capture_version) {}

void VideoTexturePublisher::OnFrameWithEmptyRegionCapture() {}

void VideoTexturePublisher::OnStopped() {}

void VideoTexturePublisher::OnLog(const std::string& message) {}

}  // namespace video_texture_publisher
