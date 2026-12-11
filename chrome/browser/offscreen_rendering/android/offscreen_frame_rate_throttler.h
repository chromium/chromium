// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_OFFSCREEN_RENDERING_ANDROID_OFFSCREEN_FRAME_RATE_THROTTLER_H_
#define CHROME_BROWSER_OFFSCREEN_RENDERING_ANDROID_OFFSCREEN_FRAME_RATE_THROTTLER_H_

#include <memory>
#include <set>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "content/public/browser/global_routing_id.h"

namespace content {
class WebContents;
}  // namespace content

namespace offscreen_rendering {

// Throttles `BeginFrame` delivery for offscreen-rendered `WebContents` to
// `kActorOffscreenFrameInterval` (default 60ms, ~15-17 FPS) via
// `content::UpdateThrottlingFrameSinks` when `kActorThrottleOffscreenFrameRate`
// is enabled.
//
// Note: `content::UpdateThrottlingFrameSinks` replaces Viz's browser-wide
// `frame_sink_ids_to_throttle_` set (`HostFrameSinkManager::Throttle`).
// `performance_manager::policies::FrameThrottlingPolicy` (behind
// `kThrottleUnimportantFrameRate`) also calls
// `content::UpdateThrottlingFrameSinks`, so the two policies overwrite each
// other if enabled together.
class OffscreenFrameRateThrottler {
 public:
  // Callback invoked to push the current throttled frame-sink set and interval
  // to Viz (defaults to `content::UpdateThrottlingFrameSinks`).
  using UpdateThrottlingCallback = base::RepeatingCallback<
      void(const std::set<content::GlobalRenderFrameHostId>&, base::TimeDelta)>;

  OffscreenFrameRateThrottler();

  OffscreenFrameRateThrottler(const OffscreenFrameRateThrottler&) = delete;
  OffscreenFrameRateThrottler& operator=(const OffscreenFrameRateThrottler&) =
      delete;

  ~OffscreenFrameRateThrottler();

  // Creates a throttler with a custom `update_throttling_callback` (must be
  // non-null) for unit tests.
  static std::unique_ptr<OffscreenFrameRateThrottler> CreateForTesting(
      UpdateThrottlingCallback update_throttling_callback);

  const base::flat_set<content::GlobalRenderFrameHostId>&
  throttled_frames_for_testing() const {
    return throttled_frames_;
  }

  // Returns whether `web_contents`'s primary main frame is currently in
  // `throttled_frames_`. Accepts `nullptr`, returning `false`. Does not retain
  // `web_contents`.
  bool IsThrottledForTesting(const content::WebContents* web_contents) const;

  // Enables or disables offscreen frame-rate throttling for `web_contents`,
  // which must be non-null. When `should_throttle` is true (and throttling is
  // enabled), retains a non-owning pointer and observer in `tracked_contents_`
  // until unthrottled, `web_contents` is destroyed, or `this` is destroyed.
  void SetThrottled(content::WebContents* web_contents, bool should_throttle);

 private:
  class TrackedWebContents;

  explicit OffscreenFrameRateThrottler(
      UpdateThrottlingCallback update_throttling_callback);

  void UpdateThrottledFrames(bool force);

  UpdateThrottlingCallback update_throttling_callback_;
  base::flat_map<raw_ptr<content::WebContents>,
                 std::unique_ptr<TrackedWebContents>>
      tracked_contents_;
  base::flat_set<content::GlobalRenderFrameHostId> throttled_frames_;
};

}  // namespace offscreen_rendering

#endif  // CHROME_BROWSER_OFFSCREEN_RENDERING_ANDROID_OFFSCREEN_FRAME_RATE_THROTTLER_H_
