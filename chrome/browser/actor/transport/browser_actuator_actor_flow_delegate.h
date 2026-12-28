// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_BROWSER_ACTUATOR_ACTOR_FLOW_DELEGATE_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_BROWSER_ACTUATOR_ACTOR_FLOW_DELEGATE_H_

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#endif  // !BUILDFLAG(IS_ANDROID)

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
  ActorTaskUiOptions GetUiOptions() const override;
  void OnTabAddedToTask(TaskId task_id, tabs::TabHandle tab_handle) override;
  void OnTaskTakenOver(TaskId task_id, tabs::TabHandle tab_handle) override;
  base::WeakPtr<ActorFlowDelegate> GetWeakPtr() override;

 private:
#if !BUILDFLAG(IS_ANDROID)
  struct ArmedTab {
    ArmedTab();
    ArmedTab(ArmedTab&&) noexcept;
    ArmedTab& operator=(ArmedTab&&) noexcept;
    ~ArmedTab();

    TaskId task_id;
    base::CallbackListSubscription did_activate_subscription;
    base::CallbackListSubscription will_detach_subscription;
  };

  void ArmBackgroundTab(TaskId task_id, tabs::TabInterface& tab);
  void OnArmedTabActivated(tabs::TabInterface* tab);
  void OnArmedTabWillDetach(tabs::TabInterface* tab,
                            tabs::TabInterface::DetachReason reason);
#endif  // !BUILDFLAG(IS_ANDROID)

  const raw_ref<ActorKeyedService> actor_service_;
#if !BUILDFLAG(IS_ANDROID)
  // Background tabs armed to open the actor task side panel (without stealing
  // focus) when first activated while their task is still active. Declared
  // after `actor_service_` so subscriptions tear down before members callbacks
  // may reference.
  base::flat_map<tabs::TabHandle, ArmedTab> armed_tabs_;
#endif  // !BUILDFLAG(IS_ANDROID)
  base::WeakPtrFactory<BrowserActuatorActorFlowDelegate> weak_ptr_factory_{
      this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_BROWSER_ACTUATOR_ACTOR_FLOW_DELEGATE_H_
