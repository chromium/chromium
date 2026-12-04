// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_ACTOR_TASK_HOLDER_H_
#define CHROME_BROWSER_TTC_CORE_ACTOR_TASK_HOLDER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/memory/raw_ref.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/ttc/core/ttc_actor_task_delegate.h"
#include "components/actor/core/task_id.h"

class Profile;

namespace ttc {

class SessionControllerImpl;

// Creates and owns the actor task for a TTC session. The task is started on
// construction and stopped on destruction.
class ActorTaskHolder {
 public:
  explicit ActorTaskHolder(SessionControllerImpl& session_controller);
  ActorTaskHolder(const ActorTaskHolder&) = delete;
  ActorTaskHolder& operator=(const ActorTaskHolder&) = delete;
  ~ActorTaskHolder();

  // Creates the actor task used to invoke tools, if one isn't already active.
  actor::TaskId EnsureTaskCreated();

  // Associates `session_id` with the active actor task and any tasks created
  // during this session.
  void SetSessionId(const std::string& session_id);

  actor::TaskId task_id() const { return task_id_; }

 private:
  Profile* GetProfile();

  // Owns this object.
  const raw_ref<SessionControllerImpl> session_controller_;

  // The delegate of every task this object creates, including replacements.
  // Tasks hold it by WeakPtr, since the actor service owns them.
  TtcActorTaskDelegate task_delegate_;

  // Disables browser UI for every task this object creates.
  actor::DisabledUiActorFlowDelegate flow_delegate_;

  // The task can be stopped outside of this class, e.g. when the user closes a
  // tab it acted on (see EnsureTaskCreated()), in which case it's replaced by a
  // new one.
  actor::TaskId task_id_;

  // The server session ID from the backend (SessionStatusResponse).
  // nullopt until the backend connection completes. Immutable once set.
  std::optional<std::string> session_id_;

  // Task IDs created during this session.
  // When tabs close, the actor task can be replaced. This tracks all task IDs
  // for the session so CriticalActionService associates them with session_id_.
  std::vector<std::string> session_task_ids_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_ACTOR_TASK_HOLDER_H_
