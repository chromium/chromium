// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_OPERATION_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_OPERATION_H_

#import <memory>
#import <vector>

#import "base/functional/callback_forward.h"
#import "base/location.h"
#import "components/actor/public/mojom/actor_types.mojom-forward.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"

namespace web {
class WebState;
}  // namespace web

namespace actor {

class AggregatedJournal;
class TabObservationController;

// Holds the in-flight state, tab observation controller, and reply callback for
// a single pending `ActorTask::Act()` or `ActorTask::Interrupt()` request.
class ActorTaskOperation {
 public:
  // Creates an operation for an `ActorTask::Act()` request.
  static std::unique_ptr<ActorTaskOperation> ForAct(
      PerformActionsCallback callback);

  // Creates an operation for an `ActorTask::Interrupt()` request.
  static std::unique_ptr<ActorTaskOperation> ForInterrupt(
      InterventionResultCallback<InterruptTaskResult> callback);

  // Posts `callback` with a single `code` result, avoiding re-entrancy.
  static void PostActErrorReply(
      PerformActionsCallback callback,
      mojom::ActionResultCode code,
      const base::Location& location = base::Location::Current());

  // Posts `callback` with `result`, avoiding re-entrancy.
  static void PostInterruptReply(
      InterventionResultCallback<InterruptTaskResult> callback,
      InterventionResult<InterruptTaskResult> result,
      const base::Location& location = base::Location::Current());

  ActorTaskOperation(const ActorTaskOperation&) = delete;
  ActorTaskOperation& operator=(const ActorTaskOperation&) = delete;
  virtual ~ActorTaskOperation();

  // Cancels any in-flight tab observation without invoking its callback.
  void CancelObservation();

  // Returns whether a tab observation is currently in flight.
  bool IsObserving() const;

  // Returns whether the action results or interrupt reply are ready to send
  // once observation finishes.
  virtual bool HasReplyPayload() const = 0;

  // Clears any completed payload held while awaiting loads or observation.
  virtual void ClearPayload() = 0;

  // Sets the paused payload (`kTaskPaused` / `kPausedAndResumed`) for a reply
  // after pausing or resuming.
  virtual void SetPausedPayload() = 0;

  // Starts observing non-null `web_state` and invokes `on_complete` once
  // observations are stored on this operation. `journal` must outlive the
  // observation.
  virtual void StartObservation(ActorTaskId task_id,
                                AggregatedJournal& journal,
                                web::WebState* web_state,
                                base::OnceClosure on_complete) = 0;

  // Posts the operation's final reply with any stored observations. `Act()`
  // operations also log `PerformActionsFinished` to `journal`.
  virtual void Reply(ActorTaskId task_id, AggregatedJournal& journal) = 0;

  // Posts a `kTaskWentAway` reply. `Act()` operations also log
  // `PerformActionsFinished` to `journal`.
  virtual void ReplyTaskWentAway(ActorTaskId task_id,
                                 AggregatedJournal& journal) = 0;

  // Stores the completed engine results for an `Act()` operation.
  virtual void SetActResults(std::vector<ActionResult> results);

  // Overwrites the last deferred `Act()` result when an implicit navigation is
  // blocked before observation starts.
  virtual void OverrideLastActResult(mojom::ActionResultCode code);

  // Stores the user's answer for an `Interrupt()` operation.
  virtual void SetInterruptReply(InterruptReply reply);

  // Posts an intervention error reply for an `Interrupt()` operation.
  virtual void ReplyInterruptError(InterventionError error,
                                   const base::Location& location);

 protected:
  ActorTaskOperation();

  // Stores `controller` as the active observation controller.
  void SetObservationController(
      std::unique_ptr<TabObservationController> controller);

 private:
  // In-progress PageContext extractions for this operation.
  std::unique_ptr<TabObservationController> observation_controller_;
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_OPERATION_H_
