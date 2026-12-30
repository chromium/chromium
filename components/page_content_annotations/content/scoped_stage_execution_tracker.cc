// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/scoped_stage_execution_tracker.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted_delete_on_sequence.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/sequenced_task_runner_helpers.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "components/page_content_annotations/content/logical_page_handle.h"

namespace page_content_annotations {

namespace {

void RecordMetrics(std::string_view stage_name,
                   const base::ElapsedTimer& stage_timer,
                   const base::ElapsedTimer& pipeline_timer,
                   ScopedStageExecutionTracker::Status recorded_status) {
  if (recorded_status == ScopedStageExecutionTracker::Status::kSucceeded) {
    base::TimeTicks now;
    const base::TimeDelta stage_latency = stage_timer.Elapsed(&now);
    const base::TimeDelta total_latency = now - pipeline_timer.start_time();
    base::UmaHistogramMediumTimes(
        base::StrCat(
            {"OptimizationGuide.PageContentMediator.", stage_name, ".Latency"}),
        stage_latency);
    base::UmaHistogramMediumTimes(
        base::StrCat({"OptimizationGuide.PageContentMediator.", stage_name,
                      ".TotalLatency"}),
        total_latency);
  }
  base::UmaHistogramEnumeration(
      base::StrCat(
          {"OptimizationGuide.PageContentMediator.", stage_name, ".Status"}),
      recorded_status);
}

}  // namespace

// Heap-allocated so `ScopedStageExecutionTracker` can be freely moved while
// keeping `invalidation_subscription_`'s `base::Unretained(this)` pointer
// valid, and deleted on the originating sequence if an uninvoked callback drops
// the tracker off-sequence during teardown.
class ScopedStageExecutionTracker::State
    : public base::RefCountedDeleteOnSequence<State> {
 public:
  static scoped_refptr<State> CreateForRootStage(
      std::string_view stage_name,
      LogicalPageHandle& logical_page) {
    base::ElapsedTimer timer;
    return base::AdoptRef(new State(stage_name, logical_page, timer, timer));
  }

  static scoped_refptr<State> CreateForDownstreamStage(
      std::string_view stage_name,
      const State& completed_stage_state) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(completed_stage_state.sequence_checker_);
    CHECK(completed_stage_state.status_ == Status::kSucceeded);
    CHECK(completed_stage_state.logical_page_);
    return base::AdoptRef(
        new State(stage_name, *completed_stage_state.logical_page_,
                  base::ElapsedTimer(), completed_stage_state.pipeline_timer_));
  }

  State(const State&) = delete;
  State& operator=(const State&) = delete;

  void SetExecutionStatus(Status new_status) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(new_status != Status::kPageNavigatedOrClosed);
    CHECK(!status_.has_value());
    CHECK(logical_page_);
    status_ = new_status;
    invalidation_subscription_ = {};
    RecordMetrics(stage_name_, stage_timer_, pipeline_timer_, new_status);
  }

  bool HasSucceededFor(const LogicalPageHandle& logical_page) const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return status_ == Status::kSucceeded &&
           logical_page_.get() == &logical_page;
  }

 private:
  friend class base::RefCountedDeleteOnSequence<State>;
  friend class base::DeleteHelper<State>;

  State(std::string_view stage_name,
        LogicalPageHandle& logical_page,
        base::ElapsedTimer stage_timer,
        base::ElapsedTimer pipeline_timer)
      : base::RefCountedDeleteOnSequence<State>(
            base::SequencedTaskRunner::GetCurrentDefault()),
        stage_name_(stage_name),
        stage_timer_(stage_timer),
        pipeline_timer_(pipeline_timer),
        logical_page_(logical_page.GetWeakPtr()),
        invalidation_subscription_(logical_page.RegisterInvalidatedCallback(
            base::BindOnce(&State::OnLogicalPageInvalidated,
                           base::Unretained(this)))) {
    CHECK(!stage_name_.empty());
  }

  ~State() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (!status_.has_value()) {
      RecordMetrics(
          stage_name_, stage_timer_, pipeline_timer_,
          !logical_page_ ? Status::kPageNavigatedOrClosed : Status::kCancelled);
    }
  }

  void OnLogicalPageInvalidated() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(!status_.has_value());
    status_ = Status::kPageNavigatedOrClosed;
    RecordMetrics(stage_name_, stage_timer_, pipeline_timer_,
                  Status::kPageNavigatedOrClosed);
  }

  const std::string stage_name_;
  const base::ElapsedTimer stage_timer_;
  const base::ElapsedTimer pipeline_timer_;
  std::optional<Status> status_;
  base::WeakPtr<LogicalPageHandle> logical_page_;
  base::CallbackListSubscription invalidation_subscription_;
  SEQUENCE_CHECKER(sequence_checker_);
};

// static
ScopedStageExecutionTracker ScopedStageExecutionTracker::CreateForRootStage(
    std::string_view stage_name,
    LogicalPageHandle& logical_page) {
  return ScopedStageExecutionTracker(
      State::CreateForRootStage(stage_name, logical_page));
}

// static
ScopedStageExecutionTracker
ScopedStageExecutionTracker::CreateForDownstreamStage(
    std::string_view stage_name,
    const ScopedStageExecutionTracker& completed_stage_tracker) {
  CHECK(completed_stage_tracker.state_);
  return ScopedStageExecutionTracker(State::CreateForDownstreamStage(
      stage_name, *completed_stage_tracker.state_));
}

ScopedStageExecutionTracker::ScopedStageExecutionTracker(
    scoped_refptr<State> state)
    : state_(std::move(state)) {}

ScopedStageExecutionTracker::ScopedStageExecutionTracker(
    ScopedStageExecutionTracker&& other) noexcept = default;

ScopedStageExecutionTracker::~ScopedStageExecutionTracker() = default;

void ScopedStageExecutionTracker::SetExecutionStatus(Status status) {
  CHECK(state_);
  state_->SetExecutionStatus(status);
}

bool ScopedStageExecutionTracker::HasSucceededFor(
    const LogicalPageHandle& logical_page) const {
  return state_ && state_->HasSucceededFor(logical_page);
}

}  // namespace page_content_annotations
