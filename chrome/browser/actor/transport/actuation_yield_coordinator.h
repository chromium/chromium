// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_ACTUATION_YIELD_COORDINATOR_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_ACTUATION_YIELD_COORDINATOR_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/actor/core/task_id.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace actor {

// Coordinates in-flight `PerformActions` turns and paused user or agent yields
// per `TaskId`, tracking active observation configurations and routing yield
// resolutions back to the paused action.
class ActuationYieldCoordinator {
 public:
  using ActCallback = base::OnceCallback<void(proto::PerformActionsResponse)>;
  using ResolveYieldCallback =
      base::OnceCallback<void(proto::ResolveYieldResponse)>;
  using BuildResponseCallback = base::FunctionRef<proto::PerformActionsResponse(
      const proto::ObservationConfig*)>;
  using YieldEventCallback = base::RepeatingCallback<void(TaskId)>;

  // Handles resolution or cancellation of a single paused yield.
  //
  // A handler may be destroyed without either `Resolve()` or `Cancel()` being
  // called (for example, on `InvalidatePendingYield()`, coordinator
  // destruction, or if the underlying action batch completes while yielded).
  // Implementations must release any owned resources in their destructor.
  class PendingYieldHandler {
   public:
    virtual ~PendingYieldHandler();

    // Validates `request` for the paused action. Returns a non-null
    // continuation closure if `request` was accepted (including an explicit
    // user or agent denial that unwinds under `STATUS_OK`); the coordinator
    // notifies `on_user_yield_resolved` (for user yields only) and destroys
    // this handler before invoking the continuation, so the returned closure
    // must not bind `this` or handler-owned state. Returns a null
    // `base::OnceClosure` if `request` was rejected (for example, mismatched
    // resolution type or unknown choice ID), leaving the pending yield active
    // so the caller may retry until expiration.
    virtual base::OnceClosure Resolve(
        const proto::ResolveYieldRequest& request) = 0;

    // Cancels the paused action so the underlying action batch unwinds cleanly
    // on yield expiration. The coordinator destroys the handler immediately
    // after `Cancel()` returns. Implementations must cause the underlying
    // action batch to complete (calling `CompleteAct()`) or drop its
    // `StartedAct` so the in-flight entry is released for future
    // `TryStartAct()` calls.
    virtual void Cancel() = 0;
  };

  // Active observation policy for an in-flight action batch.
  struct ObservationPolicy {
    ObservationPolicy();
    ObservationPolicy(const ObservationPolicy&);
    ObservationPolicy& operator=(const ObservationPolicy&);
    ObservationPolicy(ObservationPolicy&&) noexcept;
    ObservationPolicy& operator=(ObservationPolicy&&) noexcept;
    ~ObservationPolicy();

    // True when all observations should be skipped (for example, when the
    // batch is inactive, draining, or has no live responder waiting for
    // observations).
    bool skip_observations = true;
    // Active observation configuration when `skip_observations` is false.
    // `std::nullopt` selects default full observations.
    std::optional<proto::ObservationConfig> config;
  };

  // Move-only token returned by `TryStartAct()`. Callers must move this token
  // into `CompleteAct()` when the action batch finishes; destroying an
  // uncompleted token cleans up the in-flight entry and fails any live
  // responder.
  class StartedAct {
   public:
    StartedAct(StartedAct&&) noexcept;
    StartedAct& operator=(StartedAct&&) = delete;
    ~StartedAct();

    uint64_t generation() const { return generation_; }

   private:
    friend class ActuationYieldCoordinator;

    StartedAct(TaskId task_id,
               uint64_t generation,
               base::ScopedClosureRunner cleanup);

    TaskId task_id_;
    // Non-zero for active tokens; 0 indicates a moved-from or completed token.
    uint64_t generation_ = 0;
    base::ScopedClosureRunner cleanup_;
  };

  // `on_user_yield_began` runs when an act yields to the user (`UserYield`).
  // `on_user_yield_resolved` runs when the user's answer resolves a user yield,
  // before the paused action resumes. `on_user_yield_cancelled` runs when a
  // pending user yield expires or is invalidated without a user answer. None of
  // these callbacks fire for agent yields (`AgentYield`).
  explicit ActuationYieldCoordinator(
      YieldEventCallback on_user_yield_began = base::DoNothing(),
      YieldEventCallback on_user_yield_resolved = base::DoNothing(),
      YieldEventCallback on_user_yield_cancelled = base::DoNothing());
  ActuationYieldCoordinator(const ActuationYieldCoordinator&) = delete;
  ActuationYieldCoordinator& operator=(const ActuationYieldCoordinator&) =
      delete;
  // Silently drops any pending yields and live responders without invoking
  // callbacks so teardown cannot re-enter a partially destroyed owner.
  ~ActuationYieldCoordinator();

  // Begins tracking an action batch for `task_id`. If an act is already in
  // flight for `task_id`, returns `base::unexpected(std::move(callback))` so
  // the caller can reject the overlap. `observation_config` may be null for
  // default full observations.
  base::expected<StartedAct, ActCallback> TryStartAct(
      TaskId task_id,
      const proto::ObservationConfig* observation_config,
      ActCallback callback);

  // Returns the active generation for `task_id` if a batch is running with a
  // live responder and no pending yield.
  std::optional<uint64_t> GetActiveActGeneration(TaskId task_id) const;

  // Transitions `(task_id, generation)` into a pending user yield, populating
  // `user_yield.yield_id` and `user_yield.expiration_timestamp_sec` (truncated
  // to whole seconds and capped at 24 hours) and completing the active turn
  // with `STATUS_YIELDED_TO_USER`. `handler` must be non-null. Returns false
  // without invoking `handler` if no matching active turn exists or
  // `expire_time` is invalid or already expired.
  bool BeginYield(TaskId task_id,
                  uint64_t generation,
                  proto::UserYield user_yield,
                  base::Time expire_time,
                  std::unique_ptr<PendingYieldHandler> handler);

  // Transitions `(task_id, generation)` into a pending agent yield, populating
  // `agent_yield.yield_id` and `agent_yield.expiration_timestamp_sec`
  // (truncated to whole seconds and capped at 24 hours) and completing the
  // active turn with `STATUS_YIELDED_TO_AGENT`. Does not invoke
  // `on_user_yield_began`, `on_user_yield_resolved`, or
  // `on_user_yield_cancelled`. `handler` must be non-null. Returns false
  // without invoking `handler` if no matching active turn exists or
  // `expire_time` is invalid or already expired.
  bool BeginYield(TaskId task_id,
                  uint64_t generation,
                  proto::AgentYield agent_yield,
                  base::Time expire_time,
                  std::unique_ptr<PendingYieldHandler> handler);

  // Resolves a pending yield for `task_id`. Replies immediately with
  // `STATUS_YIELD_NOT_FOUND_OR_EXPIRED` when no yield matches
  // `request.yield_id()`, or with `STATUS_INVALID_ANSWER` when
  // `handler->Resolve()` rejects `request` (preserving the pending yield and
  // its expiry timer for retry until expiration). If a matching yield has
  // already passed its expiration time, cancels `handler` (entering
  // observation-skipped draining) and replies immediately with
  // `STATUS_YIELD_NOT_FOUND_OR_EXPIRED`; `TryStartAct()` for `task_id`
  // continues to be rejected as overlapping until the draining batch completes
  // or drops its `StartedAct`.
  void ResolveYield(TaskId task_id,
                    const proto::ResolveYieldRequest& request,
                    ResolveYieldCallback callback);

  // Drops any pending yield for `task_id` without touching a live responder or
  // calling `PendingYieldHandler::Cancel()`. The caller must have already
  // cancelled the underlying tool (for example, when the task is stopped or
  // paused).
  void InvalidatePendingYield(TaskId task_id);

  // Returns the current observation policy for `(task_id, generation)` by
  // value.
  ObservationPolicy GetObservationPolicyForAct(TaskId task_id,
                                               uint64_t generation) const;

  // Completes `started_act` (which must be a live, non-moved-from token) and
  // erases its entry. If a responder is waiting, invokes `build_response` with
  // the active `ObservationConfig` (`nullptr` for default full observations)
  // and delivers the result. Otherwise (paused or draining), erases the entry
  // without invoking `build_response`.
  //
  // `build_response` is a `base::FunctionRef`, so it and the responder run
  // synchronously, before `CompleteAct()` returns. Callers can capture stack
  // state in `build_response`. The responder can destroy the caller, so
  // callers must not touch their members after this call unless they hold a
  // `base::WeakPtr`.
  void CompleteAct(StartedAct started_act,
                   BuildResponseCallback build_response);

 private:
  struct PendingYield;
  struct InFlightAct;

  bool BeginYieldInternal(
      TaskId task_id,
      uint64_t generation,
      bool is_user_yield,
      base::Time expire_time,
      std::unique_ptr<PendingYieldHandler> handler,
      base::FunctionRef<proto::PerformActionsResponse(const std::string&,
                                                      int64_t)>
          build_yielded_response);
  void OnPendingYieldExpired(TaskId task_id,
                             uint64_t generation,
                             const std::string& yield_id);
  void OnStartedActDropped(TaskId task_id, uint64_t generation);

  // Monotonically increasing generation counter; starts at 1 so 0 is reserved
  // as the invalid/moved-from/completed sentinel in `StartedAct::generation_`.
  uint64_t next_generation_ = 1;
  YieldEventCallback on_user_yield_began_;
  YieldEventCallback on_user_yield_resolved_;
  YieldEventCallback on_user_yield_cancelled_;
  absl::flat_hash_map<TaskId, std::unique_ptr<InFlightAct>> in_flight_acts_;
  base::WeakPtrFactory<ActuationYieldCoordinator> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_ACTUATION_YIELD_COORDINATOR_H_
