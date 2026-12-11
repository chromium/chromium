// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_tab_controller.h"

#include <utility>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "components/tabs/public/tab_interface.h"

namespace agents {

DEFINE_USER_DATA(AgentTabController);

// static
AgentTabController* AgentTabController::From(tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

AgentTabController::AgentTabController(tabs::TabInterface& tab,
                                       AgentService& agent_service)
    : tab_handle_(tab.GetHandle()),
      agent_service_(agent_service),
      activity_state_(agent_service.GetTabActivityState(tab_handle_)),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  agent_service_observation_.Observe(&agent_service);
}

AgentTabController::~AgentTabController() = default;

base::CallbackListSubscription
AgentTabController::RegisterActivityStateChangedCallback(
    ActivityStateChangedCallback callback) {
  return activity_state_changed_callbacks_.Add(std::move(callback));
}

void AgentTabController::OnAgentsChanged() {
  const TabActivityState next_state =
      agent_service_->GetTabActivityState(tab_handle_);
  if (next_state == activity_state_) {
    return;
  }
  activity_state_ = next_state;
  activity_state_changed_callbacks_.Notify(activity_state_);
}

}  // namespace agents
