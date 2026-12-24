// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/scheduler/idle_deadline.h"

#include <algorithm>

#include "base/time/time.h"
#include "third_party/blink/public/common/performance/time_clamper.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/core/timing/performance.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"

namespace blink {

IdleDeadline::IdleDeadline(base::TimeTicks deadline,
                           bool cross_origin_isolated_capability,
                           CallbackType callback_type)
    : deadline_(deadline),
      cross_origin_isolated_capability_(cross_origin_isolated_capability),
      callback_type_(callback_type) {}

// https://w3c.github.io/requestidlecallback/#dom-idledeadline-timeremaining
double IdleDeadline::timeRemaining() const {
  const base::TimeTicks now = base::TimeTicks::Now();
  if (now >= deadline_ ||
      ThreadScheduler::Current()->ShouldYieldForHighPriorityWork()) {
    return 0;
  }

  // Round the deadline down to the coarsened clock resolution, so that the
  // result is always less than one resolution step above the time actually
  // remaining.
  const base::TimeDelta resolution =
      base::Microseconds(cross_origin_isolated_capability_
                             ? TimeClamper::kFineResolutionMicroseconds
                             : TimeClamper::kCoarseResolutionMicroseconds);
  const base::TimeDelta deadline =
      deadline_.since_origin().FloorToMultiple(resolution);
  const base::TimeDelta coarsened_now =
      Performance::ClampTimeResolutionToTimeDelta(
          now.since_origin(), cross_origin_isolated_capability_);
  return std::max(deadline - coarsened_now, base::TimeDelta())
      .InMillisecondsF();
}

}  // namespace blink
