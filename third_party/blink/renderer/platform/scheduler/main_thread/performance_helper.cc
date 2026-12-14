// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/scheduler/main_thread/performance_helper.h"

#include <algorithm>

#include "base/check.h"
#include "base/task/common/lazy_now.h"
#include "base/time/time.h"

namespace blink::scheduler {

using Params = PerformanceHelper::Params;
using BoostType = PerformanceHelper::BoostType;

void PerformanceHelper::Configure(Params params) {
  CHECK(params.callback);
  CHECK(!params_.callback);
  params_ = std::move(params);
}

void PerformanceHelper::SetHighPerformanceAllowed(bool allowed,
                                                  base::LazyNow* now) {
  if (high_performance_allowed_ == allowed) {
    return;
  }
  high_performance_allowed_ = allowed;
  // Skip re-evaluation (and clock reads) unless a high-performance window is
  // armed or active; otherwise toggling eligibility cannot change state.
  if (high_perf_expires_at_.is_null() && state_ != State::kHighPerformance) {
    return;
  }
  MaybeUpdateStateAndInvokeCallback(now);
}

bool PerformanceHelper::NeedsCheck() const {
  if (!params_.callback) {
    return false;
  }
  // Keep checking while a high-performance window is armed or active so
  // expiry and periodic re-applies
  // (`params_.high_performance_reapply_interval`) run on time.
  if (!high_perf_expires_at_.is_null() || state_ == State::kHighPerformance) {
    return true;
  }
  // Once efficiency mode has settled into `kEfficient` with no newer boost,
  // task completions cannot change state until `Add()` arms a new deadline.
  return params_.enable_efficiency_mode &&
         (state_ != State::kEfficient || !normal_expires_at_.is_null());
}

base::TimeDelta PerformanceHelper::GetDuration(const BoostType type) const {
  switch (type) {
    case BoostType::kScroll:
      return params_.scrolling_boost;
    case BoostType::kTapOrTyping:
      return params_.input_boost;
    case BoostType::kPageLoad:
      return params_.loading_boost;
    case BoostType::kHighPerformancePageLoad:
      return params_.high_performance_loading_boost;
  }
}

void PerformanceHelper::Add(const BoostType type, base::LazyNow* now) {
  if (!params_.callback) {
    return;
  }
  if (type == BoostType::kHighPerformancePageLoad) {
    if (params_.high_performance_loading_boost.is_positive()) {
      high_perf_expires_at_ =
          std::max(high_perf_expires_at_,
                   now->Now() + params_.high_performance_loading_boost);
      // Only re-evaluate immediately when high-performance mode is allowed;
      // otherwise leave the deadline armed without triggering an unrelated
      // efficiency transition before the caller's `kPageLoad` boost runs.
      if (high_performance_allowed_) {
        MaybeUpdateStateAndInvokeCallback(now);
      }
    }
    return;
  }
  if (params_.enable_efficiency_mode) {
    normal_expires_at_ =
        std::max(normal_expires_at_, now->Now() + GetDuration(type));
  }
  MaybeUpdateStateAndInvokeCallback(now);
}

void PerformanceHelper::MaybeUpdateStateAndInvokeCallback(base::LazyNow* now) {
  if (!NeedsCheck()) {
    return;
  }

  const base::TimeTicks cur = now->Now();
  if (cur >= high_perf_expires_at_) {
    high_perf_expires_at_ = base::TimeTicks();
  }
  if (cur >= normal_expires_at_) {
    normal_expires_at_ = base::TimeTicks();
  }

  // An active foreground page load (`kHighPerformance`) overrides idle
  // efficiency capping (`kEfficient`) so overlapping features never pin a
  // fresh visible commit off big cores.
  State target = State::kNormal;
  if (!high_perf_expires_at_.is_null() && high_performance_allowed_) {
    target = State::kHighPerformance;
  } else if (params_.enable_efficiency_mode && normal_expires_at_.is_null()) {
    target = State::kEfficient;
  }

  const bool state_changed = target != state_;
  // Periodically re-apply `State::kHighPerformance` when configured via
  // `params_.high_performance_reapply_interval`.
  const bool should_reapply =
      !state_changed && target == State::kHighPerformance &&
      params_.high_performance_reapply_interval.is_positive() &&
      cur - last_applied_time_ >= params_.high_performance_reapply_interval;

  if (state_changed || should_reapply) {
    if (params_.callback.Run(target)) {
      state_ = target;
      last_applied_time_ = cur;
    } else if (target == State::kHighPerformance) {
      // Give up for the remainder of this load window on failure rather than
      // retrying on every subsequent tick.
      high_perf_expires_at_ = base::TimeTicks();
    }
  }
}

PerformanceHelper::~PerformanceHelper() {
  // Reset everything back to unrestricted scheduling when leaving a non-normal
  // state.
  if (params_.callback && state_ != State::kNormal) {
    if (params_.callback.Run(State::kNormal)) {
      state_ = State::kNormal;
    }
  }
}

}  // namespace blink::scheduler
