// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_H_

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "components/keyed_service/core/keyed_service.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_histogram_value.h"
#include "extensions/common/extension_id.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace extensions {

// Dispatches `chrome.agent` events for the agents in `agent_service`.
class AgentAPI : public KeyedService, public agents::AgentService::Observer {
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

 private:
  const raw_ptr<content::BrowserContext> browser_context_;
  base::ScopedObservation<agents::AgentService, agents::AgentService::Observer>
      agent_service_observation_{this};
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

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_H_
