// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_MEDIA_VIDEO_PLAYBACK_METRICS_H_
#define CONTENT_BROWSER_MEDIA_VIDEO_PLAYBACK_METRICS_H_

#include <array>
#include <cstddef>

#include "base/containers/flat_map.h"
#include "base/time/time.h"
#include "content/common/content_export.h"
#include "content/public/browser/web_contents.h"

namespace content {

// Tracks browser-wide playing video streams across visible WebContents (and
// Video Picture-in-Picture players) via push updates from
// MediaWebContentsObserver (mirroring AudibleMetrics).
//
// Emits Media.Video.PlayingSecondsByConcurrentCount on count transitions with
// no polling timers.
class CONTENT_EXPORT VideoPlaybackMetrics {
 public:
  VideoPlaybackMetrics();
  VideoPlaybackMetrics(const VideoPlaybackMetrics&) = delete;
  VideoPlaybackMetrics& operator=(const VideoPlaybackMetrics&) = delete;
  ~VideoPlaybackMetrics();

  // Updates the playing video count for `web_contents_token` and records any
  // elapsed seconds for the prior aggregate count. Retains `web_contents_token`
  // while `playing_video_count` is non-zero. Callers must clear with 0 before
  // the WebContents is destroyed.
  void UpdateWebContentsState(
      const WebContents::UniqueToken& web_contents_token,
      size_t playing_video_count);

  size_t current_total_for_testing() const { return current_total_; }

 private:
  // Exclusive upper bound for the concurrent video count histogram: exact
  // buckets 1..9, with 10+ captured in the overflow bucket (bucket 0 unused).
  static constexpr size_t kMaxTrackedVideos = 10;

  // Recomputes the aggregate playing count across active tabs and records
  // elapsed seconds for the previous count if the total changed.
  void RecomputeAndRecord();

  // Only stores WebContents with `playing_video_count > 0`.
  base::flat_map<WebContents::UniqueToken, size_t> active_web_contents_;
  // Cached sum of `active_web_contents_`.
  size_t current_total_ = 0;
  // Start of the current non-zero count interval. Unset (`is_null()`) when
  // total is 0.
  base::LiveTicks count_start_time_;
  // Sub-second remainders indexed by bucket 1..kMaxTrackedVideos (0 unused).
  std::array<base::TimeDelta, kMaxTrackedVideos + 1> count_time_remainders_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_MEDIA_VIDEO_PLAYBACK_METRICS_H_
