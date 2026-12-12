// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CONTENT_RENDERER_FRAME_BOUND_TIMER_H_
#define COMPONENTS_AUTOFILL_CONTENT_RENDERER_FRAME_BOUND_TIMER_H_

#include "base/functional/callback_forward.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "third_party/blink/public/platform/task_type.h"

namespace base {
class SingleThreadTaskRunner;
}  // namespace base

namespace blink {
class WebLocalFrame;
}  // namespace blink

namespace content {
class RenderFrame;
}  // namespace content

namespace autofill {

// A `base::OneShotTimer` bound to a frame's task runner.
//
// Timers in Autofill renderer code should run on one of the associated frame's
// task runners (e.g., `blink::TaskType::kInternalAutofill`) instead of
// `SingleThreadTaskRunner::GetCurrentDefault()`.
//
// The frame's task runners are subject to Blink's scheduling. In particular,
// `blink::TaskType::kInternalAutofill` is subject to pausing, e.g., during
// printing. For more details see
// //third_party/blink/renderer/platform/scheduler/TaskSchedulingInBlink.md.
class FrameBoundOneShotTimer {
 public:
  FrameBoundOneShotTimer(content::RenderFrame& render_frame,
                         blink::TaskType task_type);
  FrameBoundOneShotTimer(blink::WebLocalFrame& web_frame,
                         blink::TaskType task_type);

  FrameBoundOneShotTimer(const FrameBoundOneShotTimer&) = delete;
  FrameBoundOneShotTimer& operator=(const FrameBoundOneShotTimer&) = delete;

  ~FrameBoundOneShotTimer();

  bool IsRunning() const { return timer_.IsRunning(); }
  void Start(const base::Location& posted_from,
             base::TimeDelta delay,
             base::OnceClosure user_task);
  void Stop() { timer_.Stop(); }

 private:
  explicit FrameBoundOneShotTimer(
      scoped_refptr<base::SingleThreadTaskRunner> task_runner);

  base::OneShotTimer timer_;  // nocheck
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CONTENT_RENDERER_FRAME_BOUND_TIMER_H_
