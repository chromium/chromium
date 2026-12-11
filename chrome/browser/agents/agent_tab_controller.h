// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_TAB_CONTROLLER_H_
#define CHROME_BROWSER_AGENTS_AGENT_TAB_CONTROLLER_H_

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace agents {

// Tab-scoped controller for agents UI. Observes `AgentService` to track
// this tab's effective agent activity state.
class AgentTabController : public AgentService::Observer {
 public:
  DECLARE_USER_DATA(AgentTabController);

  static AgentTabController* From(tabs::TabInterface* tab);

  using ActivityStateChangedCallback =
      base::RepeatingCallback<void(TabActivityState)>;

  // `agent_service` must outlive this controller.
  AgentTabController(tabs::TabInterface& tab, AgentService& agent_service);
  AgentTabController(const AgentTabController&) = delete;
  AgentTabController& operator=(const AgentTabController&) = delete;
  ~AgentTabController() override;

  TabActivityState activity_state() const { return activity_state_; }

  base::CallbackListSubscription RegisterActivityStateChangedCallback(
      ActivityStateChangedCallback callback);

  // AgentService::Observer:
  void OnAgentsChanged() override;

 private:
  const tabs::TabHandle tab_handle_;
  // Safe because the profile-scoped AgentService outlives tabs.
  const raw_ref<AgentService> agent_service_;
  TabActivityState activity_state_ = TabActivityState::kIdle;

  using ActivityStateChangedCallbackList =
      base::RepeatingCallbackList<void(TabActivityState)>;
  ActivityStateChangedCallbackList activity_state_changed_callbacks_;

  base::ScopedObservation<AgentService, AgentService::Observer>
      agent_service_observation_{this};
  ui::ScopedUnownedUserData<AgentTabController> scoped_unowned_user_data_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_TAB_CONTROLLER_H_
