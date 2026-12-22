// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/video_playback_metrics.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "base/metrics/histogram.h"
#include "base/metrics/histogram_base.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"

namespace content {

VideoPlaybackMetrics::VideoPlaybackMetrics() = default;

VideoPlaybackMetrics::~VideoPlaybackMetrics() = default;

void VideoPlaybackMetrics::UpdateWebContentsState(
    const WebContents::UniqueToken& web_contents_token,
    size_t playing_video_count) {
  auto it = active_web_contents_.find(web_contents_token);
  if (playing_video_count == 0) {
    if (it == active_web_contents_.end()) {
      return;
    }
    active_web_contents_.erase(it);
  } else if (it != active_web_contents_.end()) {
    if (it->second == playing_video_count) {
      return;
    }
    it->second = playing_video_count;
  } else {
    active_web_contents_.emplace(web_contents_token, playing_video_count);
  }

  RecomputeAndRecord();
}

void VideoPlaybackMetrics::RecomputeAndRecord() {
  size_t new_total = 0;
  for (const auto& [token, count] : active_web_contents_) {
    new_total += count;
  }

  if (new_total == current_total_) {
    return;
  }

  const base::LiveTicks now = base::LiveTicks::Now();
  if (current_total_ > 0 && !count_start_time_.is_null()) {
    const size_t bucket = std::min(current_total_, kMaxTrackedVideos);
    base::TimeDelta& remainder = count_time_remainders_[bucket];
    remainder += now - count_start_time_;
    if (const int64_t total_seconds = remainder.InSeconds();
        total_seconds > 0) {
      remainder -= base::Seconds(total_seconds);
      base::LinearHistogram::FactoryGet(
          "Media.Video.PlayingSecondsByConcurrentCount", /*minimum=*/1,
          /*maximum=*/static_cast<int>(kMaxTrackedVideos),
          /*bucket_count=*/kMaxTrackedVideos + 1,
          base::HistogramBase::kUmaTargetedHistogramFlag)
          ->AddCount(static_cast<int>(bucket),
                     base::saturated_cast<int>(total_seconds));
    }
  }

  count_start_time_ = (new_total > 0) ? now : base::LiveTicks();
  current_total_ = new_total;
}

}  // namespace content
