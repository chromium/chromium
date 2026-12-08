// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_MEDIA_SESSION_PLAYER_OBSERVER_H_
#define CONTENT_PUBLIC_BROWSER_MEDIA_SESSION_PLAYER_OBSERVER_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "content/common/content_export.h"
#include "media/base/picture_in_picture_events_info.h"
#include "ui/gfx/geometry/size.h"

namespace media {
enum class MediaContentType;
}

namespace media_session {
struct MediaMetadata;
struct MediaPosition;
}  // namespace media_session

namespace content {

class RenderFrameHost;

class CONTENT_EXPORT MediaSessionPlayerObserver {
 public:
  MediaSessionPlayerObserver() = default;
  virtual ~MediaSessionPlayerObserver() = default;

  // The given |player_id| has been suspended by the MediaSession.
  virtual void OnSuspend(int player_id, bool triggered_by_user) {}

  // The given |player_id| has been resumed by the MediaSession.
  virtual void OnResume(int player_id, bool triggered_by_user) {}

  // The given |player_id| has been seeked forward by the MediaSession.
  virtual void OnSeekForward(int player_id, base::TimeDelta seek_time) {}

  // The given |player_id| has been seeked backward by the MediaSession.
  virtual void OnSeekBackward(int player_id, base::TimeDelta seek_time) {}

  // The given |player_id| has been seeked to by the MediaSession.
  virtual void OnSeekTo(int player_id, base::TimeDelta seek_time) {}

  // The given |player_id| has been set a new volume multiplier by
  // the MediaSession.
  virtual void OnSetVolumeMultiplier(int player_id, double volume_multiplier) {}

  // The given `player_id` has been requested picture-in-picture, optionally
  // enforcing a minimum layout size constraint in the viewport (in CSS pixels,
  // accounting for transforms and zoom).
  virtual void OnEnterPictureInPicture(
      int player_id,
      const std::optional<gfx::Size>& min_size) {}

  // The given |player_id| has been requested to save the current video frame.
  virtual void OnSaveVideoFrame(int player_id) {}

  // The given |player_id| has been requested to route audio output to the
  // specified audio device.
  virtual void OnSetAudioSinkId(int player_id,
                                const std::string& raw_device_id) {}

  // The given |player_id| has been requested to mute or unmute.
  virtual void OnSetMute(int player_id, bool mute) {}

  // The given |player_id| has been requested to start Media Remoting.
  virtual void OnRequestMediaRemoting(int player_id) {}

  // `RequestVisibilityCallback` is used to enable computing video visibility
  // on-demand. The callback is passed to the MediaVideoVisibilityTracker, where
  // the on-demand visibility computation will take place.
  //
  // The boolean parameter represents whether a video element meets a given
  // visibility threshold. This threshold (`kVisibilityThreshold`) is defined by
  // the HTMLVideoElement.
  using RequestVisibilityCallback = base::OnceCallback<void(bool)>;

  // The given |player_id| has been requested to report its video visibility.
  virtual void OnRequestVisibility(
      int player_id,
      RequestVisibilityCallback request_visibility_callback);

  // Returns the position for |player_id|.
  virtual std::optional<media_session::MediaPosition> GetPosition(
      int player_id) const;

  // Returns the metadata for |player_id|.
  virtual std::optional<media_session::MediaMetadata> GetMetadata(
      int player_id) const;

  // Returns if picture-in-picture is available for |player_id|.
  virtual bool IsPictureInPictureAvailable(int player_id) const;

  // Returns if a video frame is available for |player_id|.
  virtual bool IsVideoFrameAvailable(int player_id) const;

  // Returns if player's |player_id| video is sufficiently visible.
  virtual bool HasSufficientlyVisibleVideo(int player_id) const;

  // Returns if player |player_id| is using hardware-secure codecs for
  // encrypted video playback.
  virtual bool HasHardwareSecureVideo(int player_id) const;

  // Returns true if the |player_id| has audio tracks.
  virtual bool HasAudio(int player_id) const;

  // Returns true if the |player_id| has video tracks.
  virtual bool HasVideo(int player_id) const;

  // Returns true if `player_id` is paused.
  virtual bool IsPaused(int player_id) const;

  // Returns the id of the audio output device used by |player_id|. Returns the
  // empty string if unavailable.
  virtual std::string GetAudioOutputSinkId(int player_id) const;

  // Returns true if the |player_id| supports audio output device switching.
  virtual bool SupportsAudioOutputDeviceSwitching(int player_id) const;

  virtual media::MediaContentType GetMediaContentType() const;

  // Called when the auto picture in picture information has changed.
  virtual void OnAutoPictureInPictureInfoChanged(
      int player_id,
      const media::PictureInPictureEventsInfo::AutoPipInfo&
          auto_picture_in_picture_info) {}

  // Returns the RenderFrameHost this player observer belongs to. Returns
  // nullptr if unavailable.
  virtual RenderFrameHost* render_frame_host() const;
};

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_MEDIA_SESSION_PLAYER_OBSERVER_H_
