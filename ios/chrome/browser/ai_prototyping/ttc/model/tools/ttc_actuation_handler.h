// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AI_PROTOTYPING_TTC_MODEL_TOOLS_TTC_ACTUATION_HANDLER_H_
#define IOS_CHROME_BROWSER_AI_PROTOTYPING_TTC_MODEL_TOOLS_TTC_ACTUATION_HANDLER_H_

#import <Foundation/Foundation.h>

#import <memory>
#import <string>
#import <string_view>
#import <vector>

#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/sequence_checker.h"
#import "components/ttc/app/public/tool_types.h"
#import "ios/chrome/browser/ai_prototyping/ttc/model/ttc_journal.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"

class Browser;
class GURL;
@class TtcTaskInterventionHandler;

namespace actor {
class ActorService;
}  // namespace actor

namespace optimization_guide::proto {
class Action;
}  // namespace optimization_guide::proto

namespace web {
class WebState;
}  // namespace web

struct TtcActuationRequest;

// The handler for TTC actuations, bridging incoming actuation requests to the
// Chromium Actor Service orchestration layer.
class TtcActuationHandler {
 public:
  using ActuationCallback = ttc::ToolResponseCallback;

  // Constructs an actuation handler backed by `actor_service`.
  explicit TtcActuationHandler(actor::ActorService* actor_service);
  TtcActuationHandler(const TtcActuationHandler&) = delete;
  TtcActuationHandler& operator=(const TtcActuationHandler&) = delete;
  ~TtcActuationHandler();

  // Optional session journal for structured event logging.
  TTCJournal* journal() const;
  void set_journal(TTCJournal* journal);

  // Registers the `callback` invoked when a `close_session` tool request is
  // processed.
  void SetCloseSessionCallback(base::RepeatingClosure callback);

  // Disconnects active references, cancels any active task with `kShutdown`,
  // and fails any pending actuation callback with `kExecutorDestroyed`.
  void Disconnect();

  // Validates `tool_request` via `TtcToolValidator`, dispatches the resulting
  // actuation request on `target_web_state` or `browser` (`target_web_state`
  // may be null even when `browser` has tabs, e.g., while the Tab Grid obscures
  // them), and invokes `callback` (which must be non-null) with the execution
  // result. Fails with `kTabWentAway` if `target_web_state` is off-the-record,
  // is null for a tab-scoped tool, or is null for `open_url` (`new_tab: true`)
  // when the resolved `Browser` has no active tab; fails with `kWindowWentAway`
  // if a window-scoped tool lacks a regular `Browser`.
  void ProcessToolCall(const ttc::ToolRequest& tool_request,
                       web::WebState* target_web_state,
                       Browser* browser,
                       ActuationCallback callback);

  // Dispatches `request` for execution on `target_web_state` or `browser`,
  // lazily creating the session's Actor task if needed, and invokes `callback`
  // (which must be non-null) upon completion. Fails with `kTabWentAway` if
  // `target_web_state` is off-the-record or is null for an action that requires
  // a tab, or `kWindowWentAway` if a `CreateTabAction` has no valid regular
  // browser window ID. The underlying Actor task remains active to allow
  // subsequent actuation requests until explicitly stopped or disconnected.
  void DispatchActuationRequest(const TtcActuationRequest& request,
                                web::WebState* target_web_state,
                                Browser* browser,
                                ActuationCallback callback);

  // Stops the active Actor task (if any) with the specified `reason`. If an
  // actuation request is currently in progress, its callback is invoked with
  // `kTaskWentAway`.
  void StopTask(actor::ActorTaskStoppedReason reason =
                    actor::ActorTaskStoppedReason::kTaskComplete);

  // Returns the ID of the active Actor task owned by this handler, if any.
  actor::ActorTaskId task_id_for_testing() const { return task_id_; }

 private:
  // Lazily creates `task_id_` in `actor_service_` and attaches
  // `intervention_delegate_` if no task is currently active.
  void EnsureTaskCreated();

  // Executes the `close_session` tool and invokes `callback`.
  void CloseSession(ActuationCallback callback);

  // Validates and executes an `open_url` tool call with `new_tab == true` by
  // requesting a new foreground `WebState` via
  // `ActorService::CreateActorWebState` and navigating it to `url`.
  void OpenUrlInNewTab(const ttc::ToolRequest& tool_request,
                       web::WebState* target_web_state,
                       Browser* browser,
                       ActuationCallback callback);

  // Handles completion of `ActorService::CreateActorWebState` initiated by
  // `OpenUrlInNewTab`, dispatching a `Navigate` action to `url` on success.
  void OnOpenUrlWebStateCreated(actor::ActorTaskId task_id,
                                const GURL& url,
                                actor::CreateActorWebStateResult result);

  // Dispatches `actions` and `task_update` to `actor_service_` for `task_id_`,
  // routing completion to `OnPerformActionsFinished`.
  void PerformActions(std::vector<optimization_guide::proto::Action> actions,
                      std::string task_update);

  // Handles completion of `ActorService::PerformActions`.
  void OnPerformActionsFinished(actor::ActorTaskId task_id,
                                actor::PerformActionsResult result);

  // Completes the active actuation callback and async journal entry with
  // `result_code` and `error_message`, resetting `task_id_` on `kTaskWentAway`.
  void CompleteActiveActuation(actor::mojom::ActionResultCode result_code,
                               std::string error_message = {});

  // Invoked when `task_id` is stopped in `ActorService`.
  void OnTaskStopped(actor::ActorTaskId task_id);

  // Logs an `ActuationDispatchRejected` error entry to `journal_` (using
  // `reason` if non-empty, or `base::ToString(code)` otherwise) and invokes
  // `callback` with `code` and `reason`.
  void FailWithError(ActuationCallback callback,
                     actor::mojom::ActionResultCode code,
                     std::string_view reason = {});

  // Begins an `ActuationExecute` async journal entry for `actions`, or returns
  // `nullptr` if `journal_` is null.
  std::unique_ptr<TTCJournal::PendingAsyncEntry> BeginActuationAsyncEntry(
      const std::vector<optimization_guide::proto::Action>& actions);

  SEQUENCE_CHECKER(sequence_checker_);

  // The `ActorService` instance used to create tasks and perform actions.
  raw_ptr<actor::ActorService> actor_service_ = nullptr;

  // Explicit opt-out policy checker for TTC actor tasks.
  actor::NullEnterprisePolicyChecker policy_checker_;

  // The `ActorTaskId` owned by this handler for the current session, or a null
  // `ActorTaskId` when no task is active.
  actor::ActorTaskId task_id_{};

  // Active actuation callback awaiting completion, if any.
  ActuationCallback active_callback_;

  // Active async journal entry for the in-flight actuation, if any.
  std::unique_ptr<TTCJournal::PendingAsyncEntry> active_async_entry_;

  // Manual task hook invoked when `close_session` is requested.
  base::RepeatingClosure close_session_callback_;

  // Intervention delegate used for Actor tasks created by this handler.
  TtcTaskInterventionHandler* intervention_delegate_ = nil;

  // Optional session journal for structured event logging.
  base::WeakPtr<TTCJournal> journal_;

  base::WeakPtrFactory<TtcActuationHandler> weak_ptr_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_AI_PROTOTYPING_TTC_MODEL_TOOLS_TTC_ACTUATION_HANDLER_H_
