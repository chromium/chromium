// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/renderer/frame_bound_timer.h"

#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "content/public/renderer/render_frame.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/web/web_local_frame.h"

namespace autofill {

FrameBoundOneShotTimer::FrameBoundOneShotTimer(
    content::RenderFrame& render_frame,
    blink::TaskType task_type)
    : FrameBoundOneShotTimer(render_frame.GetTaskRunner(task_type)) {}

FrameBoundOneShotTimer::FrameBoundOneShotTimer(blink::WebLocalFrame& web_frame,
                                               blink::TaskType task_type)
    : FrameBoundOneShotTimer(web_frame.GetTaskRunner(task_type)) {}

FrameBoundOneShotTimer::FrameBoundOneShotTimer(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner) {
  CHECK(task_runner);
  timer_.SetTaskRunner(std::move(task_runner));
}

FrameBoundOneShotTimer::~FrameBoundOneShotTimer() = default;

void FrameBoundOneShotTimer::Start(const base::Location& posted_from,
                                   base::TimeDelta delay,
                                   base::OnceClosure user_task) {
  timer_.Start(posted_from, delay, std::move(user_task));
}

}  // namespace autofill
