// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediacapturefromelement/timed_canvas_draw_listener.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/check_op.h"
#include "base/time/time.h"
#include "media/base/limits.h"
#include "third_party/blink/renderer/modules/mediacapturefromelement/canvas_capture_handler.h"

namespace blink {

TimedCanvasDrawListener::TimedCanvasDrawListener(
    std::unique_ptr<CanvasCaptureHandler> handler,
    double frame_rate)
    : OnRequestCanvasDrawListener(std::move(handler)),
      start_time_(base::TimeTicks::Now()),
      // AutoCanvasDrawListener already limits captures to this rate. Capping
      // here also keeps the interval non-zero.
      frame_interval_(
          std::max(base::Hertz(frame_rate),
                   base::Hertz(media::limits::kMaxFramesPerSecond))) {
  CHECK_GT(frame_rate, 0.0);
}

TimedCanvasDrawListener::~TimedCanvasDrawListener() = default;

CanvasDrawListener::NewFrameCallback
TimedCanvasDrawListener::GetNewFrameCallback() {
  auto callback = OnRequestCanvasDrawListener::GetNewFrameCallback();
  if (!frame_interval_.is_max()) {
    // The first tick strictly after `last_frame_time_`, so a late draw does
    // not shift the cadence.
    next_frame_time_ =
        last_frame_time_ +
        (frame_interval_ - (last_frame_time_ - start_time_) % frame_interval_);
  }
  return callback;
}

bool TimedCanvasDrawListener::IsFrameCaptureRequested(
    base::TimeTicks now) const {
  return frame_capture_requested_ ||
         (next_frame_time_ && now >= *next_frame_time_);
}

}  // namespace blink
