// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/picture_in_picture/picture_in_picture_service_impl.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "content/browser/picture_in_picture/video_picture_in_picture_window_controller_impl.h"
#include "content/browser/renderer_host/document_associated_data.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/disallow_activation_reason.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "media/base/video_spatial_format.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"

namespace content {
namespace {

bool IsFrameActive(RenderFrameHost& rfh) {
  auto& rfh_impl = static_cast<RenderFrameHostImpl&>(rfh);
  if (rfh_impl.IsInactiveAndDisallowActivation(
          DisallowActivationReasonId::kPictureInPictureService)) {
    return false;
  }

  if (!rfh_impl.IsActive() || !rfh_impl.IsRenderFrameLive() ||
      rfh_impl.GetMainFrame()->document_associated_data().is_discarded() ||
      rfh_impl.GetOutermostMainFrame()
          ->document_associated_data()
          .is_discarded()) {
    return false;
  }

  WebContents* web_contents = WebContents::FromRenderFrameHost(&rfh);
  return web_contents && !web_contents->IsBeingDestroyed();
}

}  // namespace

struct PictureInPictureServiceImpl::PendingSession {
  PendingSession(
      uint32_t player_id,
      mojo::PendingAssociatedRemote<media::mojom::MediaPlayer> player_remote,
      const viz::SurfaceId& surface_id,
      const gfx::Size& natural_size,
      bool show_play_pause_button,
      mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver>
          observer,
      const gfx::Rect& source_bounds,
      const media::VideoSpatialFormat& spatial_format,
      StartSessionCallback callback);
  ~PendingSession();

  uint32_t player_id;
  mojo::PendingAssociatedRemote<media::mojom::MediaPlayer> player_remote;
  viz::SurfaceId surface_id;
  gfx::Size natural_size;
  bool show_play_pause_button;
  mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver> observer;
  gfx::Rect source_bounds;
  media::VideoSpatialFormat spatial_format;
  StartSessionCallback callback;
};

// static
void PictureInPictureServiceImpl::Create(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::PictureInPictureService> receiver) {
  CHECK(render_frame_host);
  base::MakeSelfDeleting<PictureInPictureServiceImpl>(*render_frame_host,
                                                      std::move(receiver));
}

// static
PictureInPictureServiceImpl* PictureInPictureServiceImpl::CreateForTesting(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::PictureInPictureService> receiver) {
  CHECK(render_frame_host);
  return base::MakeSelfDeleting<PictureInPictureServiceImpl>(
      *render_frame_host, std::move(receiver));
}

void PictureInPictureServiceImpl::StartSession(
    uint32_t player_id,
    mojo::PendingAssociatedRemote<media::mojom::MediaPlayer> player_remote,
    const viz::SurfaceId& surface_id,
    const gfx::Size& natural_size,
    bool show_play_pause_button,
    mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver> observer,
    const gfx::Rect& source_bounds,
    bool request_immersive,
    const media::VideoSpatialFormat& spatial_format,
    StartSessionCallback callback) {
  // Invalidate any pending immersive confirmation flows. Note that this does
  // not immediately destroy the `PendingSession` stored in the pending
  // confirmation callback, as the callback object is owned by the controller
  // and will be destroyed when the controller releases or runs the callback.
  immersive_confirmation_weak_factory_.InvalidateWeakPtrs();

  // Reject sessions with an empty natural size before creating a PiP session or
  // window, matching the other early-return failure paths by dropping the
  // pending remotes and returning a null session via `callback`.
  if (natural_size.IsEmpty()) {
    std::move(callback).Run(mojo::NullRemote(), gfx::Size());
    return;
  }

  auto pending_session = std::make_unique<PendingSession>(
      player_id, std::move(player_remote), surface_id, natural_size,
      show_play_pause_button, std::move(observer), source_bounds,
      spatial_format,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          std::move(callback), mojo::NullRemote(), gfx::Size()));

  if (!request_immersive) {
    StartSessionInternal(std::move(pending_session),
                         /*immersive_options=*/std::nullopt);
  } else {
    StartSessionImmersive(std::move(pending_session));
  }
}

base::WeakPtr<PictureInPictureServiceImpl>
PictureInPictureServiceImpl::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void PictureInPictureServiceImpl::StartSessionInternal(
    std::unique_ptr<PictureInPictureServiceImpl::PendingSession>
        pending_session,
    std::optional<ImmersiveOptions> immersive_options) {
  if (!IsFrameActive(render_frame_host())) {
    return;
  }

  gfx::Size window_size;
  mojo::PendingRemote<blink::mojom::PictureInPictureSession> session_remote;

  base::WeakPtr<PictureInPictureServiceImpl> weak_this =
      weak_factory_.GetWeakPtr();
  auto result = GetController().StartSession(
      this,
      MediaPlayerId(render_frame_host().GetGlobalId(),
                    pending_session->player_id),
      std::move(pending_session->player_remote), pending_session->surface_id,
      pending_session->natural_size, pending_session->show_play_pause_button,
      std::move(pending_session->observer), pending_session->source_bounds,
      std::move(immersive_options), &session_remote, &window_size);
  // `StartSession()` may synchronously navigate or destroy the
  // frame/WebContents (e.g. via delegate, window, or visibility observer
  // hooks), deleting `this`.
  if (!weak_this) {
    return;
  }

  if (result == PictureInPictureResult::kSuccess) {
    // Frames are to be blocklisted from the back-forward cache because the
    // picture-in-picture continues to be displayed while the page is in the
    // cache instead of closing.
    static_cast<RenderFrameHostImpl&>(render_frame_host())
        .OnBackForwardCacheDisablingStickyFeatureUsed(
            blink::scheduler::WebSchedulerTrackedFeature::kPictureInPicture);
  }

  std::move(pending_session->callback)
      .Run(std::move(session_remote), window_size);
}

void PictureInPictureServiceImpl::StartSessionImmersive(
    std::unique_ptr<PictureInPictureServiceImpl::PendingSession>
        pending_session) {
  if (!IsFrameActive(render_frame_host())) {
    return;
  }

  // Immersive playback confirmation flow can only be requested in a
  // browser-native fullscreen state.
  auto* web_contents = WebContents::FromRenderFrameHost(&render_frame_host());
  if (!web_contents || !web_contents->IsFullscreen()) {
    return;
  }

  auto map_stereo_mode = [](media::VideoStereoMode mode) {
    switch (mode) {
      case media::VideoStereoMode::kMono:
        return ImmersiveStereoMode::kMono;
      case media::VideoStereoMode::kSideBySideLeftFirst:
        return ImmersiveStereoMode::kSideBySide;
      case media::VideoStereoMode::kTopBottomLeftFirst:
        return ImmersiveStereoMode::kTopBottom;
      default:
        return ImmersiveStereoMode::kMono;
    }
  };

  auto map_projection_type = [](media::VideoProjectionType type) {
    if (type == media::VideoProjectionType::kEquirect180) {
      return ImmersiveProjectionType::kHemisphere;
    } else if (type == media::VideoProjectionType::kEquirect360) {
      return ImmersiveProjectionType::kSphere;
    } else {
      return ImmersiveProjectionType::kQuad;
    }
  };

  ImmersiveOptions options;
  options.stereo_mode =
      map_stereo_mode(pending_session->spatial_format.stereo_mode);
  options.projection_type =
      map_projection_type(pending_session->spatial_format.projection_type);

  GetController().RequestImmersivePlaybackConfirmation(
      options,
      base::BindOnce(
          &PictureInPictureServiceImpl::OnImmersivePlaybackConfirmation,
          immersive_confirmation_weak_factory_.GetWeakPtr(),
          std::move(pending_session)));
}

void PictureInPictureServiceImpl::OnImmersivePlaybackConfirmation(
    std::unique_ptr<PendingSession> pending_session,
    ImmersivePlaybackConfirmationResult result) {
  if (result.status != ImmersivePlaybackConfirmationStatus::kConfirmed ||
      !result.options) {
    return;
  }

  StartSessionInternal(std::move(pending_session), std::move(result.options));
}

PictureInPictureServiceImpl::PendingSession::PendingSession(
    uint32_t player_id,
    mojo::PendingAssociatedRemote<media::mojom::MediaPlayer> player_remote,
    const viz::SurfaceId& surface_id,
    const gfx::Size& natural_size,
    bool show_play_pause_button,
    mojo::PendingRemote<blink::mojom::PictureInPictureSessionObserver> observer,
    const gfx::Rect& source_bounds,
    const media::VideoSpatialFormat& spatial_format,
    PictureInPictureServiceImpl::StartSessionCallback callback)
    : player_id(player_id),
      player_remote(std::move(player_remote)),
      surface_id(surface_id),
      natural_size(natural_size),
      show_play_pause_button(show_play_pause_button),
      observer(std::move(observer)),
      source_bounds(source_bounds),
      spatial_format(spatial_format),
      callback(std::move(callback)) {}

PictureInPictureServiceImpl::PendingSession::~PendingSession() = default;

PictureInPictureServiceImpl::PictureInPictureServiceImpl(
    RenderFrameHost& render_frame_host,
    mojo::PendingReceiver<blink::mojom::PictureInPictureService> receiver,
    base::SelfDeletingPassKey key)
    : DocumentService(render_frame_host, std::move(receiver), key) {}

PictureInPictureServiceImpl::~PictureInPictureServiceImpl() {
  // If the service is destroyed because the frame was destroyed, the session
  // may still be active and it has to be shutdown before its dtor runs.
  if (auto* controller =
          VideoPictureInPictureWindowControllerImpl::FromWebContents(
              WebContents::FromRenderFrameHost(&render_frame_host()))) {
    controller->OnServiceDeleted(this);
  }
}

VideoPictureInPictureWindowControllerImpl&
PictureInPictureServiceImpl::GetController() {
  auto& controller =
      *VideoPictureInPictureWindowControllerImpl::GetOrCreateForWebContents(
          WebContents::FromRenderFrameHost(&render_frame_host()));
  return controller;
}

}  // namespace content
