// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_task_operation.h"

#import <optional>
#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/notreached.h"
#import "base/task/sequenced_task_runner.h"
#import "base/types/expected.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/core/journal_details_builder.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "ios/chrome/browser/intelligence/actor/model/tab_observation_controller.h"
#import "url/gurl.h"

namespace actor {

namespace {

// Returns the code of the first failed action in `results`, or `kOk` if every
// action succeeded.
mojom::ActionResultCode GetFirstFailedActionResultCode(
    const std::vector<ActionResult>& results) {
  for (const ActionResult& result : results) {
    if (!result.tool_result.IsOk()) {
      return result.tool_result.code();
    }
  }
  return mojom::ActionResultCode::kOk;
}

// Logs `PerformActionsFinished` to match Desktop's
// `ActorKeyedServiceProtoWrapper`.
void LogPerformActionsFinished(AggregatedJournal& journal,
                               ActorTaskId task_id,
                               mojom::ActionResultCode result_code) {
  journal.Log(GURL(), task_id, "PerformActionsFinished",
              JournalDetailsBuilder().Add("result_code", result_code).Build());
}

// Posts `callback` with `result`, avoiding re-entrancy.
void PostActReply(PerformActionsCallback callback,
                  PerformActionsResult result,
                  const base::Location& location = base::Location::Current()) {
  CHECK(callback);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      location, base::BindOnce(std::move(callback), std::move(result)));
}

// Operation subclass backing an in-flight `ActorTask::Act()` request.
class ActOperation final : public ActorTaskOperation {
 public:
  explicit ActOperation(PerformActionsCallback callback)
      : callback_(std::move(callback)) {
    CHECK(callback_);
  }

  void ClearPayload() override {
    results_.reset();
    observations_.clear();
  }

  void SetPausedPayload() override {
    results_ = MakeActionResults(mojom::ActionResultCode::kTaskPaused);
  }

  void StartObservation(ActorTaskId task_id,
                        AggregatedJournal& journal,
                        web::WebState* web_state,
                        base::OnceClosure on_complete) override {
    CHECK(results_);
    CHECK(web_state);
    const mojom::ActionResultCode result_code =
        GetFirstFailedActionResultCode(*results_);
    // Safe: `observation_controller_` cancels its weak-bound callback when
    // destroyed with this operation.
    SetObservationController(TabObservationController::ObserveTabs(
        task_id, &journal, {web_state}, result_code,
        base::BindOnce(&ActOperation::OnObservationsCollected,
                       base::Unretained(this), std::move(on_complete))));
  }

  void Reply(ActorTaskId task_id, AggregatedJournal& journal) override {
    CHECK(results_);
    const mojom::ActionResultCode result_code =
        GetFirstFailedActionResultCode(*results_);
    LogPerformActionsFinished(journal, task_id, result_code);
    PerformActionsResult result;
    result.action_results = std::move(*results_);
    result.page_contexts = std::move(observations_);
    PostActReply(std::move(callback_), std::move(result));
  }

  void ReplyTaskWentAway(ActorTaskId task_id,
                         AggregatedJournal& journal) override {
    LogPerformActionsFinished(journal, task_id,
                              mojom::ActionResultCode::kTaskWentAway);
    PostActErrorReply(std::move(callback_),
                      mojom::ActionResultCode::kTaskWentAway);
  }

  void SetActResults(std::vector<ActionResult> results) override {
    results_ = std::move(results);
  }

  bool HasDeferredActResults() const override { return results_.has_value(); }

  void OverrideLastActResult(mojom::ActionResultCode code) override {
    // Once observation starts, the action results and batch journal span code
    // are finalized.
    if (!IsObserving() && results_ && !results_->empty()) {
      results_->back() = ActionResult(ToolExecutionResult(code));
    }
  }

 private:
  void OnObservationsCollected(
      base::OnceClosure on_complete,
      std::vector<std::unique_ptr<TabObservationResponse>> observations) {
    observations_ = std::move(observations);
    // Last statement: `on_complete` detaches and destroys this operation.
    std::move(on_complete).Run();
  }

  // Caller callback invoked once the operation finishes or stops.
  PerformActionsCallback callback_;
  // Engine or paused action results held until observation completes; cleared
  // on pause.
  std::optional<std::vector<ActionResult>> results_;
  // Collected post-action tab observations, populated before `Reply()`.
  std::vector<std::unique_ptr<TabObservationResponse>> observations_;
};

// Operation subclass backing an in-flight `ActorTask::Interrupt()` request.
class InterruptOperation final : public ActorTaskOperation {
 public:
  explicit InterruptOperation(
      InterventionResultCallback<InterruptTaskResult> callback)
      : callback_(std::move(callback)) {
    CHECK(callback_);
  }

  void ClearPayload() override {
    reply_.reset();
    observation_.reset();
  }

  void SetPausedPayload() override {
    reply_ = InterruptReply::PausedAndResumed();
  }

  void StartObservation(ActorTaskId task_id,
                        AggregatedJournal& journal,
                        web::WebState* web_state,
                        base::OnceClosure on_complete) override {
    CHECK(reply_);
    CHECK(web_state);
    // Safe: `observation_controller_` cancels its weak-bound callback when
    // destroyed with this operation.
    SetObservationController(TabObservationController::ObserveTab(
        task_id, &journal, web_state,
        base::BindOnce(&InterruptOperation::OnObservationCollected,
                       base::Unretained(this), std::move(on_complete))));
  }

  void Reply(ActorTaskId task_id, AggregatedJournal& journal) override {
    CHECK(reply_);
    PostInterruptReply(
        std::move(callback_),
        InterruptTaskResult(std::move(*reply_), std::move(observation_)));
  }

  void ReplyTaskWentAway(ActorTaskId task_id,
                         AggregatedJournal& journal) override {
    PostInterruptReply(std::move(callback_),
                       base::unexpected(InterventionError::kTaskWentAway));
  }

  void SetInterruptReply(InterruptReply reply) override {
    reply_ = std::move(reply);
  }

  void ReplyInterruptError(InterventionError error,
                           const base::Location& location) override {
    PostInterruptReply(std::move(callback_), base::unexpected(error), location);
  }

 private:
  void OnObservationCollected(
      base::OnceClosure on_complete,
      std::unique_ptr<TabObservationResponse> observation) {
    observation_ = std::move(observation);
    // Last statement: `on_complete` detaches and destroys this operation.
    std::move(on_complete).Run();
  }

  // Caller callback invoked once the interrupt resolves or stops.
  InterventionResultCallback<InterruptTaskResult> callback_;
  // User or paused interrupt reply held until observation completes; cleared
  // on pause.
  std::optional<InterruptReply> reply_;
  // Collected post-interrupt tab observation, populated before `Reply()`.
  std::unique_ptr<TabObservationResponse> observation_;
};

}  // namespace

// static
std::unique_ptr<ActorTaskOperation> ActorTaskOperation::ForAct(
    PerformActionsCallback callback) {
  return std::make_unique<ActOperation>(std::move(callback));
}

// static
std::unique_ptr<ActorTaskOperation> ActorTaskOperation::ForInterrupt(
    InterventionResultCallback<InterruptTaskResult> callback) {
  return std::make_unique<InterruptOperation>(std::move(callback));
}

// static
void ActorTaskOperation::PostActErrorReply(PerformActionsCallback callback,
                                           mojom::ActionResultCode code,
                                           const base::Location& location) {
  PostActReply(std::move(callback), MakePerformActionsResult(code), location);
}

// static
void ActorTaskOperation::PostInterruptReply(
    InterventionResultCallback<InterruptTaskResult> callback,
    InterventionResult<InterruptTaskResult> result,
    const base::Location& location) {
  CHECK(callback);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      location, base::BindOnce(std::move(callback), std::move(result)));
}

ActorTaskOperation::ActorTaskOperation() = default;

ActorTaskOperation::~ActorTaskOperation() = default;

void ActorTaskOperation::CancelObservation() {
  observation_controller_.reset();
}

bool ActorTaskOperation::IsObserving() const {
  return observation_controller_ != nullptr;
}

void ActorTaskOperation::SetActResults(std::vector<ActionResult> results) {
  NOTREACHED();
}

bool ActorTaskOperation::HasDeferredActResults() const {
  return false;
}

void ActorTaskOperation::OverrideLastActResult(mojom::ActionResultCode code) {
  // No-op.
}

void ActorTaskOperation::SetInterruptReply(InterruptReply reply) {
  NOTREACHED();
}

void ActorTaskOperation::ReplyInterruptError(InterventionError error,
                                             const base::Location& location) {
  NOTREACHED();
}

void ActorTaskOperation::SetObservationController(
    std::unique_ptr<TabObservationController> controller) {
  CHECK(!observation_controller_);
  observation_controller_ = std::move(controller);
}

}  // namespace actor
