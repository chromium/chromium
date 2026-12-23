// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"

#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "base/types/expected.h"
#include "base/types/optional_util.h"
#include "base/uuid.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"

namespace actor {
namespace {

proto::ResolveYieldResponse MakeResolveErrorResponse(
    proto::ResolveYieldResponse::Status status) {
  proto::ResolveYieldResponse response;
  response.set_status(status);
  return response;
}

proto::PerformActionsResponse MakeDroppedActResponse() {
  proto::PerformActionsResponse response;
  response.set_status(proto::PerformActionsResponse::STATUS_TASK_CANCELLED);
  response.set_action_status_code(
      static_cast<int32_t>(mojom::ActionResultCode::kActionsCancelled));
  return response;
}

// Unified completion responder for a single transport turn (either the initial
// `PerformActionsRequest` or an accepted `ResolveYieldRequest`). Yielding pops
// the responder and replies immediately with `STATUS_YIELDED_TO_USER` or
// `STATUS_YIELDED_TO_AGENT`; resolving installs a new responder and updated
// `ObservationConfig` for the resumed batch. Receiving
// `base::unexpected(status)` delivers a `ResolveYieldResponse` with that error
// status (valid only for resolve turns).
using TurnResponder = base::OnceCallback<void(
    base::expected<proto::PerformActionsResponse,
                   proto::ResolveYieldResponse::Status>)>;

TurnResponder WrapActCallback(ActuationYieldCoordinator::ActCallback callback) {
  return base::BindOnce(
      [](ActuationYieldCoordinator::ActCallback cb,
         base::expected<proto::PerformActionsResponse,
                        proto::ResolveYieldResponse::Status> response) {
        CHECK(response.has_value());
        std::move(cb).Run(std::move(*response));
      },
      std::move(callback));
}

TurnResponder WrapResolveCallback(
    ActuationYieldCoordinator::ResolveYieldCallback callback) {
  return base::BindOnce(
      [](ActuationYieldCoordinator::ResolveYieldCallback cb,
         base::expected<proto::PerformActionsResponse,
                        proto::ResolveYieldResponse::Status> response) {
        if (!response.has_value()) {
          std::move(cb).Run(MakeResolveErrorResponse(response.error()));
          return;
        }
        proto::ResolveYieldResponse resolve_response;
        resolve_response.set_status(proto::ResolveYieldResponse::STATUS_OK);
        *resolve_response.mutable_perform_actions() = std::move(*response);
        std::move(cb).Run(std::move(resolve_response));
      },
      std::move(callback));
}

}  // namespace

struct ActuationYieldCoordinator::PendingYield {
  PendingYield() = default;
  ~PendingYield() = default;

  bool is_user_yield = true;
  std::string yield_id;
  base::Time expire_time;
  base::WallClockTimer expiry_timer;
  std::unique_ptr<PendingYieldHandler> handler;
};

// Tracks an in-flight `PerformActions` batch for a single `TaskId`.
//
// Invariants:
// - `responder` is non-null while waiting to finish an `Act()` or an accepted
//   `ResolveYield()` (`pending_yield == nullptr`).
// - `responder` is null while paused waiting for `ResolveYield()`
//   (`pending_yield != nullptr`) or while draining silently after yield
//   expiration or `InvalidatePendingYield()` (`pending_yield == nullptr`).
struct ActuationYieldCoordinator::InFlightAct {
  InFlightAct() = default;
  ~InFlightAct() = default;

  uint64_t generation = 0;
  std::optional<proto::ObservationConfig> observation_config;
  TurnResponder responder;
  std::unique_ptr<PendingYield> pending_yield;
};

ActuationYieldCoordinator::PendingYieldHandler::~PendingYieldHandler() =
    default;

ActuationYieldCoordinator::ObservationPolicy::ObservationPolicy() = default;
ActuationYieldCoordinator::ObservationPolicy::ObservationPolicy(
    const ObservationPolicy&) = default;
ActuationYieldCoordinator::ObservationPolicy&
ActuationYieldCoordinator::ObservationPolicy::operator=(
    const ObservationPolicy&) = default;
ActuationYieldCoordinator::ObservationPolicy::ObservationPolicy(
    ObservationPolicy&&) noexcept = default;
ActuationYieldCoordinator::ObservationPolicy&
ActuationYieldCoordinator::ObservationPolicy::operator=(
    ObservationPolicy&&) noexcept = default;
ActuationYieldCoordinator::ObservationPolicy::~ObservationPolicy() = default;

ActuationYieldCoordinator::StartedAct::StartedAct(
    TaskId task_id,
    uint64_t generation,
    base::ScopedClosureRunner cleanup)
    : task_id_(task_id),
      generation_(generation),
      cleanup_(std::move(cleanup)) {}

ActuationYieldCoordinator::StartedAct::StartedAct(StartedAct&& other) noexcept
    : task_id_(std::exchange(other.task_id_, TaskId())),
      generation_(std::exchange(other.generation_, 0)),
      cleanup_(std::move(other.cleanup_)) {}

ActuationYieldCoordinator::StartedAct::~StartedAct() = default;

ActuationYieldCoordinator::ActuationYieldCoordinator(
    YieldEventCallback on_user_yield_began,
    YieldEventCallback on_user_yield_resolved,
    YieldEventCallback on_user_yield_cancelled)
    : on_user_yield_began_(std::move(on_user_yield_began)),
      on_user_yield_resolved_(std::move(on_user_yield_resolved)),
      on_user_yield_cancelled_(std::move(on_user_yield_cancelled)) {
  CHECK(on_user_yield_began_);
  CHECK(on_user_yield_resolved_);
  CHECK(on_user_yield_cancelled_);
}
ActuationYieldCoordinator::~ActuationYieldCoordinator() = default;

base::expected<ActuationYieldCoordinator::StartedAct,
               ActuationYieldCoordinator::ActCallback>
ActuationYieldCoordinator::TryStartAct(
    TaskId task_id,
    const proto::ObservationConfig* observation_config,
    ActCallback callback) {
  if (in_flight_acts_.contains(task_id)) {
    return base::unexpected(std::move(callback));
  }

  const uint64_t generation = next_generation_++;
  auto in_flight = std::make_unique<InFlightAct>();
  in_flight->generation = generation;
  in_flight->responder = WrapActCallback(std::move(callback));
  if (observation_config) {
    in_flight->observation_config = *observation_config;
  }
  in_flight_acts_.emplace(task_id, std::move(in_flight));

  return StartedAct(task_id, generation,
                    base::ScopedClosureRunner(base::BindOnce(
                        &ActuationYieldCoordinator::OnStartedActDropped,
                        weak_ptr_factory_.GetWeakPtr(), task_id, generation)));
}

std::optional<uint64_t> ActuationYieldCoordinator::GetActiveActGeneration(
    TaskId task_id) const {
  auto it = in_flight_acts_.find(task_id);
  if (it == in_flight_acts_.end()) {
    return std::nullopt;
  }
  const InFlightAct& in_flight = *it->second;
  if (!in_flight.responder) {
    return std::nullopt;
  }
  return in_flight.generation;
}

bool ActuationYieldCoordinator::BeginYield(
    TaskId task_id,
    uint64_t generation,
    proto::UserYield user_yield,
    base::Time expire_time,
    std::unique_ptr<PendingYieldHandler> handler) {
  return BeginYieldInternal(
      task_id, generation, /*is_user_yield=*/true, expire_time,
      std::move(handler),
      [&user_yield](const std::string& yield_id, int64_t expire_sec) {
        user_yield.set_yield_id(yield_id);
        user_yield.set_expiration_timestamp_sec(expire_sec);
        proto::PerformActionsResponse yielded_response;
        yielded_response.set_status(
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
        *yielded_response.mutable_user_yield() = std::move(user_yield);
        return yielded_response;
      });
}

bool ActuationYieldCoordinator::BeginYield(
    TaskId task_id,
    uint64_t generation,
    proto::AgentYield agent_yield,
    base::Time expire_time,
    std::unique_ptr<PendingYieldHandler> handler) {
  return BeginYieldInternal(
      task_id, generation, /*is_user_yield=*/false, expire_time,
      std::move(handler),
      [&agent_yield](const std::string& yield_id, int64_t expire_sec) {
        agent_yield.set_yield_id(yield_id);
        agent_yield.set_expiration_timestamp_sec(expire_sec);
        proto::PerformActionsResponse yielded_response;
        yielded_response.set_status(
            proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT);
        *yielded_response.mutable_agent_yield() = std::move(agent_yield);
        return yielded_response;
      });
}

bool ActuationYieldCoordinator::BeginYieldInternal(
    TaskId task_id,
    uint64_t generation,
    bool is_user_yield,
    base::Time expire_time,
    std::unique_ptr<PendingYieldHandler> handler,
    base::FunctionRef<proto::PerformActionsResponse(const std::string&,
                                                    int64_t)>
        build_yielded_response) {
  CHECK(handler);

  auto it = in_flight_acts_.find(task_id);
  if (it == in_flight_acts_.end() || it->second->generation != generation ||
      it->second->pending_yield || !it->second->responder) {
    return false;
  }

  const base::Time now = base::Time::Now();
  if (expire_time <= now) {
    return false;
  }
  static constexpr base::TimeDelta kMaxYieldDuration = base::Hours(24);
  const base::Time clamped_expire =
      std::min(expire_time, now + kMaxYieldDuration);
  const int64_t expire_sec =
      (clamped_expire - base::Time::UnixEpoch()).InSeconds();
  const base::Time truncated_expire =
      base::Time::FromSecondsSinceUnixEpoch(expire_sec);
  if (truncated_expire <= now) {
    return false;
  }

  const std::string yield_id =
      base::Uuid::GenerateRandomV4().AsLowercaseString();

  auto pending = std::make_unique<PendingYield>();
  pending->is_user_yield = is_user_yield;
  pending->yield_id = yield_id;
  pending->expire_time = truncated_expire;
  pending->handler = std::move(handler);
  pending->expiry_timer.Start(
      FROM_HERE, truncated_expire,
      base::BindOnce(&ActuationYieldCoordinator::OnPendingYieldExpired,
                     weak_ptr_factory_.GetWeakPtr(), task_id, generation,
                     yield_id));

  InFlightAct* in_flight = it->second.get();
  in_flight->pending_yield = std::move(pending);
  TurnResponder responder = std::move(in_flight->responder);

  if (is_user_yield) {
    base::WeakPtr<ActuationYieldCoordinator> weak_self =
        weak_ptr_factory_.GetWeakPtr();
    on_user_yield_began_.Run(task_id);
    if (!weak_self) {
      return true;
    }
  }

  std::move(responder).Run(build_yielded_response(yield_id, expire_sec));
  return true;
}

void ActuationYieldCoordinator::ResolveYield(
    TaskId task_id,
    const proto::ResolveYieldRequest& request,
    ResolveYieldCallback callback) {
  auto it = in_flight_acts_.find(task_id);
  if (it == in_flight_acts_.end() || !it->second->pending_yield ||
      it->second->pending_yield->yield_id != request.yield_id()) {
    std::move(callback).Run(MakeResolveErrorResponse(
        proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED));
    return;
  }

  InFlightAct* in_flight = it->second.get();
  std::unique_ptr<PendingYield> pending = std::move(in_flight->pending_yield);
  base::WeakPtr<ActuationYieldCoordinator> weak_self =
      weak_ptr_factory_.GetWeakPtr();

  if (base::Time::Now() >= pending->expire_time) {
    in_flight->observation_config.reset();
    if (pending->is_user_yield) {
      on_user_yield_cancelled_.Run(task_id);
      if (!weak_self) {
        return;
      }
    }
    pending->handler->Cancel();
    pending.reset();
    if (weak_self) {
      std::move(callback).Run(MakeResolveErrorResponse(
          proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED));
    }
    return;
  }

  // Install the wrapped responder before invoking `Resolve()` so synchronous
  // completion or a nested yield is handled safely.
  in_flight->responder = WrapResolveCallback(std::move(callback));

  std::optional<proto::ObservationConfig> previous_observation_config =
      std::move(in_flight->observation_config);
  if (request.has_observation_config()) {
    in_flight->observation_config = request.observation_config();
  } else {
    in_flight->observation_config.reset();
  }

  const uint64_t generation = in_flight->generation;
  base::OnceClosure resume = pending->handler->Resolve(request);
  if (!weak_self) {
    return;
  }
  if (resume) {
    if (pending->is_user_yield) {
      on_user_yield_resolved_.Run(task_id);
      if (!weak_self) {
        return;
      }
    }
    pending.reset();
    std::move(resume).Run();
    return;
  }
  auto active_it = in_flight_acts_.find(task_id);
  if (active_it != in_flight_acts_.end() &&
      active_it->second->generation == generation &&
      active_it->second->responder) {
    InFlightAct* active = active_it->second.get();
    active->pending_yield = std::move(pending);
    active->observation_config = std::move(previous_observation_config);
    TurnResponder responder = std::move(active->responder);
    std::move(responder).Run(
        base::unexpected(proto::ResolveYieldResponse::STATUS_INVALID_ANSWER));
  }
}

void ActuationYieldCoordinator::InvalidatePendingYield(TaskId task_id) {
  auto it = in_flight_acts_.find(task_id);
  if (it == in_flight_acts_.end() || !it->second->pending_yield) {
    return;
  }
  InFlightAct* in_flight = it->second.get();
  std::unique_ptr<PendingYield> pending = std::move(in_flight->pending_yield);
  in_flight->observation_config.reset();
  if (pending->is_user_yield) {
    base::WeakPtr<ActuationYieldCoordinator> weak_self =
        weak_ptr_factory_.GetWeakPtr();
    on_user_yield_cancelled_.Run(task_id);
    if (!weak_self) {
      return;
    }
  }
  // Destroy `pending` only after mutating `in_flight`, since
  // `~PendingYieldHandler()` may synchronously complete or drop the
  // `StartedAct` and erase `in_flight` from `in_flight_acts_`.
}

ActuationYieldCoordinator::ObservationPolicy
ActuationYieldCoordinator::GetObservationPolicyForAct(
    TaskId task_id,
    uint64_t generation) const {
  ObservationPolicy policy;
  auto it = in_flight_acts_.find(task_id);
  if (it == in_flight_acts_.end() || it->second->generation != generation ||
      !it->second->responder) {
    return policy;
  }
  policy.skip_observations = false;
  policy.config = it->second->observation_config;
  return policy;
}

void ActuationYieldCoordinator::CompleteAct(
    StartedAct started_act,
    BuildResponseCallback build_response) {
  const TaskId task_id = started_act.task_id_;
  const uint64_t generation = std::exchange(started_act.generation_, 0);
  started_act.cleanup_.ReplaceClosure(base::DoNothing());
  CHECK_NE(generation, 0u);

  auto it = in_flight_acts_.find(task_id);
  if (it == in_flight_acts_.end() || it->second->generation != generation) {
    return;
  }

  std::unique_ptr<InFlightAct> in_flight = std::move(it->second);
  in_flight_acts_.erase(it);
  std::unique_ptr<PendingYield> pending = std::move(in_flight->pending_yield);

  if (pending) {
    base::WeakPtr<ActuationYieldCoordinator> weak_self =
        weak_ptr_factory_.GetWeakPtr();
    if (pending->is_user_yield) {
      on_user_yield_cancelled_.Run(task_id);
      if (!weak_self) {
        return;
      }
    }
    pending.reset();
    if (!weak_self) {
      return;
    }
  }

  if (!in_flight->responder) {
    return;
  }

  std::move(in_flight->responder)
      .Run(build_response(base::OptionalToPtr(in_flight->observation_config)));
}

void ActuationYieldCoordinator::OnPendingYieldExpired(
    TaskId task_id,
    uint64_t generation,
    const std::string& yield_id) {
  auto it = in_flight_acts_.find(task_id);
  if (it == in_flight_acts_.end() || it->second->generation != generation ||
      !it->second->pending_yield ||
      it->second->pending_yield->yield_id != yield_id) {
    return;
  }

  InFlightAct* in_flight = it->second.get();
  std::unique_ptr<PendingYield> pending = std::move(in_flight->pending_yield);
  in_flight->observation_config.reset();
  if (pending->is_user_yield) {
    base::WeakPtr<ActuationYieldCoordinator> weak_self =
        weak_ptr_factory_.GetWeakPtr();
    on_user_yield_cancelled_.Run(task_id);
    if (!weak_self) {
      return;
    }
  }
  pending->handler->Cancel();
}

void ActuationYieldCoordinator::OnStartedActDropped(TaskId task_id,
                                                    uint64_t generation) {
  auto it = in_flight_acts_.find(task_id);
  if (it == in_flight_acts_.end() || it->second->generation != generation) {
    return;
  }

  std::unique_ptr<InFlightAct> in_flight = std::move(it->second);
  in_flight_acts_.erase(it);
  std::unique_ptr<PendingYield> pending = std::move(in_flight->pending_yield);

  if (pending) {
    base::WeakPtr<ActuationYieldCoordinator> weak_self =
        weak_ptr_factory_.GetWeakPtr();
    if (pending->is_user_yield) {
      on_user_yield_cancelled_.Run(task_id);
      if (!weak_self) {
        return;
      }
    }
    pending.reset();
    if (!weak_self) {
      return;
    }
  }

  if (in_flight->responder) {
    std::move(in_flight->responder).Run(MakeDroppedActResponse());
  }
}

}  // namespace actor
