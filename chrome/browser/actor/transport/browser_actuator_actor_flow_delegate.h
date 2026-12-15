// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_BROWSER_ACTUATOR_ACTOR_FLOW_DELEGATE_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_BROWSER_ACTUATOR_ACTOR_FLOW_DELEGATE_H_

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"

namespace actor {

class ActorKeyedService;

// Handles browser UI flow behavior for tasks started over the actuation
// transport. When `features::kActorTaskUi` is enabled on desktop, opens the
// dedicated actor task side panel without invoking Glic. Otherwise, temporarily
// opens the Glic side panel for Gemini-originated tasks until the dedicated
// actor task side panel (crbug.com/587917726) replaces it and the Glic fallback
// is removed.
class BrowserActuatorActorFlowDelegate final : public ActorFlowDelegate {
 public:
  explicit BrowserActuatorActorFlowDelegate(ActorKeyedService& actor_service);
  BrowserActuatorActorFlowDelegate(const BrowserActuatorActorFlowDelegate&) =
      delete;
  BrowserActuatorActorFlowDelegate& operator=(
      const BrowserActuatorActorFlowDelegate&) = delete;
  ~BrowserActuatorActorFlowDelegate() override;

  // ActorFlowDelegate:
  void OnTabAddedToTask(TaskId task_id, tabs::TabHandle tab_handle) override;
  void OnTaskTakenOver(TaskId task_id, tabs::TabHandle tab_handle) override;
  base::WeakPtr<ActorFlowDelegate> GetWeakPtr() override;

 private:
  const raw_ref<ActorKeyedService> actor_service_;
  base::WeakPtrFactory<BrowserActuatorActorFlowDelegate> weak_ptr_factory_{
      this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_BROWSER_ACTUATOR_ACTOR_FLOW_DELEGATE_H_
