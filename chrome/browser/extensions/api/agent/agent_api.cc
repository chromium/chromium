// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_api.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/api/agent/agent_action_api.h"
#include "chrome/browser/extensions/api/agent/agent_api_utils.h"
#include "chrome/browser/extensions/api/agent/agent_notifications_api.h"
#include "chrome/browser/extensions/api/agent/agent_tasks_api.h"
#include "chrome/browser/profiles/profile.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/common/extension_id.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/agents/agent_headless_tab_manager.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/extensions/api/agent/agent_headless_tabs_api.h"
#include "chrome/browser/extensions/api/agent/agent_panes_api.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#endif

namespace extensions {

namespace {

using agent_api_utils::ToExtensionTabId;

#if !BUILDFLAG(IS_ANDROID)
void MaybeGrantPendingTabAuthorization(content::BrowserContext* browser_context,
                                       agents::AgentPaneManager* pane_manager,
                                       const ExtensionId& extension_id,
                                       std::optional<int> tab_id) {
  if (!pane_manager || !tab_id) {
    return;
  }
  content::WebContents* contents = nullptr;
  if (!ExtensionTabUtil::GetTabById(*tab_id, browser_context,
                                    /*include_incognito=*/false, &contents) ||
      !contents) {
    return;
  }
  if (tabs::TabInterface* tab =
          tabs::TabInterface::MaybeGetFromContents(contents)) {
    pane_manager->GrantPendingTabAuthorization(extension_id, tab->GetHandle());
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

AgentAPI::AgentAPI(content::BrowserContext* context,
                   agents::AgentService& agent_service)
    : browser_context_(context), agent_service_(&agent_service) {
  agent_service_observation_.Observe(&agent_service);
  if (agents::AgentNotificationManager* notification_manager =
          agent_service.GetNotificationManager()) {
    notification_manager_observation_.Observe(notification_manager);
  }
  agent_service.SetNavigationReviewDispatchCallback(base::BindRepeating(
      &AgentAPI::DispatchNavigationReviewRequest, base::Unretained(this)));
#if !BUILDFLAG(IS_ANDROID)
  if (agents::AgentPaneManager* pane_manager = agent_service.GetPaneManager()) {
    pane_manager_observation_.Observe(pane_manager);
  }
  if (agents::AgentHeadlessTabManager* headless_manager =
          agent_service.GetHeadlessTabManager()) {
    headless_tab_manager_observation_.Observe(headless_manager);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

AgentAPI::~AgentAPI() = default;

void AgentAPI::Shutdown() {
  if (agent_service_) {
    agent_service_->SetNavigationReviewDispatchCallback(
        agents::NavigationReviewDispatchCallback());
    agent_service_ = nullptr;
  }
#if !BUILDFLAG(IS_ANDROID)
  headless_tab_manager_observation_.Reset();
  pane_manager_observation_.Reset();
#endif  // !BUILDFLAG(IS_ANDROID)
  notification_manager_observation_.Reset();
  agent_service_observation_.Reset();
}

agents::NavigationReviewDispatchResult
AgentAPI::DispatchNavigationReviewRequest(
    const agents::NavigationReviewRequest& request) {
  if (!HasAgentTasksNavigationReviewListener(browser_context_,
                                             request.extension_id)) {
    return agents::NavigationReviewDispatchResult::kNoListener;
  }
  std::optional<int> tab_id = request.headless_tab_id
                                  ? request.headless_tab_id
                                  : ToExtensionTabId(request.tab);
  if (!tab_id) {
    return agents::NavigationReviewDispatchResult::kFailed;
  }
  DispatchAgentTasksNavigationReviewRequested(browser_context_, request,
                                              *tab_id);
  return agents::NavigationReviewDispatchResult::kDispatched;
}

void AgentAPI::OnAgentsChanged() {}

void AgentAPI::OnTaskStopped(const ExtensionId& extension_id,
                             const std::string& task_id,
                             agents::TaskStopReason reason) {
  DispatchAgentTasksTaskStopped(browser_context_, extension_id, task_id,
                                reason);
}

void AgentAPI::OnTaskPermissionsChanged(
    const ExtensionId& extension_id,
    const agents::TaskPermissionsChangeEvent& change) {
  DispatchAgentTasksTaskPermissionsChanged(browser_context_, extension_id,
                                           change);
}

void AgentAPI::OnEntryPointAction(
    const ExtensionId& extension_id,
    const agents::AgentService::EntryPointAction& action) {
#if !BUILDFLAG(IS_ANDROID)
  if (action.type ==
          agents::AgentService::EntryPointAction::Type::kChatAboutTab &&
      pane_manager_observation_.IsObserving()) {
    MaybeGrantPendingTabAuthorization(browser_context_,
                                      pane_manager_observation_.GetSource(),
                                      extension_id, action.tab_id);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  DispatchAgentActionEntryPointAction(browser_context_, extension_id, action);
}

void AgentAPI::OnNotificationClicked(const ExtensionId& extension_id,
                                     const std::string& notification_id) {
  DispatchAgentNotificationClicked(browser_context_, extension_id,
                                   notification_id);
}

void AgentAPI::OnNotificationDismissed(const ExtensionId& extension_id,
                                       const std::string& notification_id) {
  DispatchAgentNotificationDismissed(browser_context_, extension_id,
                                     notification_id);
}

#if !BUILDFLAG(IS_ANDROID)
void AgentAPI::OnPanePresentationChanged(
    const agents::AgentPanePresentationChange& change) {
  DispatchAgentPanesPresentationChanged(browser_context_, change);
}

void AgentAPI::OnHeadlessTabCreated(const agents::AgentHeadlessTabInfo& tab) {
  DispatchAgentHeadlessTabCreated(browser_context_, tab);
}

void AgentAPI::OnHeadlessTabUpdated(int headless_tab_id,
                                    const agents::AgentHeadlessTabInfo& tab) {
  DispatchAgentHeadlessTabUpdated(browser_context_, headless_tab_id, tab);
}

void AgentAPI::OnHeadlessTabRemoved(
    const ExtensionId& agent_id,
    int headless_tab_id,
    agents::AgentHeadlessTabRemoveReason reason) {
  DispatchAgentHeadlessTabRemoved(browser_context_, agent_id, headless_tab_id,
                                  reason);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// static
AgentAPIFactory* AgentAPIFactory::GetInstance() {
  static base::NoDestructor<AgentAPIFactory> instance;
  return instance.get();
}

AgentAPIFactory::AgentAPIFactory()
    : ProfileKeyedServiceFactory("AgentAPI",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(EventRouterFactory::GetInstance());
  DependsOn(agents::AgentServiceFactory::GetInstance());
}

AgentAPIFactory::~AgentAPIFactory() = default;

std::unique_ptr<KeyedService>
AgentAPIFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  // Only profiles with agents need to dispatch agent events.
  agents::AgentService* agent_service =
      agents::AgentServiceFactory::GetForProfile(
          Profile::FromBrowserContext(context));
  if (!agent_service) {
    return nullptr;
  }
  return std::make_unique<AgentAPI>(context, *agent_service);
}

bool AgentAPIFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool AgentAPIFactory::ServiceIsNULLWhileTesting() const {
  return true;
}

}  // namespace extensions
