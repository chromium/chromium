// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TOOL_CONTROLLER_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TOOL_CONTROLLER_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/common/actor.mojom-forward.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"

namespace actor {

class ActorTask;
class AggregatedJournal;
enum class ActorBundleBoundaryReason;
class Tool;
class ToolRequest;
class ToolResult;

// Entry point into actor tool usage. ToolController is a profile-scoped,
// ExecutionEngine-owned object. This class routes a tool use request to the
// appropriate browser tool or to a corresponding executor in the renderer for
// page-level tools.
class ToolController {
 public:
  using ValidateCallback = base::OnceCallback<void(mojom::ActionResultPtr)>;
  using ToolResultCallback = base::OnceCallback<void(ToolResult)>;

  // Returns why the next request can't continue the bundle, or `std::nullopt`
  // if it can.
  using BoundaryReasonCallback =
      base::OnceCallback<std::optional<ActorBundleBoundaryReason>()>;

  // Encapsulates the shared bundle `PageStabilityConfig` and continuation
  // callback passed into `Invoke()` when observation deferral may be used.
  struct DeferredObservation {
    DeferredObservation(ObservationDelayController::PageStabilityConfig config,
                        BoundaryReasonCallback get_boundary_reason);
    ~DeferredObservation();
    DeferredObservation(DeferredObservation&&) noexcept;
    DeferredObservation& operator=(DeferredObservation&&) noexcept;

    ObservationDelayController::PageStabilityConfig config;
    // Called when the tool finishes to check whether the next request still
    // continues the bundle on the same document.
    BoundaryReasonCallback get_boundary_reason;
  };

  enum class State {
    kInit = 0,
    kReady,  // Ready for CreateToolAndValidate().
    kCreating,
    kValidating,
    kPostValidate,
    kInvokable,  // Ready for Invoke().
    kPreInvoke,
    kInvoking,
    kPostInvoke,
  };

  ToolController(ActorTask& actor_task, ToolDelegate& tool_delegate);
  ~ToolController();
  ToolController(const ToolController&) = delete;
  ToolController& operator=(const ToolController&) = delete;

  // Invokes a tool action.
  void CreateToolAndValidate(const ToolRequest& request,
                             ValidateCallback callback);
  // Invokes the tool prepared by `CreateToolAndValidate()`. When
  // `deferred_observation` is set, page-stability waiting is deferred so the
  // next tool in the bundle can reuse the observation delayer instead of
  // waiting immediately. The tool still waits when it finishes if it failed,
  // the page navigated, or `deferred_observation->get_boundary_reason` returns
  // a reason, which is then recorded to Bundle.BoundaryReason.
  // If the wait is deferred, the caller must either invoke another tool or call
  // `SettlePendingObservation()` (or `Cancel()`) before finishing.
  void Invoke(
      ToolResultCallback result_callback,
      std::optional<DeferredObservation> deferred_observation = std::nullopt);
  void Pause();
  void Cancel();

  // Cancels and clears the active tool, if any, returning to the ready state.
  // Unlike `Cancel()`, this preserves any pending deferred observation from a
  // previously invoked tool.
  void ResetActiveTool();

  // Returns true while the active tool has passed pre-invoke validation and is
  // executing (between `Invoke()` entering `kInvoking` and transitioning to
  // `kPostInvoke` or `kReady`).
  bool IsInvoking() const { return state_ == State::kInvoking; }

  // Returns true if a previous deferred `Invoke()` left an unsettled
  // observation delayer. Only meaningful between tool invocations.
  bool HasPendingObservation() const;
  // Returns true if a pending observation carries a page-stabilization wait
  // that an earlier deferred `Invoke()` skipped.
  bool HasPendingStabilization() const;
  // Returns true if the current tool ended its bundle and recorded a
  // Bundle.BoundaryReason when it finished.
  bool DidRecordBundleBoundaryReason() const;

  // Runs the pending deferred observation wait and invokes `callback` once
  // complete. Requires `HasPendingObservation()` and no settle already in
  // flight.
  void SettlePendingObservation(base::OnceClosure callback);

  // Resets, or returns and resets, the number of page-stabilization waits
  // skipped by deferring the observation of a tool into the next one.
  void ResetSkippedWaitsCount();
  size_t TakeSkippedWaitsCount();

  // Total time spent waiting for page stability (every
  // `SettlePendingObservation()` wait, including a bundle's single shared wait)
  // since the last reset. A wait still in progress is not included.
  void ResetTotalStabilizationWait();
  base::TimeDelta TakeTotalStabilizationWait();

  static std::string StateToString(State state);

 private:
  void SetState(State state);

  // Called when the tool itself finishes its invocation.
  void DidFinishToolInvoke(ToolResult tool_result);

  // Clears the current tool invocation and returns the given result to the
  // initiator. Must only be called when a tool invocation is in-progress.
  void CompleteToolRequest(ToolResult tool_result);

  void PostValidate(mojom::ActionResultPtr result);
  void PostUpdateTask(mojom::ActionResultPtr result);
  void PostInvokeTool(ToolResult tool_result);
  void StartStabilizationWaitTimer();
  void StopStabilizationWaitTimer();
  void OnPendingObservationSettled(
      ActorSurfaceHandle actor_surface,
      base::OnceClosure callback,
      ObservationDelayController::Result observation_result);

  // Validates the target surface of `tool`. Returns OK if the tool has no
  // target, kTabWentAway if the surface is gone, and kActionTargetCrossProfile
  // if it belongs to another profile.
  mojom::ActionResultPtr ValidateTarget(const Tool& tool) const;

  AggregatedJournal& journal() { return tool_delegate_->GetJournal(); }

  State state_ = State::kInit;

  // This state is non-null whenever a tool invocation is in progress.
  struct ActiveState {
    ActiveState(
        std::unique_ptr<Tool> tool,
        ValidateCallback validate_callback,
        std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry);
    ~ActiveState();
    ActiveState(const ActiveState&) = delete;
    ActiveState& operator=(const ActiveState&) = delete;

    // Guaranteed to be non-null while `active_state_` is set.
    std::unique_ptr<Tool> tool;

    // Completion callback for `CreateToolAndValidate`.
    ValidateCallback validate_callback;

    // Completion callback for `Invoke`.
    ToolResultCallback invoke_callback;
    std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry;
  };
  std::optional<ActiveState> active_state_;

  ObservationDelayController::PageStabilityConfig
      observation_page_stability_config_;

  // Whether the active request asked to skip waiting for the page to settle
  // after invocation. See `ToolRequest::ShouldSkipObservationDelay()`.
  bool skip_observation_delay_ = false;

  std::optional<DeferredObservation> deferred_observation_;

  // An observation delayer armed before a tool acted, along with what is needed
  // to wait on it once that tool, or the bundle it belongs to, finishes.
  struct PendingObservation {
    PendingObservation(std::unique_ptr<ObservationDelayController> delayer,
                       ActorSurfaceHandle actor_surface,
                       bool requires_page_stabilization,
                       base::TimeDelta start_delay);
    ~PendingObservation();
    PendingObservation(PendingObservation&&) noexcept;
    PendingObservation& operator=(PendingObservation&&) noexcept;

    std::unique_ptr<ObservationDelayController> delayer;
    // The target surface of the last tool that used `delayer`.
    ActorSurfaceHandle actor_surface;
    // Whether any tool that used `delayer` requires waiting for the page to
    // settle.
    bool requires_page_stabilization = false;
    // The max start delay across the tools that used `delayer`.
    base::TimeDelta start_delay;
  };
  // While a tool invocation is in progress, this delays invocation of the
  // completion callback until the page is ready for observation. It is either
  // created for the tool or carried over from the previous tool in the bundle.
  // Between tools, it is the observation the last invoked tool deferred.
  std::optional<PendingObservation> pending_observation_;
  // The delayer currently being waited on by `SettlePendingObservation()`.
  std::unique_ptr<ObservationDelayController> settling_delayer_;
  size_t skipped_waits_count_ = 0;
  // See `DidRecordBundleBoundaryReason()`. Reset when the next tool is created.
  bool recorded_bundle_boundary_reason_ = false;

  // Start of the stabilization wait in progress (null if none), and the total
  // of finished waits since the last reset. A wait restarted after a
  // navigation keeps its original start time.
  base::TimeTicks stabilization_wait_start_time_;
  base::TimeDelta total_stabilization_wait_;

  // ActorTask indirectly owns `this`.
  raw_ptr<ActorTask> task_;

  raw_ref<ToolDelegate> tool_delegate_;

  base::WeakPtrFactory<ToolController> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_TOOL_CONTROLLER_H_
