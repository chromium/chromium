// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACTOR_TRANSPORT_ACTUATION_DELEGATE_H_
#define COMPONENTS_ACTOR_TRANSPORT_ACTUATION_DELEGATE_H_

#include "base/functional/callback_forward.h"
#include "base/types/expected.h"
#include "components/actor/core/task_id.h"

namespace actor {

namespace proto {
class PauseTaskRequest;
class PauseTaskResponse;
class PerformActionsRequest;
class PerformActionsResponse;
class ResolveYieldRequest;
class ResolveYieldResponse;
class ResumeTaskRequest;
class ResumeTaskResponse;
class StartTaskRequest;
class StartTaskResponse;
class StopTaskRequest;
class TaskStopped;
}  // namespace proto

// Delegate interface for executing actuation tasks and actions on the browser.
//
// Callbacks may run synchronously or asynchronously, but must not run after the
// delegate is destroyed. If the delegate is destroyed while a StartTask is in
// progress, it must not leave behind a running task whose TaskId was never
// reported through the StartTaskCallback, because the caller has no way to stop
// it.
//
// PauseTask, ResumeTask, Act, and ResolveYield report a TaskStopped instead of
// a response when the task is no longer running in the browser.
class ActuationDelegate {
 public:
  virtual ~ActuationDelegate();

  using StartTaskCallback =
      base::OnceCallback<void(TaskId, proto::StartTaskResponse)>;
  virtual void StartTask(const proto::StartTaskRequest& request,
                         StartTaskCallback callback) = 0;

  using StopTaskCallback = base::OnceCallback<void(bool /*success*/)>;
  virtual void StopTask(TaskId task_id,
                        const proto::StopTaskRequest& request,
                        StopTaskCallback callback) = 0;

  using PauseTaskCallback = base::OnceCallback<void(
      base::expected<proto::PauseTaskResponse, proto::TaskStopped>)>;
  virtual void PauseTask(TaskId task_id,
                         const proto::PauseTaskRequest& request,
                         PauseTaskCallback callback) = 0;

  using ResumeTaskCallback = base::OnceCallback<void(
      base::expected<proto::ResumeTaskResponse, proto::TaskStopped>)>;
  virtual void ResumeTask(TaskId task_id,
                          const proto::ResumeTaskRequest& request,
                          ResumeTaskCallback callback) = 0;

  using ActCallback = base::OnceCallback<void(
      base::expected<proto::PerformActionsResponse, proto::TaskStopped>)>;
  virtual void Act(TaskId task_id,
                   const proto::PerformActionsRequest& request,
                   ActCallback callback) = 0;

  using ResolveYieldCallback = base::OnceCallback<void(
      base::expected<proto::ResolveYieldResponse, proto::TaskStopped>)>;
  virtual void ResolveYield(TaskId task_id,
                            const proto::ResolveYieldRequest& request,
                            ResolveYieldCallback callback) = 0;
};

}  // namespace actor

#endif  // COMPONENTS_ACTOR_TRANSPORT_ACTUATION_DELEGATE_H_
