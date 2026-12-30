// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TOOL_CONTROLLER_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TOOL_CONTROLLER_H_

#include <memory>
#include <optional>
#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_surface_handle.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/common/actor.mojom-forward.h"
#include "components/actor/core/aggregated_journal.h"

namespace actor {

class ActorTask;
class AggregatedJournal;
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
  // `deferred_observation_config` is set, page-stability waiting is deferred so
  // the next tool in the bundle can reuse the observation delayer instead of
  // waiting immediately; the caller must either invoke another tool or call
  // `SettlePendingObservation()` (or `Cancel()`) before finishing.
  void Invoke(ToolResultCallback result_callback,
              std::optional<ObservationDelayController::PageStabilityConfig>
                  deferred_observation_config = std::nullopt);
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
  // observation delayer.
  bool HasPendingObservation() const;
  // Returns true if a pending observation carries a page-stabilization wait
  // that an earlier deferred `Invoke()` skipped.
  bool HasPendingStabilization() const;

  // Returns true if the pending observation must be settled before executing
  // `request` (e.g. a main-frame navigation started, or `request` targets a
  // different surface/document). Requires `HasPendingObservation()`.
  bool ShouldSettlePendingObservationBefore(const ToolRequest& request) const;

  // Runs the pending deferred observation wait and invokes `callback` once
  // complete. Requires `HasPendingObservation()` and no settle already in
  // flight.
  void SettlePendingObservation(base::OnceClosure callback);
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
  void WaitForObservation(ToolResult tool_result);
  void RestartObservationDelayer(
      std::unique_ptr<ObservationDelayController>& delayer,
      ActorSurface& actor_surface,
      const GURL& journal_url,
      std::string_view journal_event,
      ObservationDelayController::ReadyCallback callback);
  void ObservationDelayComplete(
      ToolResult tool_result,
      ObservationDelayController::Result observation_result);
  std::unique_ptr<ObservationDelayController> TakePendingObservationDelayer(
      const Tool& tool);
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

  // Set while a tool invocation is in progress, delays invocation of the
  // completion_callback until the page is ready for observation.
  std::unique_ptr<ObservationDelayController> observation_delayer_;

  std::optional<ObservationDelayController::PageStabilityConfig>
      deferred_observation_config_;
  bool is_observation_delayer_shared_ = false;
  bool carried_requires_page_stabilization_ = false;

  struct PendingObservation {
    PendingObservation(std::unique_ptr<ObservationDelayController> delayer,
                       ActorSurfaceHandle actor_surface,
                       bool requires_page_stabilization,
                       base::TimeDelta start_delay);
    ~PendingObservation();
    PendingObservation(PendingObservation&&) noexcept;
    PendingObservation& operator=(PendingObservation&&) noexcept;

    std::unique_ptr<ObservationDelayController> delayer;
    ActorSurfaceHandle actor_surface;
    bool requires_page_stabilization = false;
    base::TimeDelta start_delay;
  };
  std::optional<PendingObservation> pending_observation_;
  std::unique_ptr<ObservationDelayController> settling_delayer_;

  // ActorTask indirectly owns `this`.
  raw_ptr<ActorTask> task_;

  raw_ref<ToolDelegate> tool_delegate_;

  base::WeakPtrFactory<ToolController> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_TOOL_CONTROLLER_H_
