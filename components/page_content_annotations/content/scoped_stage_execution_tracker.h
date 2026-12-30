// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_SCOPED_STAGE_EXECUTION_TRACKER_H_
#define COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_SCOPED_STAGE_EXECUTION_TRACKER_H_

#include <string_view>

#include "base/memory/scoped_refptr.h"

namespace page_content_annotations {

class LogicalPageHandle;

// Move-only RAII tracker for measuring per-stage and cumulative pipeline
// latency and recording completion status for a single page-content pipeline
// stage execution.
//
// Typical usage:
// - Downstream consumers receive a tracker in their consumer callback; root
//   stages create one with `CreateForRootStage()`.
// - Move the tracker across asynchronous callbacks for the lifetime of the
//   stage execution.
// - Call `SetExecutionStatus()` once when the stage reaches a terminal domain
//   outcome (`kSucceeded`, `kSkipped`, `kFailed`, or `kCancelled`).
// - `Status::kPageNavigatedOrClosed` is recorded automatically when the
//   originating `LogicalPageHandle` invalidates before completion (do not pass
//   it to `SetExecutionStatus()`).
// - If destroyed without a status while the logical page remains valid, the
//   destructor records `Status::kCancelled` automatically.
//
// Emits `OptimizationGuide.PageContentMediator.<stage_name>.Status`, and on
// `Status::kSucceeded` also emits `.Latency` (this stage) and `.TotalLatency`
// (cumulative since the root stage).
class ScopedStageExecutionTracker {
 public:
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(PageContentMediatorStageExecutionStatus)
  enum class Status {
    // The stage completed and produced a valid output.
    kSucceeded = 0,
    // The stage was aborted or its result discarded because the user navigated
    // away from or closed the originating page (invalidating its
    // `LogicalPageHandle`, e.g., cross-document navigation, BFCache entry,
    // eligible same-document navigation, or tab closure) before completion.
    kPageNavigatedOrClosed = 1,
    // The stage did not execute because input or scheduling preconditions were
    // not met (e.g., missing required input or deferred work).
    kSkipped = 2,
    // The stage attempted execution while the originating logical page remained
    // valid, but failed to produce a valid output.
    kFailed = 3,
    // The stage was cancelled before reaching a terminal outcome while the
    // originating logical page remained valid (e.g., demand removal, service
    // teardown, or a superseded job).
    kCancelled = 4,
    kMaxValue = kCancelled,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:PageContentMediatorStageExecutionStatus)

  // Creates a tracker for a root pipeline stage bound to `logical_page`,
  // starting both the per-stage and cumulative pipeline timers. `stage_name`
  // must be non-empty and match a `PageContentMediatorStageName` variant in
  // tools/metrics/histograms/metadata/optimization/histograms.xml.
  static ScopedStageExecutionTracker CreateForRootStage(
      std::string_view stage_name,
      LogicalPageHandle& logical_page);

  // Creates a tracker for a downstream pipeline stage, starting a new
  // per-stage timer while inheriting the `LogicalPageHandle` and cumulative
  // pipeline timer from `completed_stage_tracker`. Downstream consumers should
  // normally use the tracker provided to their consumer callback rather than
  // calling this directly; this factory is intended for rare pipeline-plumbing
  // sites (such as `SubscriberRegistry`). `completed_stage_tracker` must
  // already have recorded `Status::kSucceeded` for a still-valid logical page,
  // and `stage_name` must be non-empty and match a
  // `PageContentMediatorStageName` variant in
  // tools/metrics/histograms/metadata/optimization/histograms.xml.
  static ScopedStageExecutionTracker CreateForDownstreamStage(
      std::string_view stage_name,
      const ScopedStageExecutionTracker& completed_stage_tracker);

  ScopedStageExecutionTracker(const ScopedStageExecutionTracker&) = delete;
  ScopedStageExecutionTracker& operator=(const ScopedStageExecutionTracker&) =
      delete;
  ScopedStageExecutionTracker(ScopedStageExecutionTracker&& other) noexcept;
  ScopedStageExecutionTracker& operator=(ScopedStageExecutionTracker&& other) =
      delete;

  ~ScopedStageExecutionTracker();

  // Records the terminal execution `status` immediately, capturing this stage's
  // latency at completion rather than at destruction (for example, before
  // notifying downstream consumers). Must be called at most once, must not be
  // called on a moved-from tracker or after logical page invalidation, and must
  // not pass `Status::kPageNavigatedOrClosed` (which is tracked automatically).
  void SetExecutionStatus(Status status);

  // Returns true if this tracker is active (not moved-from) and has recorded
  // `Status::kSucceeded` for `logical_page`.
  bool HasSucceededFor(const LogicalPageHandle& logical_page) const;

 private:
  class State;

  explicit ScopedStageExecutionTracker(scoped_refptr<State> state);

  scoped_refptr<State> state_;
};

}  // namespace page_content_annotations

#endif  // COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_SCOPED_STAGE_EXECUTION_TRACKER_H_
