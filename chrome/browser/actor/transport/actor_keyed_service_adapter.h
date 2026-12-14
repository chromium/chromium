// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_ACTOR_KEYED_SERVICE_ADAPTER_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_ACTOR_KEYED_SERVICE_ADAPTER_H_

#include <memory>
#include <string>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actor_keyed_service_proto_wrapper.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/transport/browser_actuator_actor_flow_delegate.h"
#include "chrome/browser/actor/transport/browser_actuator_actor_task_delegate.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "components/actor/core/task_id.h"
#include "components/actor/transport/actuation_delegate.h"

namespace actor {

namespace proto {
class ObservationConfig;
}  // namespace proto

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
  // not be empty. Passing nullptr for `tab_context_item_uploader` causes
  // credential selection requests to fail the task as unsupported instead of
  // yielding.
  ActorKeyedServiceAdapter(
      ActorKeyedService* actor_service,
      const EnterprisePolicyChecker* enterprise_policy_checker,
      std::string transport_session_id,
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

  static optimization_guide::proto::Actions BuildActionsProto(
      TaskId task_id,
      const proto::PerformActionsRequest& request);
  static proto::PerformActionsResponse BuildPerformActionsResponse(
      optimization_guide::proto::ActionsResult result,
      const proto::ObservationConfig* observation_config);
  static proto::ResumeTaskResponse BuildResumeTaskResponse(
      optimization_guide::proto::ActionsResult result,
      const proto::ObservationConfig* observation_config);

  void OnTaskStateChanged(ActorTask& task);

  // ActorKeyedService and EnterprisePolicyChecker outlive this adapter.
  raw_ptr<ActorKeyedService> actor_service_;
  raw_ptr<const EnterprisePolicyChecker> enterprise_policy_checker_;
  const std::string transport_session_id_;
  ActorKeyedServiceProtoWrapper actor_keyed_service_proto_wrapper_{
      actor_service_};
  BrowserActuatorActorFlowDelegate flow_delegate_;
  // Must be declared after `actor_keyed_service_proto_wrapper_`: the wrapper
  // owns in-flight completion closures that hold `StartedAct` tokens, so
  // destroying `yield_coordinator_` first ensures dropped tokens do not invoke
  // `ActCallback`s during adapter destruction.
  ActuationYieldCoordinator yield_coordinator_;
  // Declared after `yield_coordinator_` so `yield_coordinator_` outlives
  // `task_delegate_` and its in-flight uploads tear down before yield state.
  BrowserActuatorActorTaskDelegate task_delegate_;
  base::CallbackListSubscription task_state_changed_subscription_;
  base::WeakPtrFactory<ActorKeyedServiceAdapter> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_ACTOR_KEYED_SERVICE_ADAPTER_H_
