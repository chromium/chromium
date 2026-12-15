// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_MEDIACAPTUREFROMELEMENT_TIMED_CANVAS_DRAW_LISTENER_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_MEDIACAPTUREFROMELEMENT_TIMED_CANVAS_DRAW_LISTENER_H_

#include <memory>
#include <optional>

#include "base/time/time.h"
#include "third_party/blink/renderer/modules/mediacapturefromelement/canvas_capture_handler.h"
#include "third_party/blink/renderer/modules/mediacapturefromelement/on_request_canvas_draw_listener.h"
#include "third_party/blink/renderer/modules/modules_export.h"

namespace blink {

class MODULES_EXPORT TimedCanvasDrawListener final
    : public OnRequestCanvasDrawListener {
 public:
  TimedCanvasDrawListener(std::unique_ptr<CanvasCaptureHandler>,
                          double frame_rate);
  ~TimedCanvasDrawListener() override;

  NewFrameCallback GetNewFrameCallback() final;

 private:
  bool IsFrameCaptureRequested(base::TimeTicks now) const final;

  // Frame ticks are at `start_time_` + k * `frame_interval_`. Ticks missed
  // during a gap without paints, e.g. a system suspend, are skipped.
  const base::TimeTicks start_time_;
  const base::TimeDelta frame_interval_;
  // The first tick after the last capture, if any.
  std::optional<base::TimeTicks> next_frame_time_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_MEDIACAPTUREFROMELEMENT_TIMED_CANVAS_DRAW_LISTENER_H_
