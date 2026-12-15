// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_PROXY_RESOLUTION_PAC_RETRY_THROTTLER_H_
#define NET_PROXY_RESOLUTION_PAC_RETRY_THROTTLER_H_

#include <cstddef>

#include "base/functional/callback_forward.h"
#include "base/time/time.h"
#include "base/timer/timer.h"

namespace net {

// Throttles repeated PAC evaluations after runtime/parse errors to avoid
// repeatedly invoking the resolver (e.g., WinHTTP) and re-fetching the PAC
// script aggressively. This backoff is separate from the fetch poller
// (`PacFileDeciderPoller`), which schedules retries for initial fetch failures.
class PacRetryThrottler {
 public:
  PacRetryThrottler();

  PacRetryThrottler(const PacRetryThrottler&) = delete;
  PacRetryThrottler& operator=(const PacRetryThrottler&) = delete;

  ~PacRetryThrottler();

  // Returns whether a retry is currently scheduled.
  bool IsScheduled() const;

  bool IsInBackoffWindow() const;

  bool has_failed_during_current_load() const {
    return has_failed_during_current_load_;
  }

  // Clears throttling and cancels any scheduled retry.
  void ResetRetryState();

  // Records a runtime PAC failure and schedules `on_retry_ready` after the
  // current backoff delay if one isn't already scheduled for the current
  // resolver load cycle. Automatically clears the per-load failure flag before
  // invoking `on_retry_ready`.
  void OnRuntimeFailure(base::OnceClosure on_retry_ready);

 private:
  // Backoff cadence matches documented fetch failure policy; see docs:
  // https://chromium.googlesource.com/chromium/src/+/HEAD/net/docs/proxy.md
  // 8s -> 32s -> 2m -> 4h (then stay at 4h).
  base::TimeDelta CalculateRetryDelay() const;

  void IncrementRetryCount();
  void ScheduleReloadWithDelay(base::OnceClosure on_retry_ready);
  void OnRetryScheduleTimerFired(base::OnceClosure on_retry_ready);

  size_t retry_attempt_count_ = 0;               // Backoff steps applied.
  bool has_failed_during_current_load_ = false;  // Prevent double-scheduling.
  base::OneShotTimer retry_schedule_timer_;      // Schedules ForceReload.
  base::TimeTicks next_retry_time_;
};

}  // namespace net

#endif  // NET_PROXY_RESOLUTION_PAC_RETRY_THROTTLER_H_
