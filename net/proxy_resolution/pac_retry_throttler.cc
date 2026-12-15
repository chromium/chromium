// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/proxy_resolution/pac_retry_throttler.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/time/time.h"
#include "base/timer/timer.h"

namespace net {

PacRetryThrottler::PacRetryThrottler() = default;

PacRetryThrottler::~PacRetryThrottler() = default;

bool PacRetryThrottler::IsScheduled() const {
  return retry_schedule_timer_.IsRunning();
}

bool PacRetryThrottler::IsInBackoffWindow() const {
  return !next_retry_time_.is_null() &&
         base::TimeTicks::Now() < next_retry_time_;
}

void PacRetryThrottler::ResetRetryState() {
  retry_attempt_count_ = 0;
  has_failed_during_current_load_ = false;
  retry_schedule_timer_.Stop();
  next_retry_time_ = base::TimeTicks();
}

void PacRetryThrottler::OnRuntimeFailure(base::OnceClosure on_retry_ready) {
  // Only schedule one backoff per resolver load until a success.
  if (has_failed_during_current_load_) {
    return;
  }
  has_failed_during_current_load_ = true;
  ScheduleReloadWithDelay(std::move(on_retry_ready));
}

base::TimeDelta PacRetryThrottler::CalculateRetryDelay() const {
  static constexpr std::array<base::TimeDelta, 4> kRetryIntervals{
      base::Seconds(8), base::Seconds(32), base::Minutes(2), base::Hours(4)};
  const size_t idx = std::min(retry_attempt_count_, kRetryIntervals.size() - 1);
  return kRetryIntervals[idx];
}

void PacRetryThrottler::IncrementRetryCount() {
  ++retry_attempt_count_;
}

void PacRetryThrottler::ScheduleReloadWithDelay(
    base::OnceClosure on_retry_ready) {
  base::TimeDelta delay = CalculateRetryDelay();
  IncrementRetryCount();
  next_retry_time_ = base::TimeTicks::Now() + delay;

  // `base::Unretained(this)` is safe because `retry_schedule_timer_` is owned
  // by `this` and cancels on destruction.
  retry_schedule_timer_.Start(
      FROM_HERE, delay,
      base::BindOnce(&PacRetryThrottler::OnRetryScheduleTimerFired,
                     base::Unretained(this), std::move(on_retry_ready)));
}

void PacRetryThrottler::OnRetryScheduleTimerFired(
    base::OnceClosure on_retry_ready) {
  // Clear the failure flag when timer fires to allow new requests/backoffs.
  has_failed_during_current_load_ = false;
  next_retry_time_ = base::TimeTicks();
  std::move(on_retry_ready).Run();
}

}  // namespace net
