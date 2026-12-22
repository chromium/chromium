// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/top_chrome/webui_contents_prerenderer.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory_coordinator/traits.h"
#include "base/process/kill.h"
#include "base/task/task_traits.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"

namespace {

// The prerenderer compares the memory limit with pressure thresholds and has
// nothing to scale with it, so neither set of traits supports a memory limit.
constexpr base::MemoryConsumerTraits kPassiveTraits(
    base::MemoryConsumerTraits::ConsumerType::kPassive,
    base::MemoryConsumerTraits::SupportsMemoryLimit::kNo,
    base::MemoryConsumerTraits::InProcess::kNo);

// Dropping a spare loses no user state, but building a new one loads the WebUI
// again. Stateful, because refills are skipped at or below the evict limit, so
// the spare stays dropped until the limit rises.
constexpr base::MemoryConsumerTraits kEvictingTraits(
    base::MemoryConsumerTraits::EstimatedMemoryUsage::kMedium,
    base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kReads,
    base::MemoryConsumerTraits::InformationRetention::kLossless,
    base::MemoryConsumerTraits::ExecutionType::kSynchronous,
    base::MemoryConsumerTraits::SupportsMemoryLimit::kNo,
    base::MemoryConsumerTraits::InProcess::kNo,
    base::MemoryConsumerTraits::RecreateMemoryCost::kExpensive);

}  // namespace

WebUIContentsPrerenderer::WebUIContentsPrerenderer(Delegate& delegate,
                                                   const Params& params)
    : delegate_(delegate), params_(params) {
  timer_.SetTaskRunner(
      content::GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT}));
  memory_consumer_registration_.emplace(
      params_.consumer_name,
      params_.evict_memory_limit ? kEvictingTraits : kPassiveTraits, this,
      base::MemoryConsumerRegistration::CheckUnregister::kDisabled);
}

WebUIContentsPrerenderer::~WebUIContentsPrerenderer() = default;

WebUIContentsPrerenderer::TakeOutcome WebUIContentsPrerenderer::Take() {
  if (!spare_) {
    if (timer_.IsRunning()) {
      if (!waiting_for_delay_) {
        return {nullptr, TakeResult::kNoSpareRefillWaitingForPaint};
      }
      return {nullptr, base::TimeTicks::Now() >= timer_.desired_run_time()
                           ? TakeResult::kNoSpareRefillQueued
                           : TakeResult::kNoSpareRefillWaitingForDelay};
    }
    switch (idle_reason_) {
      case IdleReason::kNotScheduled:
        return {nullptr, TakeResult::kNoSpareNotScheduled};
      case IdleReason::kReset:
        return {nullptr, TakeResult::kNoSpareReset};
      case IdleReason::kSkippedMemoryPressure:
        return {nullptr, TakeResult::kNoSpareSkippedMemoryPressure};
      case IdleReason::kEvictedMemoryPressure:
        return {nullptr, TakeResult::kNoSpareEvictedMemoryPressure};
      case IdleReason::kCreateReturnedNull:
        return {nullptr, TakeResult::kNoSpareCreateReturnedNull};
    }
  }
  TakeResult result = TakeResult::kAdopted;
  // A consumer observes its WebContents' renderer only after taking it, so it
  // would not recover a spare whose renderer exited before, for any reason.
  // This checks the spare's own frame: a shared renderer process may have
  // relaunched for other WebContents while this one stays dead.
  if (spare_->GetCrashedStatus() != base::TERMINATION_STATUS_STILL_RUNNING) {
    result = TakeResult::kDroppedCrashed;
  } else if (spare_->CompletedFirstVisuallyNonEmptyPaint()) {
    // First-paint notifications are one-shot, so a consumer that waits for
    // the spare's first paint would never see it.
    result = TakeResult::kDroppedAlreadyPainted;
  } else if (!delegate_->IsSpareCurrent(*spare_)) {
    result = TakeResult::kDroppedStale;
  }
  idle_reason_ = IdleReason::kNotScheduled;
  if (result == TakeResult::kAdopted) {
    return {std::move(spare_), result};
  }
  spare_.reset();
  return {nullptr, result};
}

void WebUIContentsPrerenderer::ScheduleRefill(
    content::WebContents* taken_contents) {
  CancelRefill();
  Observe(taken_contents);

  if (taken_contents && taken_contents->CompletedFirstVisuallyNonEmptyPaint()) {
    StartDelay();
    return;
  }

  awaiting_refill_contents_ = !taken_contents;
  // Unretained is safe: `this` owns `timer_`.
  timer_.Start(FROM_HERE, params_.paint_deadline,
               base::BindOnce(&WebUIContentsPrerenderer::StartDelay,
                              base::Unretained(this)));
}

void WebUIContentsPrerenderer::ObservePendingRefill(
    content::WebContents* contents) {
  if (!contents || !awaiting_refill_contents_) {
    return;
  }
  awaiting_refill_contents_ = false;
  if (contents->CompletedFirstVisuallyNonEmptyPaint()) {
    StartDelay();
    return;
  }
  // Keep the existing `paint_deadline` timer running as the fallback.
  Observe(contents);
}

void WebUIContentsPrerenderer::BuildSpareNow() {
  if (!spare_) {
    Refill();
  }
  if (spare_) {
    CancelRefill();
  }
}

void WebUIContentsPrerenderer::Reset() {
  CancelRefill();
  spare_.reset();
  idle_reason_ = IdleReason::kReset;
}

void WebUIContentsPrerenderer::DidFirstVisuallyNonEmptyPaint() {
  StartDelay();
}

bool WebUIContentsPrerenderer::IsPassive() const {
  return !params_.evict_memory_limit.has_value();
}

void WebUIContentsPrerenderer::OnReleaseMemory() {
  // No consumer uses the spare yet, so dropping it only leaves the next take
  // empty. `Refill()` builds no new spare until the limit rises above the
  // evict limit.
  if (spare_ && params_.evict_memory_limit &&
      memory_limit() <= *params_.evict_memory_limit) {
    spare_.reset();
    idle_reason_ = IdleReason::kEvictedMemoryPressure;
  }
}

void WebUIContentsPrerenderer::OnUpdateMemoryLimit() {
  // The limit is read when needed, in `OnReleaseMemory()` and `Refill()`.
}

void WebUIContentsPrerenderer::StartDelay() {
  awaiting_refill_contents_ = false;
  waiting_for_delay_ = true;
  Observe(nullptr);
  // Unretained is safe: `this` owns `timer_`.
  timer_.Start(FROM_HERE, params_.delay,
               base::BindOnce(&WebUIContentsPrerenderer::Refill,
                              base::Unretained(this)));
}

void WebUIContentsPrerenderer::Refill() {
  // The evict limit also skips the refill, since it would drop the new spare.
  if (memory_limit() <= params_.skip_memory_limit ||
      (params_.evict_memory_limit &&
       memory_limit() <= *params_.evict_memory_limit)) {
    TRACE_EVENT_INSTANT("initial_webui",
                        "WebUIContentsPrerenderer::RefillSkipped", "reason",
                        "memory_pressure");
    idle_reason_ = IdleReason::kSkippedMemoryPressure;
    return;
  }
  if (std::unique_ptr<content::WebContents> spare = delegate_->CreateSpare()) {
    spare_ = std::move(spare);
  } else {
    TRACE_EVENT_INSTANT("initial_webui",
                        "WebUIContentsPrerenderer::RefillSkipped", "reason",
                        "create_returned_null");
    idle_reason_ = IdleReason::kCreateReturnedNull;
  }
}

void WebUIContentsPrerenderer::CancelRefill() {
  awaiting_refill_contents_ = false;
  waiting_for_delay_ = false;
  Observe(nullptr);
  timer_.Stop();
}
