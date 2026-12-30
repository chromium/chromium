// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_H_

#include <memory>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "components/keyed_service/core/keyed_service.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_histogram_value.h"
#include "extensions/common/extension_id.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/agents/agent_headless_tab_manager.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace content {
class BrowserContext;
}  // namespace content

namespace extensions {

// Dispatches `chrome.agent` events for the agents in `agent_service`.
class AgentAPI : public KeyedService,
                 public agents::AgentService::Observer,
                 public agents::AgentNotificationManager::Observer
#if !BUILDFLAG(IS_ANDROID)
    ,
                 public agents::AgentPaneManager::Observer,
                 public agents::AgentHeadlessTabManager::Observer
#endif  // !BUILDFLAG(IS_ANDROID)
{
 public:
  AgentAPI(content::BrowserContext* context,
           agents::AgentService& agent_service);
  AgentAPI(const AgentAPI&) = delete;
  AgentAPI& operator=(const AgentAPI&) = delete;
  ~AgentAPI() override;

  // KeyedService:
  void Shutdown() override;

  // agents::AgentService::Observer:
  void OnAgentsChanged() override;
  void OnFlyoutAction(
      const ExtensionId& extension_id,
      const agents::AgentService::FlyoutAction& action) override;
  void OnEntryPointAction(
      const ExtensionId& extension_id,
      const agents::AgentService::EntryPointAction& action) override;
  void OnTaskStopped(const ExtensionId& extension_id,
                     const std::string& task_id,
                     agents::TaskStopReason reason) override;
  void OnTaskPermissionsChanged(
      const ExtensionId& extension_id,
      const agents::TaskPermissionsChangeEvent& event) override;

  // agents::AgentNotificationManager::Observer:
  void OnNotificationClicked(const ExtensionId& extension_id,
                             const std::string& notification_id) override;
  void OnNotificationDismissed(const ExtensionId& extension_id,
                               const std::string& notification_id) override;

#if !BUILDFLAG(IS_ANDROID)
  // agents::AgentPaneManager::Observer:
  void OnPanePresentationChanged(
      const agents::AgentPanePresentationChange& change) override;

  // agents::AgentHeadlessTabManager::Observer:
  void OnHeadlessTabCreated(const agents::AgentHeadlessTabInfo& tab) override;
  void OnHeadlessTabUpdated(int headless_tab_id,
                            const agents::AgentHeadlessTabInfo& tab) override;
  void OnHeadlessTabRemoved(
      const ExtensionId& agent_id,
      int headless_tab_id,
      agents::AgentHeadlessTabRemoveReason reason) override;
#endif  // !BUILDFLAG(IS_ANDROID)

 private:
  agents::NavigationReviewDispatchResult DispatchNavigationReviewRequest(
      const agents::NavigationReviewRequest& request);

  const raw_ptr<content::BrowserContext> browser_context_;
  raw_ptr<agents::AgentService> agent_service_ = nullptr;
  base::ScopedObservation<agents::AgentService, agents::AgentService::Observer>
      agent_service_observation_{this};
  base::ScopedObservation<agents::AgentNotificationManager,
                          agents::AgentNotificationManager::Observer>
      notification_manager_observation_{this};
#if !BUILDFLAG(IS_ANDROID)
  base::ScopedObservation<agents::AgentPaneManager,
                          agents::AgentPaneManager::Observer>
      pane_manager_observation_{this};
  base::ScopedObservation<agents::AgentHeadlessTabManager,
                          agents::AgentHeadlessTabManager::Observer>
      headless_tab_manager_observation_{this};
#endif  // !BUILDFLAG(IS_ANDROID)
};

// Creates an AgentAPI with each profile that has an agents::AgentService, so
// that it observes the service from the start.
class AgentAPIFactory : public ProfileKeyedServiceFactory {
 public:
  static AgentAPIFactory* GetInstance();

  AgentAPIFactory(const AgentAPIFactory&) = delete;
  AgentAPIFactory& operator=(const AgentAPIFactory&) = delete;

 private:
  friend base::NoDestructor<AgentAPIFactory>;

  AgentAPIFactory();
  ~AgentAPIFactory() override;

  // ProfileKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
  bool ServiceIsNULLWhileTesting() const override;
};

// Implements `chrome.agent.setConversations()`.
class AgentSetConversationsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.setConversations", AGENT_SETCONVERSATIONS)
  AgentSetConversationsFunction();
  AgentSetConversationsFunction(const AgentSetConversationsFunction&) = delete;
  AgentSetConversationsFunction& operator=(
      const AgentSetConversationsFunction&) = delete;

 private:
  ~AgentSetConversationsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.updateConversation()`.
class AgentUpdateConversationFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.updateConversation",
                             AGENT_UPDATECONVERSATION)
  AgentUpdateConversationFunction();
  AgentUpdateConversationFunction(const AgentUpdateConversationFunction&) =
      delete;
  AgentUpdateConversationFunction& operator=(
      const AgentUpdateConversationFunction&) = delete;

 private:
  ~AgentUpdateConversationFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.setShortcuts()`.
class AgentSetShortcutsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.setShortcuts", AGENT_SETSHORTCUTS)
  AgentSetShortcutsFunction();
  AgentSetShortcutsFunction(const AgentSetShortcutsFunction&) = delete;
  AgentSetShortcutsFunction& operator=(const AgentSetShortcutsFunction&) =
      delete;

 private:
  ~AgentSetShortcutsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.startTask()`.
class AgentStartTaskFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.startTask", AGENT_STARTTASK)
  AgentStartTaskFunction();
  AgentStartTaskFunction(const AgentStartTaskFunction&) = delete;
  AgentStartTaskFunction& operator=(const AgentStartTaskFunction&) = delete;

 private:
  ~AgentStartTaskFunction() override;
  ResponseAction Run() override;
  bool ShouldKeepWorkerAliveIndefinitely() override;
  void OnPermissionDecision(
      std::string conversation_id,
      agents::Agent::Conversation::Task task,
      agents::Agent::Conversation::Permissions implicit_permissions,
      agents::AgentTaskPermissionResult result);
};

// Implements `chrome.agent.setTaskPermissions()`.
class AgentSetTaskPermissionsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.setTaskPermissions",
                             AGENT_SETTASKPERMISSIONS)
  AgentSetTaskPermissionsFunction();
  AgentSetTaskPermissionsFunction(const AgentSetTaskPermissionsFunction&) =
      delete;
  AgentSetTaskPermissionsFunction& operator=(
      const AgentSetTaskPermissionsFunction&) = delete;

 private:
  ~AgentSetTaskPermissionsFunction() override;
  ResponseAction Run() override;
  bool ShouldKeepWorkerAliveIndefinitely() override;
  void OnPermissionDecision(
      std::string conversation_id,
      agents::Agent::Conversation::Permissions permissions,
      agents::Agent::Conversation::Permissions implicit_permissions,
      agents::AgentTaskPermissionResult result);
};

// PROTOTYPE ONLY -- SECURITY REVIEW REQUIRED BEFORE ANY FEATURE FLAG FLIP:
// `AgentGetOriginSettingsFunction`, `AgentSetOriginSettingsFunction`,
// `AgentGetTaskAllowedOriginsFunction`, and
// `AgentRespondToNavigationReviewFunction` exist strictly for prototyping and
// exploring the trust boundary across user, enterprise policy, Chrome, and
// agent origin controls, and require a dedicated security review before any
// feature flag flip.

// Implements `chrome.agent.getOriginSettings()`.
class AgentGetOriginSettingsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.getOriginSettings", AGENT_GETORIGINSETTINGS)
  AgentGetOriginSettingsFunction();
  AgentGetOriginSettingsFunction(const AgentGetOriginSettingsFunction&) =
      delete;
  AgentGetOriginSettingsFunction& operator=(
      const AgentGetOriginSettingsFunction&) = delete;

 private:
  ~AgentGetOriginSettingsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.setOriginSettings()`.
class AgentSetOriginSettingsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.setOriginSettings", AGENT_SETORIGINSETTINGS)
  AgentSetOriginSettingsFunction();
  AgentSetOriginSettingsFunction(const AgentSetOriginSettingsFunction&) =
      delete;
  AgentSetOriginSettingsFunction& operator=(
      const AgentSetOriginSettingsFunction&) = delete;

 private:
  ~AgentSetOriginSettingsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.getTaskAllowedOrigins()`.
class AgentGetTaskAllowedOriginsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.getTaskAllowedOrigins",
                             AGENT_GETTASKALLOWEDORIGINS)
  AgentGetTaskAllowedOriginsFunction();
  AgentGetTaskAllowedOriginsFunction(
      const AgentGetTaskAllowedOriginsFunction&) = delete;
  AgentGetTaskAllowedOriginsFunction& operator=(
      const AgentGetTaskAllowedOriginsFunction&) = delete;

 private:
  ~AgentGetTaskAllowedOriginsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.respondToNavigationReview()`.
class AgentRespondToNavigationReviewFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.respondToNavigationReview",
                             AGENT_RESPONDTONAVIGATIONREVIEW)
  AgentRespondToNavigationReviewFunction();
  AgentRespondToNavigationReviewFunction(
      const AgentRespondToNavigationReviewFunction&) = delete;
  AgentRespondToNavigationReviewFunction& operator=(
      const AgentRespondToNavigationReviewFunction&) = delete;

 private:
  ~AgentRespondToNavigationReviewFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.queryTaskPermissions()`.
class AgentQueryTaskPermissionsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.queryTaskPermissions",
                             AGENT_QUERYTASKPERMISSIONS)
  AgentQueryTaskPermissionsFunction();
  AgentQueryTaskPermissionsFunction(const AgentQueryTaskPermissionsFunction&) =
      delete;
  AgentQueryTaskPermissionsFunction& operator=(
      const AgentQueryTaskPermissionsFunction&) = delete;

 private:
  ~AgentQueryTaskPermissionsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.stopTask()`.
class AgentStopTaskFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.stopTask", AGENT_STOPTASK)
  AgentStopTaskFunction();
  AgentStopTaskFunction(const AgentStopTaskFunction&) = delete;
  AgentStopTaskFunction& operator=(const AgentStopTaskFunction&) = delete;

 private:
  ~AgentStopTaskFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.setTabStates()`.
class AgentSetTabStatesFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.setTabStates", AGENT_SETTABSTATES)
  AgentSetTabStatesFunction();
  AgentSetTabStatesFunction(const AgentSetTabStatesFunction&) = delete;
  AgentSetTabStatesFunction& operator=(const AgentSetTabStatesFunction&) =
      delete;

 private:
  ~AgentSetTabStatesFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.attachSession()`.
class AgentAttachSessionFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.attachSession", AGENT_ATTACHSESSION)
  AgentAttachSessionFunction();
  AgentAttachSessionFunction(const AgentAttachSessionFunction&) = delete;
  AgentAttachSessionFunction& operator=(const AgentAttachSessionFunction&) =
      delete;

 private:
  ~AgentAttachSessionFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.createPane()`.
class AgentCreatePaneFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.createPane", AGENT_CREATEPANE)
  AgentCreatePaneFunction();
  AgentCreatePaneFunction(const AgentCreatePaneFunction&) = delete;
  AgentCreatePaneFunction& operator=(const AgentCreatePaneFunction&) = delete;

 private:
  ~AgentCreatePaneFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.createPaneFromTab()`.
class AgentCreatePaneFromTabFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.createPaneFromTab", AGENT_CREATEPANEFROMTAB)
  AgentCreatePaneFromTabFunction();
  AgentCreatePaneFromTabFunction(const AgentCreatePaneFromTabFunction&) =
      delete;
  AgentCreatePaneFromTabFunction& operator=(
      const AgentCreatePaneFromTabFunction&) = delete;

 private:
  ~AgentCreatePaneFromTabFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.bindToTabs()`.
class AgentBindToTabsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.bindToTabs", AGENT_BINDTOTABS)
  AgentBindToTabsFunction();
  AgentBindToTabsFunction(const AgentBindToTabsFunction&) = delete;
  AgentBindToTabsFunction& operator=(const AgentBindToTabsFunction&) = delete;

 private:
  ~AgentBindToTabsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.showAsTab()`.
class AgentShowAsTabFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.showAsTab", AGENT_SHOWASTAB)
  AgentShowAsTabFunction();
  AgentShowAsTabFunction(const AgentShowAsTabFunction&) = delete;
  AgentShowAsTabFunction& operator=(const AgentShowAsTabFunction&) = delete;

 private:
  ~AgentShowAsTabFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.showAsPip()`.
class AgentShowAsPipFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.showAsPip", AGENT_SHOWASPIP)
  AgentShowAsPipFunction();
  AgentShowAsPipFunction(const AgentShowAsPipFunction&) = delete;
  AgentShowAsPipFunction& operator=(const AgentShowAsPipFunction&) = delete;

 private:
  ~AgentShowAsPipFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.setPaneConversation()`.
class AgentSetPaneConversationFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.setPaneConversation",
                             AGENT_SETPANECONVERSATION)
  AgentSetPaneConversationFunction();
  AgentSetPaneConversationFunction(const AgentSetPaneConversationFunction&) =
      delete;
  AgentSetPaneConversationFunction& operator=(
      const AgentSetPaneConversationFunction&) = delete;

 private:
  ~AgentSetPaneConversationFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.getPanes()`.
class AgentGetPanesFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.getPanes", AGENT_GETPANES)
  AgentGetPanesFunction();
  AgentGetPanesFunction(const AgentGetPanesFunction&) = delete;
  AgentGetPanesFunction& operator=(const AgentGetPanesFunction&) = delete;

 private:
  ~AgentGetPanesFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.getCurrentPane()`.
class AgentGetCurrentPaneFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.getCurrentPane", AGENT_GETCURRENTPANE)
  AgentGetCurrentPaneFunction();
  AgentGetCurrentPaneFunction(const AgentGetCurrentPaneFunction&) = delete;
  AgentGetCurrentPaneFunction& operator=(const AgentGetCurrentPaneFunction&) =
      delete;

 private:
  ~AgentGetCurrentPaneFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.closePane()`.
class AgentClosePaneFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.closePane", AGENT_CLOSEPANE)
  AgentClosePaneFunction();
  AgentClosePaneFunction(const AgentClosePaneFunction&) = delete;
  AgentClosePaneFunction& operator=(const AgentClosePaneFunction&) = delete;

 private:
  ~AgentClosePaneFunction() override;
  ResponseAction Run() override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_H_
