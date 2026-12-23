// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_ACTOR_KEYED_SERVICE_ADAPTER_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_ACTOR_KEYED_SERVICE_ADAPTER_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/lru_cache.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service_proto_wrapper.h"
#include "chrome/browser/actor/actuation_flow_logger.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/transport/browser_actuator_actor_flow_delegate.h"
#include "chrome/browser/actor/transport/browser_actuator_actor_task_delegate.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/browser/actor/transport/yield_screenshot_capturer.h"
#include "components/actor/core/task_id.h"
#include "components/actor/transport/actuation_delegate.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

namespace actor {

class ActorKeyedService;
class ActorTask;
class EnterprisePolicyChecker;

// Adapts ActorKeyedService to the ActuationDelegate interface used by
// ActuationTransportHandler.
class ActorKeyedServiceAdapter : public ActuationDelegate {
 public:
  // `actor_service` and `enterprise_policy_checker` must be non-null and
  // outlive this adapter. `transport_session_id` identifies the transport
  // session this adapter serves; every task it starts is tagged with it. Must
  // not be empty. `flow_log_sink` receives flushed actuation flow batches; it
  // may be null to disable flow logging, and may be invoked during task
  // teardown and profile shutdown. Passing nullptr for
  // `tab_context_item_uploader` causes credential selection requests to fail
  // the task as unsupported instead of yielding and yield screenshot captures
  // to report `STATUS_DISABLED`.
  ActorKeyedServiceAdapter(
      ActorKeyedService* actor_service,
      const EnterprisePolicyChecker* enterprise_policy_checker,
      std::string transport_session_id,
      ActuationFlowLogger::FlowSink flow_log_sink = {},
      std::unique_ptr<TabContextItemUploader> tab_context_item_uploader =
          nullptr);
  ActorKeyedServiceAdapter(const ActorKeyedServiceAdapter&) = delete;
  ActorKeyedServiceAdapter& operator=(const ActorKeyedServiceAdapter&) = delete;
  ~ActorKeyedServiceAdapter() override;

  // ActuationDelegate:
  void StartTask(const proto::StartTaskRequest& request,
                 StartTaskCallback callback) override;
  void StopTask(TaskId task_id,
                const proto::StopTaskRequest& request,
                StopTaskCallback callback) override;
  void PauseTask(TaskId task_id,
                 const proto::PauseTaskRequest& request,
                 PauseTaskCallback callback) override;
  void ResumeTask(TaskId task_id,
                  const proto::ResumeTaskRequest& request,
                  ResumeTaskCallback callback) override;
  void Act(TaskId task_id,
           const proto::PerformActionsRequest& request,
           ActCallback callback) override;
  void ResolveYield(TaskId task_id,
                    const proto::ResolveYieldRequest& request,
                    ResolveYieldCallback callback) override;

 private:
  friend class ActorKeyedServiceAdapterTest;

  // Test constructor injecting a custom screenshot fetch callback.
  ActorKeyedServiceAdapter(
      ActorKeyedService* actor_service,
      const EnterprisePolicyChecker* enterprise_policy_checker,
      std::string transport_session_id,
      ActuationFlowLogger::FlowSink flow_log_sink,
      std::unique_ptr<TabContextItemUploader> tab_context_item_uploader,
      YieldScreenshotCapturer::FetchScreenshotCallback fetch_screenshot);

  // Maximum number of unreported browser-initiated stops kept at once.
  static constexpr size_t kMaxStoppedTasks = 64;

  static optimization_guide::proto::Actions BuildActionsProto(
      TaskId task_id,
      const proto::PerformActionsRequest& request);
  static proto::PerformActionsResponse BuildPerformActionsResponse(
      optimization_guide::proto::ActionsResult result,
      const proto::ObservationConfig* observation_config);
  static proto::ResumeTaskResponse BuildResumeTaskResponse(
      optimization_guide::proto::ActionsResult result,
      const proto::ObservationConfig* observation_config);

  // Returns the flow logger of `task_id`, or nullptr if the task is gone or
  // does not log flows.
  ActuationFlowLogger* GetFlowLogger(TaskId task_id) const;

  // Starts the next turn of this transport session and returns its index.
  int32_t StartNextSessionTurn();

  // Logs the start of a turn of `action_count` actions for `task_id`. Returns
  // false if the task cannot accept a turn or has no flow logger.
  bool LogTurnStart(TaskId task_id, int32_t action_count);

  // Runs `callback` with the observations collected after a resume.
  void OnObservationsCollectedForResume(
      TaskId task_id,
      base::TimeTicks start_time,
      std::optional<proto::ObservationConfig> observation_config,
      ResumeTaskCallback callback,
      optimization_guide::proto::ActionsResult result);

  void OnActionsPerformed(TaskId task_id,
                          base::TimeTicks start_time,
                          bool turn_started,
                          ActuationFlowLogger::Actions actions,
                          ActuationYieldCoordinator::StartedAct started_act,
                          optimization_guide::proto::ActionsResult result);
  void CancelPendingPauseYieldScreenshot(TaskId task_id);
  void OnPauseYieldScreenshotFinished(TaskId task_id,
                                      proto::PauseTaskResponse response,
                                      PauseTaskCallback callback,
                                      proto::YieldScreenshot screenshot);
  void OnTaskStateChanged(ActorTask& task);
  void OnYieldBegan(TaskId task_id);
  void OnYieldResolved(TaskId task_id);
  void OnYieldCancelled(TaskId task_id);

  // Returns the TaskStopped to report if the browser stopped `task_id` since
  // the server last heard about it, and forgets the stop.
  std::optional<proto::TaskStopped> TakeTaskStopped(TaskId task_id);

  // Runs `callback` with `response`, or with a TaskStopped if the browser
  // stopped `task_id`.
  void OnActResponse(TaskId task_id,
                     ActCallback callback,
                     proto::PerformActionsResponse response);

  // Runs `callback` with `response`, or with a TaskStopped if the browser
  // stopped `task_id`.
  void OnResolveYieldResponse(TaskId task_id,
                              ResolveYieldCallback callback,
                              proto::ResolveYieldResponse response);

  // ActorKeyedService and EnterprisePolicyChecker outlive this adapter.
  raw_ptr<ActorKeyedService> actor_service_;
  raw_ptr<const EnterprisePolicyChecker> enterprise_policy_checker_;
  const std::string transport_session_id_;
  const ActuationFlowLogger::FlowSink flow_log_sink_;
  // Index of the latest turn in this transport session. Valid once
  // `has_started_any_turn_` is true.
  int32_t session_turn_index_ = 0;
  bool has_started_any_turn_ = false;
  ActorKeyedServiceProtoWrapper actor_keyed_service_proto_wrapper_{
      actor_service_};
  BrowserActuatorActorFlowDelegate flow_delegate_;
  // Must be declared after `actor_service_`, `flow_log_sink_`, and
  // `actor_keyed_service_proto_wrapper_`, and before
  // `task_state_changed_subscription_` and `weak_ptr_factory_`. Its yield
  // callbacks use `base::Unretained(this)`, so it must be destroyed after
  // state callbacks unsubscribe and before the members those callbacks use.
  // The wrapper owns in-flight completion closures that hold `StartedAct`
  // tokens, so destroying `yield_coordinator_` first ensures dropped tokens
  // do not invoke `ActCallback`s during adapter destruction.
  ActuationYieldCoordinator yield_coordinator_;
  // Declared after `yield_coordinator_` and before `yield_screenshot_capturer_`
  // and `task_delegate_` so the uploader outlives both consumers.
  std::unique_ptr<TabContextItemUploader> tab_context_item_uploader_;
  // Declared after `tab_context_item_uploader_` and before `task_delegate_`
  // so pending screenshot captures tear down before the uploader they
  // reference, and `task_delegate_` tears down before the capturer.
  YieldScreenshotCapturer yield_screenshot_capturer_;
  // Declared after `yield_coordinator_`, `tab_context_item_uploader_`, and
  // `yield_screenshot_capturer_` so `task_delegate_` and its in-flight uploads
  // tear down before those shared dependencies.
  BrowserActuatorActorTaskDelegate task_delegate_;
  // Tasks whose `StartTaskRequest` opted into `capture_yield_screenshots`.
  base::flat_set<TaskId> yield_screenshot_enabled_tasks_;
  // In-flight `PauseTask` yield screenshot requests keyed by `TaskId`, used to
  // cancel stale pause captures if the task completes or resumes.
  base::flat_map<TaskId, YieldScreenshotCapturer::RequestId>
      pending_pause_yield_screenshots_;
  // Tasks started by this adapter that the server has not stopped.
  absl::flat_hash_set<TaskId> started_task_ids_;
  // Tasks started by this adapter that the browser stopped, mapped to why,
  // until the stop is reported to the server. The oldest stop is dropped once
  // `kMaxStoppedTasks` are kept.
  base::LRUCache<TaskId, proto::TaskStopped::Reason> stopped_tasks_{
      kMaxStoppedTasks};
  base::CallbackListSubscription task_state_changed_subscription_;
  base::WeakPtrFactory<ActorKeyedServiceAdapter> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_ACTOR_KEYED_SERVICE_ADAPTER_H_
