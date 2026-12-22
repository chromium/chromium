// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/media_web_contents_observer.h"

#include <algorithm>
#include <memory>
#include <tuple>
#include <vector>

#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "content/browser/browser_main_loop.h"
#include "content/browser/media/audible_metrics.h"
#include "content/browser/media/media_devices_util.h"
#include "content/browser/media/media_web_contents_observer.h"
#include "content/browser/media/video_playback_metrics.h"
#include "content/browser/renderer_host/media/media_stream_manager.h"
#include "content/browser/renderer_host/media/preferred_audio_output_device_manager.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "media/base/media_content_type.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "services/device/public/mojom/wake_lock_context.mojom.h"
#include "services/media_session/public/cpp/media_position.h"
#include "third_party/blink/public/common/mediastream/media_devices.h"
#include "third_party/blink/public/platform/web_fullscreen_video_status.h"
#include "ui/gfx/geometry/size.h"

namespace content {

namespace {

AudibleMetrics* GetAudibleMetrics() {
  static AudibleMetrics* metrics = new AudibleMetrics();
  return metrics;
}

VideoPlaybackMetrics& GetVideoPlaybackMetrics() {
  static VideoPlaybackMetrics* metrics = new VideoPlaybackMetrics();
  return *metrics;
}

PreferredAudioOutputDeviceManager* GetPreferredAudioOutputDeviceManager() {
  if (!content::BrowserMainLoop::GetInstance()) {
    return nullptr;
  }

  if (!content::BrowserMainLoop::GetInstance()->media_stream_manager()) {
    return nullptr;
  }

  return content::BrowserMainLoop::GetInstance()
      ->media_stream_manager()
      ->preferred_audio_output_device_manager();
}

}  // anonymous namespace

// Maintains state for a single player.  Issues WebContents and power-related
// notifications appropriate for state changes.
class MediaWebContentsObserver::PlayerInfo {
 public:
  PlayerInfo(const MediaPlayerId& id, MediaWebContentsObserver* observer)
      : id_(id), observer_(observer) {}

  ~PlayerInfo() {
    if (is_playing_) {
      NotifyPlayerStopped(WebContentsObserver::MediaStoppedReason::kUnspecified,
                          MediaPowerExperimentManager::NotificationMode::kSkip);
    }
  }

  PlayerInfo(const PlayerInfo&) = delete;
  PlayerInfo& operator=(const PlayerInfo&) = delete;

  void set_has_audio(bool has_audio) { has_audio_ = has_audio; }

  bool has_video() const { return has_video_; }
  void set_has_video(bool has_video) { has_video_ = has_video; }

  void set_media_content_type(media::MediaContentType media_content_type) {
    media_content_type_ = media_content_type;
  }

  // Returns true if this player is a playing non-MediaStream/non-ambient video
  // eligible for concurrent video playback metrics.
  bool IsCountablePlayingVideo() const {
    if (!is_playing_ || !has_video_) {
      return false;
    }
    // Exclude MediaStream (WebMediaPlayerMS -> kOneShot, crbug.com/596516) and
    // ambient (AudioContext -> kAmbient) playbacks. Normal URL/MSE players
    // (WebMediaPlayerImpl) emit kPersistent or kTransient.
    switch (media_content_type_) {
      case media::MediaContentType::kPersistent:
      case media::MediaContentType::kTransient:
        return true;
      case media::MediaContentType::kOneShot:
      case media::MediaContentType::kAmbient:
        return false;
    }
  }

  void set_muted(bool muted) { muted_ = muted; }

  bool is_playing() const { return is_playing_; }

  void SetIsPlaying() {
    CHECK(!is_playing_, base::NotFatalUntil::M160);
    is_playing_ = true;

    NotifyPlayerStarted();
  }

  void SetIsStopped(bool reached_end_of_stream) {
    CHECK(is_playing_, base::NotFatalUntil::M160);
    is_playing_ = false;

    NotifyPlayerStopped(
        reached_end_of_stream
            ? WebContentsObserver::MediaStoppedReason::kReachedEndOfStream
            : WebContentsObserver::MediaStoppedReason::kUnspecified,
        MediaPowerExperimentManager::NotificationMode::kNotify);
  }

  bool IsAudible() const { return has_audio_ && is_playing_ && !muted_; }

  GlobalRenderFrameHostId GetHostId() { return id_.frame_routing_id; }

 private:
  void NotifyPlayerStarted() {
    observer_->web_contents_impl()->MediaStartedPlaying(
        WebContentsObserver::MediaPlayerInfo(has_video_, has_audio_), id_);

    if (observer_->power_experiment_manager_) {
      auto* render_frame_host = RenderFrameHost::FromID(id_.frame_routing_id);
      CHECK(render_frame_host, base::NotFatalUntil::M160);

      // Bind the callback to a WeakPtr for the frame, so that we won't try to
      // notify the frame after it's been destroyed.
      observer_->power_experiment_manager_->PlayerStarted(
          id_, base::BindRepeating(
                   &MediaWebContentsObserver::OnExperimentStateChanged,
                   observer_->GetWeakPtrForFrame(render_frame_host), id_));
    }
  }

  void NotifyPlayerStopped(
      WebContentsObserver::MediaStoppedReason stopped_reason,
      MediaPowerExperimentManager::NotificationMode notification_mode) {
    observer_->web_contents_impl()->MediaStoppedPlaying(
        WebContentsObserver::MediaPlayerInfo(has_video_, has_audio_), id_,
        stopped_reason);

    if (observer_->power_experiment_manager_) {
      observer_->power_experiment_manager_->PlayerStopped(id_,
                                                          notification_mode);
    }
  }

  const MediaPlayerId id_;
  const raw_ptr<MediaWebContentsObserver> observer_;

  media::MediaContentType media_content_type_ =
      media::MediaContentType::kPersistent;
  bool has_audio_ = false;
  bool has_video_ = false;
  bool muted_ = false;
  bool is_playing_ = false;
};

MediaWebContentsObserver::MediaWebContentsObserver(
    WebContentsImpl* web_contents)
    : WebContentsObserver(web_contents),
      audible_metrics_(GetAudibleMetrics()),
      video_playback_metrics_(GetVideoPlaybackMetrics()),
      session_controllers_manager_(
          std::make_unique<MediaSessionControllersManager>(web_contents)),
      power_experiment_manager_(MediaPowerExperimentManager::Instance()) {}

MediaWebContentsObserver::~MediaWebContentsObserver() {
  if (has_played_before_ && web_contents()) {
    video_playback_metrics_->UpdateWebContentsState(
        web_contents()->GetUniqueToken(), 0);
  }
}

void MediaWebContentsObserver::WebContentsDestroyed() {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  use_after_free_checker_.check();
  AudioStreamMonitor* audio_stream_monitor =
      web_contents_impl()->audio_stream_monitor();

  audible_metrics_->WebContentsDestroyed(
      web_contents(), audio_stream_monitor->WasRecentlyAudible() &&
                          !web_contents()->IsAudioMuted());
  video_playback_metrics_->UpdateWebContentsState(
      web_contents()->GetUniqueToken(), 0);

  // Remove all players so that the experiment manager is notified.
  player_info_map_.clear();

  // Remove all the mojo receivers and remotes associated to the media players
  // handled by this WebContents to prevent from handling/sending any more
  // messages after this point, plus properly cleaning things up.
  media_player_hosts_.clear();
  media_player_observer_hosts_.clear();
  media_player_remotes_.clear();

  session_controllers_manager_.reset();
  fullscreen_player_.reset();
  picture_in_picture_player_.reset();
}

void MediaWebContentsObserver::RenderFrameDeleted(
    RenderFrameHost* render_frame_host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  use_after_free_checker_.check();

  GlobalRenderFrameHostId frame_routing_id = render_frame_host->GetGlobalId();

  // This cannot just destroy `PlayerInfo` entries in-place inside
  // `base::EraseIf()`, because `~PlayerInfo()` notifies `WebContentsObserver`s
  // that may call back into `this` (e.g. querying `GetPlayerInfo()` or
  // triggering a nested `RenderFrameDeleted()`). Re-entering `player_info_map_`
  // while erasing an entry or while holding a live iterator into the
  // underlying `base::flat_map` invalidates iterators.
  //
  // Instead:
  // 1. Move ownership of all matching `PlayerInfo` entries out of
  //    `player_info_map_` during `base::EraseIf()`.
  // 2. Destroy them only after `base::EraseIf()` completes, when no iterator
  //    into `player_info_map_` is live and all matching entries are already
  //    removed from the map.
  bool removed_countable_video = false;
  {
    std::vector<std::unique_ptr<PlayerInfo>> removed_player_infos;
    base::EraseIf(player_info_map_, [&](PlayerInfoMap::value_type& entry) {
      if (entry.first.frame_routing_id == frame_routing_id) {
        removed_countable_video |= entry.second->IsCountablePlayingVideo();
        removed_player_infos.push_back(std::move(entry.second));
        return true;
      }
      return false;
    });
  }

  base::EraseIf(media_player_hosts_,
                [frame_routing_id](const MediaPlayerHostImplMap::value_type&
                                       media_player_hosts_value_type) {
                  return frame_routing_id ==
                         media_player_hosts_value_type.first;
                });

  base::EraseIf(
      media_player_observer_hosts_,
      [frame_routing_id](const MediaPlayerObserverHostImplMap::value_type&
                             media_player_observer_hosts_value_type) {
        return frame_routing_id ==
               media_player_observer_hosts_value_type.first.frame_routing_id;
      });

  std::vector<MediaPlayerId> removed_media_players;
  base::EraseIf(
      media_player_remotes_, [&](const MediaPlayerRemotesMap::value_type&
                                     media_player_remotes_value_type) {
        const MediaPlayerId& player_id = media_player_remotes_value_type.first;
        if (frame_routing_id == player_id.frame_routing_id) {
          removed_media_players.push_back(player_id);
          return true;
        }
        return false;
      });

  for (const MediaPlayerId& player_id : removed_media_players) {
    // Call MediaDestroyed() after all state associated with the media player is
    // deleted, to ensure that observers see up-to-date state. For example,
    // HasActiveEffectivelyFullscreenVideo() should return false if `player_id`
    // was the only fullscreen media.
    web_contents_impl()->MediaDestroyed(player_id);
  }

  session_controllers_manager_->RenderFrameDeleted(render_frame_host);

  if (fullscreen_player_ &&
      fullscreen_player_->frame_routing_id == frame_routing_id) {
    picture_in_picture_allowed_in_fullscreen_.reset();
    fullscreen_player_.reset();
  }
  if (picture_in_picture_player_ &&
      picture_in_picture_player_->frame_routing_id == frame_routing_id) {
    picture_in_picture_player_.reset();
  }
  if (removed_countable_video) {
    MaybeUpdateVideoPlaybackMetrics();
  }

  PreferredAudioOutputDeviceManager* preferred_audio_output_device_manager =
      GetPreferredAudioOutputDeviceManager();
  if (preferred_audio_output_device_manager) {
    preferred_audio_output_device_manager->UnregisterMainFrameOnUIThread(
        render_frame_host);
  }

  // Cancel any pending callbacks for players from this frame.
  use_after_free_checker_.check();
  per_frame_factory_.erase(render_frame_host);
}

void MediaWebContentsObserver::DidStartNavigation(
    NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  PreferredAudioOutputDeviceManager* preferred_audio_output_device_manager =
      GetPreferredAudioOutputDeviceManager();

  // Invalidates the render frame host by refresh.
  if (preferred_audio_output_device_manager) {
    preferred_audio_output_device_manager->UnregisterMainFrameOnUIThread(
        RenderFrameHost::FromID(
            navigation_handle->GetPreviousRenderFrameHostId()));
  }
}

void MediaWebContentsObserver::RenderFrameHostChanged(
    RenderFrameHost* old_host,
    RenderFrameHost* new_host) {
  PreferredAudioOutputDeviceManager* preferred_audio_output_device_manager =
      GetPreferredAudioOutputDeviceManager();
  if (old_host && preferred_audio_output_device_manager) {
    preferred_audio_output_device_manager->UnregisterMainFrameOnUIThread(
        old_host);
  }
}

void MediaWebContentsObserver::RenderFrameHostStateChanged(
    RenderFrameHost* render_frame_host,
    RenderFrameHost::LifecycleState old_state,
    RenderFrameHost::LifecycleState new_state) {
  if (old_state != RenderFrameHost::LifecycleState::kActive &&
      new_state != RenderFrameHost::LifecycleState::kActive) {
    return;
  }
  MaybeUpdateVideoPlaybackMetrics();
}

void MediaWebContentsObserver::OnVisibilityChanged(Visibility visibility) {
  MaybeUpdateVideoPlaybackMetrics();
}

void MediaWebContentsObserver::MaybeUpdateAudibleState() {
  AudioStreamMonitor* audio_stream_monitor =
      web_contents_impl()->audio_stream_monitor();

  if (audio_stream_monitor->WasRecentlyAudible())
    LockAudio();
  else
    CancelAudioLock();

  audible_metrics_->UpdateAudibleWebContentsState(
      web_contents(), audio_stream_monitor->IsCurrentlyAudible() &&
                          !web_contents()->IsAudioMuted());
}

bool MediaWebContentsObserver::HasActiveEffectivelyFullscreenVideo() const {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  use_after_free_checker_.check();
  CHECK(!fullscreen_player_.has_value() ||
        picture_in_picture_allowed_in_fullscreen_.has_value());
  if (!web_contents()->IsFullscreen() || !fullscreen_player_)
    return false;

  // Check that the player is active.
  if (const PlayerInfo* player_info = GetPlayerInfo(*fullscreen_player_))
    return player_info->is_playing() && player_info->has_video();

  return false;
}

bool MediaWebContentsObserver::IsPictureInPictureAllowedForFullscreenVideo()
    const {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  use_after_free_checker_.check();
  CHECK(fullscreen_player_.has_value());
  CHECK(picture_in_picture_allowed_in_fullscreen_.has_value());

  return *picture_in_picture_allowed_in_fullscreen_;
}

const std::optional<MediaPlayerId>&
MediaWebContentsObserver::GetFullscreenVideoMediaPlayerId() const {
  return fullscreen_player_;
}

void MediaWebContentsObserver::OnPictureInPictureStateChanged(
    const MediaPlayerId& player_id,
    bool is_picture_in_picture) {
  bool changed = false;
  if (is_picture_in_picture) {
    if (picture_in_picture_player_ != player_id) {
      picture_in_picture_player_ = player_id;
      changed = true;
    }
  } else if (picture_in_picture_player_ == player_id) {
    picture_in_picture_player_.reset();
    changed = true;
  }
  session_controllers_manager_->PictureInPictureStateChanged(
      player_id, is_picture_in_picture);
  if (changed) {
    MaybeUpdateVideoPlaybackMetrics();
  }
}

void MediaWebContentsObserver::DidUpdateAudioMutingState(bool muted) {
  session_controllers_manager_->WebContentsMutedStateChanged(muted);
}

void MediaWebContentsObserver::GetHasPlayedBefore(
    GetHasPlayedBeforeCallback callback) {
  std::move(callback).Run(has_played_before_);
}

void MediaWebContentsObserver::BindMediaPlayerObserverClient(
    mojo::PendingReceiver<media::mojom::MediaPlayerObserverClient>
        pending_receiver) {
  receivers_.Add(this, std::move(pending_receiver));
}

void MediaWebContentsObserver::RequestPersistentVideo(bool value) {
  if (!fullscreen_player_)
    return;

  // The message is sent to the renderer even though the video is already the
  // fullscreen element itself. It will eventually be handled by Blink.
  GetMediaPlayerRemote(*fullscreen_player_)->SetPersistentState(value);
}

int MediaWebContentsObserver::GetCurrentlyPlayingVideoCount() const {
  return std::ranges::count_if(
      player_info_map_, [](const PlayerInfoMap::value_type& id_and_info) {
        const PlayerInfo& info = *id_and_info.second;
        return info.is_playing() && info.has_video();
      });
}

void MediaWebContentsObserver::SetVideoPlaybackMetricsForTest(
    VideoPlaybackMetrics& video_playback_metrics) {
  if (has_played_before_ && web_contents()) {
    video_playback_metrics_->UpdateWebContentsState(
        web_contents()->GetUniqueToken(), 0);
  }
  video_playback_metrics_ = video_playback_metrics;
  MaybeUpdateVideoPlaybackMetrics();
}

void MediaWebContentsObserver::MaybeUpdateVideoPlaybackMetrics() {
  if (!has_played_before_ || !web_contents()) {
    return;
  }
  if (web_contents()->IsBeingDestroyed() ||
      web_contents()->IsNeverComposited()) {
    video_playback_metrics_->UpdateWebContentsState(
        web_contents()->GetUniqueToken(), 0);
    return;
  }

  const bool is_visible =
      web_contents()->GetVisibility() == Visibility::VISIBLE;
  if (!is_visible && !picture_in_picture_player_) {
    video_playback_metrics_->UpdateWebContentsState(
        web_contents()->GetUniqueToken(), 0);
    return;
  }

  size_t playing_video_count = 0;
  // Skip players in inactive frames (e.g. BFCache or prerender). When a page
  // enters BFCache, hidden video-only players transition to GONE without
  // sending OnMediaPaused, leaving stale is_playing() entries here.
  if (is_visible) {
    GlobalRenderFrameHostId last_frame_id;
    bool last_frame_active = false;
    auto is_frame_active = [&](const GlobalRenderFrameHostId& frame_id) {
      if (!last_frame_id || frame_id != last_frame_id) {
        last_frame_id = frame_id;
        RenderFrameHost* rfh = RenderFrameHost::FromID(last_frame_id);
        last_frame_active = rfh && rfh->IsActive();
      }
      return last_frame_active;
    };
    for (const auto& [id, info] : player_info_map_) {
      if (info->IsCountablePlayingVideo() &&
          is_frame_active(id.frame_routing_id)) {
        ++playing_video_count;
      }
    }
  } else {
    const PlayerInfo* info = GetPlayerInfo(*picture_in_picture_player_);
    RenderFrameHost* rfh =
        RenderFrameHost::FromID(picture_in_picture_player_->frame_routing_id);
    if (info && info->IsCountablePlayingVideo() && rfh && rfh->IsActive()) {
      playing_video_count = 1;
    }
  }

  video_playback_metrics_->UpdateWebContentsState(
      web_contents()->GetUniqueToken(), playing_video_count);
}

bool MediaWebContentsObserver::IsPlayerActive(
    const MediaPlayerId& player_id) const {
  if (const PlayerInfo* player_info = GetPlayerInfo(player_id))
    return player_info->is_playing();

  return false;
}

// MediaWebContentsObserver::MediaPlayerHostImpl

MediaWebContentsObserver::MediaPlayerHostImpl::MediaPlayerHostImpl(
    GlobalRenderFrameHostId frame_routing_id,
    MediaWebContentsObserver* media_web_contents_observer)
    : frame_routing_id_(frame_routing_id),
      media_web_contents_observer_(media_web_contents_observer) {}

MediaWebContentsObserver::MediaPlayerHostImpl::~MediaPlayerHostImpl() = default;

void MediaWebContentsObserver::MediaPlayerHostImpl::AddMediaPlayerHostReceiver(
    mojo::PendingAssociatedReceiver<media::mojom::MediaPlayerHost> receiver) {
  receivers_.Add(this, std::move(receiver));
}

void MediaWebContentsObserver::MediaPlayerHostImpl::OnMediaPlayerAdded(
    mojo::PendingAssociatedRemote<media::mojom::MediaPlayer> media_player,
    mojo::PendingAssociatedReceiver<media::mojom::MediaPlayerObserver>
        media_player_observer,
    int32_t player_id) {
  media_web_contents_observer_->OnMediaPlayerAdded(
      std::move(media_player), std::move(media_player_observer),
      MediaPlayerId(frame_routing_id_, player_id));
}

// MediaWebContentsObserver::MediaPlayerObserverHostImpl

MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    MediaPlayerObserverHostImpl(
        const MediaPlayerId& media_player_id,
        MediaWebContentsObserver* media_web_contents_observer)
    : media_player_id_(media_player_id),
      media_web_contents_observer_(media_web_contents_observer) {}

MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    ~MediaPlayerObserverHostImpl() = default;

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    BindMediaPlayerObserverReceiver(
        mojo::PendingAssociatedReceiver<media::mojom::MediaPlayerObserver>
            media_player_observer) {
  media_player_observer_receiver_.Bind(std::move(media_player_observer));

  // |media_web_contents_observer_| outlives MediaPlayerHostImpl, so it's safe
  // to use base::Unretained().
  media_player_observer_receiver_.set_disconnect_handler(base::BindOnce(
      &MediaWebContentsObserver::OnMediaPlayerObserverDisconnected,
      base::Unretained(media_web_contents_observer_), media_player_id_));
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnMutedStatusChanged(bool muted) {
  media_web_contents_observer_->web_contents_impl()->MediaMutedStatusChanged(
      media_player_id_, muted);

  media_web_contents_observer_->session_controllers_manager()
      ->OnMediaMutedStatusChanged(media_player_id_, muted);

  PlayerInfo* player_info = GetPlayerInfo();
  if (!player_info)
    return;

  player_info->set_muted(muted);
  NotifyAudioStreamMonitorIfNeeded();
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnMediaMetadataChanged(bool has_audio,
                           bool has_video,
                           media::MediaContentType media_content_type) {
  media_web_contents_observer_->web_contents_impl()->MediaMetadataChanged(
      WebContentsObserver::MediaPlayerInfo(has_video, has_audio),
      media_player_id_);
  media_web_contents_observer_->OnMediaMetadataChanged(
      media_player_id_, has_audio, has_video, media_content_type);

  NotifyAudioStreamMonitorIfNeeded();
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnMediaPositionStateChanged(
        const media_session::MediaPosition& media_position) {
  media_web_contents_observer_->session_controllers_manager()
      ->OnMediaPositionStateChanged(media_player_id_, media_position);
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnMediaEffectivelyFullscreenChanged(
        blink::WebFullscreenVideoStatus status) {
  media_web_contents_observer_->OnMediaEffectivelyFullscreenChanged(
      media_player_id_, status);
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::OnMediaSizeChanged(
    const ::gfx::Size& size) {
  media_web_contents_observer_->web_contents_impl()->MediaResized(
      size, media_player_id_);
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnPictureInPictureAvailabilityChanged(bool available) {
  media_web_contents_observer_->session_controllers_manager()
      ->OnPictureInPictureAvailabilityChanged(media_player_id_, available);
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnAudioOutputSinkChanged(const std::string& hashed_device_id) {
  auto* render_frame_host =
      RenderFrameHost::FromID(media_player_id_.frame_routing_id);
  CHECK(render_frame_host, base::NotFatalUntil::M160);

  content::GetRawDeviceIdFromHMAC(
      render_frame_host->GetGlobalId(), hashed_device_id,
      blink::mojom::MediaDeviceType::kMediaAudioOutput,
      base::BindOnce(&MediaPlayerObserverHostImpl::OnReceivedTranslatedDeviceId,
                     weak_factory_.GetWeakPtr()));
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnReceivedTranslatedDeviceId(
        const std::optional<std::string>& translated_id) {
  if (!translated_id)
    return;

  media_web_contents_observer_->OnAudioOutputSinkChangedWithRawDeviceId(
      media_player_id_, *translated_id);
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnUseAudioServiceChanged(bool uses_audio_service) {
  uses_audio_service_ = uses_audio_service;
  NotifyAudioStreamMonitorIfNeeded();
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnAudioOutputSinkChangingDisabled() {
  media_web_contents_observer_->session_controllers_manager()
      ->OnAudioOutputSinkChangingDisabled(media_player_id_);
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnRemotePlaybackMetadataChange(
        media_session::mojom::RemotePlaybackMetadataPtr
            remote_playback_metadata) {
  media_web_contents_observer_->OnRemotePlaybackMetadataChange(
      media_player_id_, std::move(remote_playback_metadata));
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::OnMediaPlaying() {
  PlayerInfo* player_info = GetPlayerInfo();
  if (!player_info)
    return;

  if (!media_web_contents_observer_->session_controllers_manager()->RequestPlay(
          media_player_id_)) {
    // Return early to avoid spamming WebContents with playing/stopped
    // notifications.  If RequestPlay() fails, media session will send a pause
    // signal right away.
    return;
  }

  const bool was_playing = player_info->is_playing();
  if (!was_playing) {
    player_info->SetIsPlaying();
  }

  media_web_contents_observer_->OnMediaPlaying();
  if (!was_playing && player_info->IsCountablePlayingVideo()) {
    media_web_contents_observer_->MaybeUpdateVideoPlaybackMetrics();
  }
  NotifyAudioStreamMonitorIfNeeded();
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::OnMediaPaused(
    bool stream_ended) {
  PlayerInfo* player_info = GetPlayerInfo();
  if (!player_info || !player_info->is_playing())
    return;

  const bool was_countable = player_info->IsCountablePlayingVideo();
  player_info->SetIsStopped(stream_ended);

  media_web_contents_observer_->session_controllers_manager()->OnPause(
      media_player_id_, stream_ended);

  if (was_countable) {
    media_web_contents_observer_->MaybeUpdateVideoPlaybackMetrics();
  }
  NotifyAudioStreamMonitorIfNeeded();
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    NotifyAudioStreamMonitorIfNeeded() {
  PlayerInfo* player_info = GetPlayerInfo();
  if (!player_info)
    return;

  // Register as an audible client if the player is audible and bypasses the
  // standard audio service (currently only for `MediaFoundationRenderer`).
  // This requires explicit browser-side authorization to prevent spoofing.
  bool should_add_client =
      player_info->IsAudible() && !uses_audio_service_ &&
      AudibilityBypassTracker::ClaimGrant(media_player_id_);

  auto* audio_stream_monitor =
      media_web_contents_observer_->web_contents_impl()->audio_stream_monitor();

  if (should_add_client && !audio_client_registration_) {
    audio_client_registration_ =
        audio_stream_monitor->RegisterAudibleClient(player_info->GetHostId());
  } else if (!should_add_client && audio_client_registration_) {
    audio_client_registration_.reset();
  }
}

MediaWebContentsObserver::PlayerInfo*
MediaWebContentsObserver::MediaPlayerObserverHostImpl::GetPlayerInfo() {
  return media_web_contents_observer_->GetPlayerInfo(media_player_id_);
}

// MediaWebContentsObserver

MediaWebContentsObserver::PlayerInfo* MediaWebContentsObserver::GetPlayerInfo(
    const MediaPlayerId& id) const {
  const auto it = player_info_map_.find(id);
  return it != player_info_map_.end() ? it->second.get() : nullptr;
}

void MediaWebContentsObserver::OnMediaMetadataChanged(
    const MediaPlayerId& player_id,
    bool has_audio,
    bool has_video,
    media::MediaContentType media_content_type) {
  PlayerInfo* player_info = GetPlayerInfo(player_id);
  if (!player_info) {
    PlayerInfoMap::iterator it;
    std::tie(it, std::ignore) = player_info_map_.emplace(
        player_id, std::make_unique<PlayerInfo>(player_id, this));
    player_info = it->second.get();
  }

  const bool was_countable = player_info->IsCountablePlayingVideo();
  player_info->set_has_audio(has_audio);
  player_info->set_has_video(has_video);
  player_info->set_media_content_type(media_content_type);
  const bool is_countable = player_info->IsCountablePlayingVideo();

  session_controllers_manager_->OnMetadata(player_id, has_audio, has_video,
                                           media_content_type);
  if (was_countable != is_countable) {
    MaybeUpdateVideoPlaybackMetrics();
  }
}

void MediaWebContentsObserver::OnMediaEffectivelyFullscreenChanged(
    const MediaPlayerId& player_id,
    blink::WebFullscreenVideoStatus fullscreen_status) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  use_after_free_checker_.check();
  CHECK(!fullscreen_player_.has_value() ||
        picture_in_picture_allowed_in_fullscreen_.has_value());
  switch (fullscreen_status) {
    case blink::WebFullscreenVideoStatus::kFullscreenAndPictureInPictureEnabled:
      fullscreen_player_ = player_id;
      picture_in_picture_allowed_in_fullscreen_ = true;
      break;
    case blink::WebFullscreenVideoStatus::
        kFullscreenAndPictureInPictureDisabled:
      fullscreen_player_ = player_id;
      picture_in_picture_allowed_in_fullscreen_ = false;
      break;
    case blink::WebFullscreenVideoStatus::kNotEffectivelyFullscreen:
      if (!fullscreen_player_ || *fullscreen_player_ != player_id)
        return;

      picture_in_picture_allowed_in_fullscreen_.reset();
      fullscreen_player_.reset();
      break;
  }

  bool is_fullscreen =
      (fullscreen_status !=
       blink::WebFullscreenVideoStatus::kNotEffectivelyFullscreen);
  web_contents_impl()->MediaEffectivelyFullscreenChanged(is_fullscreen);
}

void MediaWebContentsObserver::OnMediaPlaying() {
  has_played_before_ = true;
}

void MediaWebContentsObserver::OnAudibilityBypassRevoked(
    const MediaPlayerId& id) {
  auto it = media_player_observer_hosts_.find(id);
  if (it != media_player_observer_hosts_.end()) {
    it->second->NotifyAudioStreamMonitorIfNeeded();
  }
}

void MediaWebContentsObserver::OnAudioOutputSinkChangedWithRawDeviceId(
    const MediaPlayerId& player_id,
    const std::string& raw_device_id) {
  session_controllers_manager_->OnAudioOutputSinkChanged(player_id,
                                                         raw_device_id);
}

void MediaWebContentsObserver::OnRemotePlaybackMetadataChange(
    const MediaPlayerId& player_id,
    media_session::mojom::RemotePlaybackMetadataPtr remote_playback_metadata) {
  session_controllers_manager_->OnRemotePlaybackMetadataChange(
      player_id, std::move(remote_playback_metadata));
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnVideoVisibilityChanged(bool meets_visibility_threshold) {
  media_web_contents_observer_->session_controllers_manager()
      ->OnVideoVisibilityChanged(media_player_id_, meets_visibility_threshold);
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnVideoFrameAvailabilityChanged(bool available) {
  media_web_contents_observer_->session_controllers_manager()
      ->OnVideoFrameAvailabilityChanged(media_player_id_, available);
}

void MediaWebContentsObserver::MediaPlayerObserverHostImpl::
    OnHasHardwareSecureVideoChanged(bool has_hardware_secure_video) {
  media_web_contents_observer_->session_controllers_manager()
      ->OnHasHardwareSecureVideoChanged(media_player_id_,
                                        has_hardware_secure_video);
}

bool MediaWebContentsObserver::IsMediaPlayerRemoteAvailable(
    const MediaPlayerId& player_id) {
  return media_player_remotes_.contains(player_id);
}

mojo::AssociatedRemote<media::mojom::MediaPlayer>&
MediaWebContentsObserver::GetMediaPlayerRemote(const MediaPlayerId& player_id) {
  return media_player_remotes_.at(player_id);
}

void MediaWebContentsObserver::OnMediaPlayerObserverDisconnected(
    const MediaPlayerId& player_id) {
  CHECK(media_player_observer_hosts_.contains(player_id),
        base::NotFatalUntil::M160);
  media_player_observer_hosts_.erase(player_id);
}

device::mojom::WakeLock* MediaWebContentsObserver::GetAudioWakeLock() {
  // Here is a lazy binding, and will not reconnect after connection error.
  if (!audio_wake_lock_) {
    mojo::PendingReceiver<device::mojom::WakeLock> receiver =
        audio_wake_lock_.BindNewPipeAndPassReceiver();
    device::mojom::WakeLockContext* wake_lock_context =
        web_contents()->GetWakeLockContext();
    if (wake_lock_context) {
      wake_lock_context->GetWakeLock(
          device::mojom::WakeLockType::kPreventAppSuspension,
          device::mojom::WakeLockReason::kAudioPlayback, "Playing audio",
          std::move(receiver));
    }
  }
  return audio_wake_lock_.get();
}

void MediaWebContentsObserver::LockAudio() {
  GetAudioWakeLock()->RequestWakeLock();
  has_audio_wake_lock_for_testing_ = true;
}

void MediaWebContentsObserver::CancelAudioLock() {
  if (audio_wake_lock_)
    GetAudioWakeLock()->CancelWakeLock();
  has_audio_wake_lock_for_testing_ = false;
}

WebContentsImpl* MediaWebContentsObserver::web_contents_impl() const {
  return static_cast<WebContentsImpl*>(web_contents());
}

void MediaWebContentsObserver::BindMediaPlayerHost(
    GlobalRenderFrameHostId frame_routing_id,
    mojo::PendingAssociatedReceiver<media::mojom::MediaPlayerHost>
        player_receiver) {
  auto it = media_player_hosts_.find(frame_routing_id);
  if (it == media_player_hosts_.end()) {
    it = media_player_hosts_
             .try_emplace(
                 frame_routing_id,
                 std::make_unique<MediaPlayerHostImpl>(frame_routing_id, this))
             .first;
  }
  it->second->AddMediaPlayerHostReceiver(std::move(player_receiver));
}

void MediaWebContentsObserver::OnMediaPlayerAdded(
    mojo::PendingAssociatedRemote<media::mojom::MediaPlayer> player_remote,
    mojo::PendingAssociatedReceiver<media::mojom::MediaPlayerObserver>
        media_player_observer,
    MediaPlayerId player_id) {
  if (!RenderFrameHost::FromID(player_id.frame_routing_id) ||
      media_player_remotes_.contains(player_id) ||
      media_player_observer_hosts_.contains(player_id)) {
    // If you see this, it's likely due to https://crbug.com/1392441
    mojo::ReportBadMessage("Bad MediaPlayer request.");
    return;
  }

  auto remote_it = media_player_remotes_.try_emplace(player_id);
  remote_it.first->second.Bind(std::move(player_remote));
  remote_it.first->second.set_disconnect_handler(base::BindOnce(
      [](MediaWebContentsObserver* observer, const MediaPlayerId& player_id) {
        // This cannot just use `erase()`, because some observers call back
        // into `this` and query player info when a PlayerInfo is destroyed
        // (!!).  Re-entering a container while erasing an entry is generally
        // not very safe or robust.
        bool was_countable_video = false;
        if (auto it = observer->player_info_map_.find(player_id);
            it != observer->player_info_map_.end()) {
          // Instead, remove entries in a multi-step process:
          // 1. Move ownership of the PlayerInfo out of the map.
          // 2. Erase the entry from the map.
          // 3. Destroy the PlayerInfo (by letting it go out of scope).
          //    Because the entry is already gone from the map, GetPlayerInfo()
          //    will return null instead of trying to compare keys that are
          //    potentially destroyed.
          was_countable_video = it->second->IsCountablePlayingVideo();
          auto player_info = std::move(it->second);
          observer->player_info_map_.erase(it);
        }
        observer->media_player_remotes_.erase(player_id);
        observer->session_controllers_manager_->OnEnd(player_id);
        AudibilityBypassTracker::ReleaseGrant(player_id);
        if (observer->fullscreen_player_ &&
            *observer->fullscreen_player_ == player_id) {
          observer->fullscreen_player_.reset();
        }
        if (observer->picture_in_picture_player_ == player_id) {
          observer->picture_in_picture_player_.reset();
        }
        if (was_countable_video) {
          observer->MaybeUpdateVideoPlaybackMetrics();
        }
        observer->web_contents_impl()->MediaDestroyed(player_id);
      },
      base::Unretained(this), player_id));

  auto observer_it = media_player_observer_hosts_.try_emplace(
      player_id,
      std::make_unique<MediaPlayerObserverHostImpl>(player_id, this));
  observer_it.first->second->BindMediaPlayerObserverReceiver(
      std::move(media_player_observer));
}

void MediaWebContentsObserver::SuspendAllMediaPlayers() {
  for (auto& media_player_remote : media_player_remotes_) {
    media_player_remote.second->SuspendForFrameClosed();
  }
}

void MediaWebContentsObserver::FlushMediaPlayersForTesting() {
  // Copy player IDs up front because FlushForTesting() spins a nested RunLoop
  // during which a player remote may disconnect and mutate
  // `media_player_remotes_` (or destroy `web_contents()`).
  std::vector<MediaPlayerId> player_ids;
  player_ids.reserve(media_player_remotes_.size());
  for (const auto& [player_id, remote] : media_player_remotes_) {
    player_ids.push_back(player_id);
  }

  base::WeakPtr<WebContents> weak_web_contents = web_contents()->GetWeakPtr();
  for (const auto& player_id : player_ids) {
    if (!weak_web_contents) {
      return;
    }
    if (auto it = media_player_remotes_.find(player_id);
        it != media_player_remotes_.end()) {
      it->second.FlushForTesting();  // IN-TEST
    }
  }
}

void MediaWebContentsObserver::OnExperimentStateChanged(MediaPlayerId id,
                                                        bool is_starting) {
  use_after_free_checker_.check();

  GetMediaPlayerRemote(id)->SetPowerExperimentState(is_starting);
}

base::WeakPtr<MediaWebContentsObserver>
MediaWebContentsObserver::GetWeakPtrForFrame(
    RenderFrameHost* render_frame_host) {
  auto iter = per_frame_factory_.find(render_frame_host);
  if (iter != per_frame_factory_.end())
    return iter->second->GetWeakPtr();

  auto result = per_frame_factory_.emplace(
      render_frame_host,
      std::make_unique<base::WeakPtrFactory<MediaWebContentsObserver>>(this));
  return result.first->second->GetWeakPtr();
}

AudibilityBypassTracker::AudibilityBypassTracker(RenderFrameHost* rfh)
    : DocumentUserData<AudibilityBypassTracker>(rfh) {}

AudibilityBypassTracker::~AudibilityBypassTracker() = default;

// static
AudibilityBypassTracker::ScopedGrant AudibilityBypassTracker::AddGrant(
    RenderFrameHost* rfh) {
  if (rfh) {
    auto* tracker = GetOrCreateForCurrentDocument(rfh);
    int grant_id = ++tracker->next_grant_id_;
    tracker->pending_grants_.insert(grant_id);
    return ScopedGrant(base::BindOnce(&AudibilityBypassTracker::RevokeGrant,
                                      rfh->GetGlobalId(), grant_id));
  }
  return ScopedGrant();
}

// static
bool AudibilityBypassTracker::ClaimGrant(const MediaPlayerId& id) {
  auto* rfh = RenderFrameHost::FromID(id.frame_routing_id);
  if (!rfh) {
    return false;
  }
  auto* tracker = GetForCurrentDocument(rfh);
  if (tracker && tracker->active_grants_.contains(id)) {
    return true;
  }
  if (tracker && !tracker->pending_grants_.empty()) {
    int grant_id = *tracker->pending_grants_.begin();
    tracker->pending_grants_.erase(tracker->pending_grants_.begin());
    tracker->active_grants_[id] = grant_id;
    return true;
  }
  return false;
}

// static
void AudibilityBypassTracker::ReleaseGrant(const MediaPlayerId& id) {
  auto* rfh = RenderFrameHost::FromID(id.frame_routing_id);
  if (!rfh) {
    return;
  }
  auto* tracker = GetForCurrentDocument(rfh);
  if (tracker) {
    tracker->active_grants_.erase(id);
  }
}

// static
void AudibilityBypassTracker::RevokeGrant(GlobalRenderFrameHostId rfh_id,
                                          int grant_id) {
  auto* rfh = RenderFrameHost::FromID(rfh_id);
  if (!rfh) {
    return;
  }
  auto* tracker = GetForCurrentDocument(rfh);
  if (!tracker) {
    return;
  }
  if (tracker->pending_grants_.erase(grant_id)) {
    return;
  }
  for (auto it = tracker->active_grants_.begin();
       it != tracker->active_grants_.end(); ++it) {
    if (it->second == grant_id) {
      MediaPlayerId id = it->first;
      tracker->active_grants_.erase(it);
      auto* web_contents =
          static_cast<WebContentsImpl*>(WebContents::FromRenderFrameHost(rfh));
      if (web_contents && web_contents->media_web_contents_observer()) {
        web_contents->media_web_contents_observer()->OnAudibilityBypassRevoked(
            id);
      }
      break;
    }
  }
}

DOCUMENT_USER_DATA_KEY_IMPL(AudibilityBypassTracker);

}  // namespace content
