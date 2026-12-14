// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "third_party/blink/renderer/platform/platform_export.h"

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_SCHEDULER_MAIN_THREAD_PERFORMANCE_HELPER_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_SCHEDULER_MAIN_THREAD_PERFORMANCE_HELPER_H_

namespace base {
class LazyNow;
}  // namespace base

namespace blink::scheduler {

// Manages CPU performance states (`kEfficient`, `kNormal`, `kHighPerformance`)
// in coordination with `MainThreadSchedulerImpl`'s `UseCase`s and foreground
// page-load events. Owned and accessed solely on the main thread.
class PLATFORM_EXPORT PerformanceHelper {
 public:
  enum class State {
    // Cap maximum performance / energy (e.g., disallow big cores while idle).
    kEfficient,
    // Default unrestricted scheduling across all cores.
    kNormal,
    // Lift minimum performance floor (e.g., exclude little cores during
    // foreground page loads).
    kHighPerformance,
  };

  // Applies `state` and returns true if the platform accepted the change.
  // Returning false when applying `State::kHighPerformance` drops the current
  // high-performance window instead of retrying on every subsequent tick.
  using UpdateStateCallback = base::RepeatingCallback<bool(State state)>;

  struct Params {
    // When true, transitions to `State::kEfficient` whenever no boost is
    // active.
    bool enable_efficiency_mode = false;
    base::TimeDelta loading_boost;
    base::TimeDelta scrolling_boost;
    base::TimeDelta input_boost;

    // Positive duration enables `State::kHighPerformance` for
    // `BoostType::kHighPerformancePageLoad` while
    // `SetHighPerformanceAllowed(true)` holds.
    base::TimeDelta high_performance_loading_boost;

    // If positive, periodically re-invokes `callback` while in
    // `State::kHighPerformance`.
    base::TimeDelta high_performance_reapply_interval;

    UpdateStateCallback callback;
  };

  // Boosts may overlap and are not mutually exclusive (e.g., a visible
  // outermost cross-document commit adds both `kHighPerformancePageLoad` and
  // `kPageLoad`).
  // - `kScroll`, `kTapOrTyping`, and `kPageLoad` share a deadline that keeps
  //   the state at least `State::kNormal` (preventing `State::kEfficient`).
  // - `kHighPerformancePageLoad` has an independent deadline that elevates the
  //   state to `State::kHighPerformance` while allowed, taking precedence over
  //   both `State::kNormal` and `State::kEfficient`.
  enum class BoostType {
    kScroll,                   // A main-thread blocking scroll.
    kTapOrTyping,              // Discrete input needing short responsiveness.
    kPageLoad,                 // Page load or navigation.
    kHighPerformancePageLoad,  // Visible outermost cross-document load.
  };

  // Restores `State::kNormal` if a non-default state is currently applied so
  // threads reused across sequential scheduler instances (e.g., unit tests) do
  // not retain restricted affinity.
  ~PerformanceHelper();

  // Configures the helper based on `params`. Must be called at most once,
  // before any other method, with a non-null `params.callback`. Until called,
  // this helper is a no-op.
  void Configure(Params params);

  // Controls whether `State::kHighPerformance` may currently be applied (e.g.,
  // false while backgrounded, hidden, or paused) and invokes `callback` if a
  // state transition is needed.
  void SetHighPerformanceAllowed(bool allowed, base::LazyNow* now);

  // Extends the boost deadline for `type` and invokes `callback` if the
  // desired state changed or requires re-application.
  void Add(BoostType type, base::LazyNow* now);

  // Recomputes the `State` from active boost deadlines and invokes
  // `callback` as needed. Must be called periodically (e.g., on task completion
  // or frame boundaries) even when no inputs have changed so that time-based
  // transitions run.
  void MaybeUpdateStateAndInvokeCallback(base::LazyNow* now);

  State current_state() const { return state_; }

 private:
  bool NeedsCheck() const;
  base::TimeDelta GetDuration(BoostType) const;

  Params params_;
  // Active deadline for `State::kNormal` (before returning to
  // `State::kEfficient`); null means unarmed/expired.
  base::TimeTicks normal_expires_at_;
  // Active deadline for `State::kHighPerformance`; null means unarmed/expired.
  base::TimeTicks high_perf_expires_at_;
  // Time when `params_.callback` last returned true. Used to rate-limit
  // periodic `State::kHighPerformance` re-applications when
  // `params_.high_performance_reapply_interval` is positive.
  base::TimeTicks last_applied_time_;
  bool high_performance_allowed_ = false;
  // Last `State` accepted by `callback` (used for debouncing and teardown).
  State state_ = State::kNormal;
};

}  // namespace blink::scheduler

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_SCHEDULER_MAIN_THREAD_PERFORMANCE_HELPER_H_
