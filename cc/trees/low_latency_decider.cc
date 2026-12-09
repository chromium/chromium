// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/trees/low_latency_decider.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/time/default_tick_clock.h"
#include "base/time/tick_clock.h"

namespace cc {
namespace {

int64_t ToDeadlineMicroseconds(base::TimeTicks ticks) {
  return std::max<int64_t>(0, ticks.since_origin().InMicroseconds());
}

}  // namespace

LowLatencyDeadlineState::LowLatencyDeadlineState() = default;
LowLatencyDeadlineState::~LowLatencyDeadlineState() = default;

void LowLatencyDeadlineState::SetUntil(base::TimeTicks until,
                                       bool tighten_only) {
  const int64_t target_us = ToDeadlineMicroseconds(until);
  if (!tighten_only) {
    until_us_.store(target_us, std::memory_order_relaxed);
    return;
  }
  int64_t current = until_us_.load(std::memory_order_relaxed);
  while (current > 0 && (target_us == 0 || target_us < current)) {
    if (until_us_.compare_exchange_weak(current, target_us,
                                        std::memory_order_relaxed,
                                        std::memory_order_relaxed)) {
      break;
    }
  }
}

void LowLatencyDeadlineState::Clear() {
  until_us_.store(0, std::memory_order_relaxed);
}

base::TimeTicks LowLatencyDeadlineState::LoadUntil() const {
  const int64_t until_us = until_us_.load(std::memory_order_relaxed);
  return until_us > 0 ? base::TimeTicks() + base::Microseconds(until_us)
                      : base::TimeTicks();
}

void LowLatencyDeadlineState::ClearIfEquals(base::TimeTicks expected) {
  int64_t expected_us = ToDeadlineMicroseconds(expected);
  if (expected_us <= 0) {
    return;
  }
  until_us_.compare_exchange_strong(expected_us, 0, std::memory_order_relaxed,
                                    std::memory_order_relaxed);
}

LowLatencyDecider::LowLatencyDecider(bool trees_in_viz_in_viz_process)
    : trees_in_viz_in_viz_process_(trees_in_viz_in_viz_process),
      tick_clock_(*base::DefaultTickClock::GetInstance()) {}

LowLatencyDecider::~LowLatencyDecider() = default;

void LowLatencyDecider::SetDeadlineState(
    scoped_refptr<LowLatencyDeadlineState> state) {
  CHECK(state);
  deadline_state_ = std::move(state);
}

void LowLatencyDecider::SetUntilForTesting(base::TimeTicks until,
                                           bool tighten_only) {
  if (!deadline_state_) {
    deadline_state_ = base::MakeRefCounted<LowLatencyDeadlineState>();
  }
  deadline_state_->SetUntil(until, tighten_only);
}

void LowLatencyDecider::OnInputEvent() {
  if (deadline_state_) {
    deadline_state_->Clear();
  }
  low_latency_until_from_client_ = base::TimeTicks();
}

void LowLatencyDecider::SetLowLatencyUntilFromClient(
    base::TimeTicks low_latency_until) {
  low_latency_until_from_client_ = low_latency_until;
}

void LowLatencyDecider::SetTickClockForTesting(
    const base::TickClock* tick_clock) {
  tick_clock_ = raw_ref<const base::TickClock>::from_ptr(
      tick_clock ? tick_clock : base::DefaultTickClock::GetInstance());
}

std::optional<base::TimeTicks> LowLatencyDecider::UpdateAndQueryLowLatencyUntil(
    bool is_actively_scrolling) {
  if (trees_in_viz_in_viz_process_) {
    if (low_latency_until_from_client_.is_null()) {
      return std::nullopt;
    }
    if (is_actively_scrolling ||
        tick_clock_->NowTicks() >= low_latency_until_from_client_) {
      low_latency_until_from_client_ = base::TimeTicks();
      return std::nullopt;
    }
    return low_latency_until_from_client_;
  }
  if (!deadline_state_) {
    return std::nullopt;
  }
  const base::TimeTicks until = deadline_state_->LoadUntil();
  if (until.is_null()) {
    return std::nullopt;
  }
  if (is_actively_scrolling || tick_clock_->NowTicks() >= until) {
    deadline_state_->ClearIfEquals(until);
    return std::nullopt;
  }
  return until;
}

}  // namespace cc
