// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_TASKS_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_TASKS_API_H_

#include <string>

#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_histogram_value.h"
#include "extensions/common/extension_id.h"

namespace agents {
struct NavigationReviewRequest;
}  // namespace agents

namespace content {
class BrowserContext;
}  // namespace content

namespace extensions {

// Returns whether `extension_id` has registered a listener for
// `chrome.agent.tasks.onNavigationReviewRequested`.
bool HasAgentTasksNavigationReviewListener(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id);

// Dispatches `chrome.agent.tasks.onNavigationReviewRequested` for `request`
// using resolved `tab_id` (normal tab ID or background headless tab ID).
void DispatchAgentTasksNavigationReviewRequested(
    content::BrowserContext* browser_context,
    const agents::NavigationReviewRequest& request,
    int tab_id);

// Dispatches `chrome.agent.tasks.onTaskStopped` to the owning agent extension.
void DispatchAgentTasksTaskStopped(content::BrowserContext* browser_context,
                                   const ExtensionId& extension_id,
                                   const std::string& task_id,
                                   agents::TaskStopReason reason);

// Dispatches `chrome.agent.tasks.onTaskPermissionsChanged` to the owning agent
// extension.
void DispatchAgentTasksTaskPermissionsChanged(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const agents::TaskPermissionsChangeEvent& change);

// PROTOTYPE ONLY -- SECURITY REVIEW REQUIRED BEFORE ANY FEATURE FLAG FLIP:
// `DispatchAgentTasksTaskPermissionsChanged`,
// `AgentTasksGetTaskPermissionsFunction`, `AgentTasksGetTasksFunction`, and
// `AgentTasksRespondToNavigationReviewFunction` (along with granted-origin
// results in `AgentTasksStartTaskFunction` and
// `AgentTasksSetTaskPermissionsFunction`) exist strictly for prototyping and
// exploring the trust boundary across user, enterprise policy, Chrome, and
// agent origin controls, and require a dedicated security review before any
// feature flag flip.

// Implements `chrome.agent.tasks.startTask()`.
class AgentTasksStartTaskFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.startTask", AGENT_TASKS_STARTTASK)
  AgentTasksStartTaskFunction();
  AgentTasksStartTaskFunction(const AgentTasksStartTaskFunction&) = delete;
  AgentTasksStartTaskFunction& operator=(const AgentTasksStartTaskFunction&) =
      delete;

 private:
  ~AgentTasksStartTaskFunction() override;
  bool ShouldKeepWorkerAliveIndefinitely() override;
  ResponseAction Run() override;

  void OnPermissionDecision(std::string task_id,
                            std::u16string title,
                            std::u16string description,
                            agents::Agent::Permissions requested,
                            agents::Agent::Permissions implicit_permissions,
                            agents::AgentTaskPermissionResult result);
};

// Implements `chrome.agent.tasks.setTaskPermissions()`.
class AgentTasksSetTaskPermissionsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.setTaskPermissions",
                             AGENT_TASKS_SETTASKPERMISSIONS)
  AgentTasksSetTaskPermissionsFunction();
  AgentTasksSetTaskPermissionsFunction(
      const AgentTasksSetTaskPermissionsFunction&) = delete;
  AgentTasksSetTaskPermissionsFunction& operator=(
      const AgentTasksSetTaskPermissionsFunction&) = delete;

 private:
  ~AgentTasksSetTaskPermissionsFunction() override;
  bool ShouldKeepWorkerAliveIndefinitely() override;
  ResponseAction Run() override;

  void OnPermissionDecision(std::string task_id,
                            agents::Agent::Permissions remove_perms,
                            agents::Agent::Permissions requested_add,
                            agents::Agent::Permissions implicit_add,
                            agents::AgentTaskPermissionResult result);
};

// Implements `chrome.agent.tasks.queryTaskPermissions()`.
class AgentTasksQueryTaskPermissionsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.queryTaskPermissions",
                             AGENT_TASKS_QUERYTASKPERMISSIONS)
  AgentTasksQueryTaskPermissionsFunction();
  AgentTasksQueryTaskPermissionsFunction(
      const AgentTasksQueryTaskPermissionsFunction&) = delete;
  AgentTasksQueryTaskPermissionsFunction& operator=(
      const AgentTasksQueryTaskPermissionsFunction&) = delete;

 private:
  ~AgentTasksQueryTaskPermissionsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.tasks.getTaskPermissions()`.
class AgentTasksGetTaskPermissionsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.getTaskPermissions",
                             AGENT_TASKS_GETTASKPERMISSIONS)
  AgentTasksGetTaskPermissionsFunction();
  AgentTasksGetTaskPermissionsFunction(
      const AgentTasksGetTaskPermissionsFunction&) = delete;
  AgentTasksGetTaskPermissionsFunction& operator=(
      const AgentTasksGetTaskPermissionsFunction&) = delete;

 private:
  ~AgentTasksGetTaskPermissionsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.tasks.getTasks()`.
class AgentTasksGetTasksFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.getTasks", AGENT_TASKS_GETTASKS)
  AgentTasksGetTasksFunction();
  AgentTasksGetTasksFunction(const AgentTasksGetTasksFunction&) = delete;
  AgentTasksGetTasksFunction& operator=(const AgentTasksGetTasksFunction&) =
      delete;

 private:
  ~AgentTasksGetTasksFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.tasks.stopTask()`.
class AgentTasksStopTaskFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.stopTask", AGENT_TASKS_STOPTASK)
  AgentTasksStopTaskFunction();
  AgentTasksStopTaskFunction(const AgentTasksStopTaskFunction&) = delete;
  AgentTasksStopTaskFunction& operator=(const AgentTasksStopTaskFunction&) =
      delete;

 private:
  ~AgentTasksStopTaskFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.tasks.attachSession()`.
class AgentTasksAttachSessionFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.attachSession",
                             AGENT_TASKS_ATTACHSESSION)
  AgentTasksAttachSessionFunction();
  AgentTasksAttachSessionFunction(const AgentTasksAttachSessionFunction&) =
      delete;
  AgentTasksAttachSessionFunction& operator=(
      const AgentTasksAttachSessionFunction&) = delete;

 private:
  ~AgentTasksAttachSessionFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.tasks.setTabStates()`.
class AgentTasksSetTabStatesFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.setTabStates",
                             AGENT_TASKS_SETTABSTATES)
  AgentTasksSetTabStatesFunction();
  AgentTasksSetTabStatesFunction(const AgentTasksSetTabStatesFunction&) =
      delete;
  AgentTasksSetTabStatesFunction& operator=(
      const AgentTasksSetTabStatesFunction&) = delete;

 private:
  ~AgentTasksSetTabStatesFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.tasks.setTabInputLocked()`.
class AgentTasksSetTabInputLockedFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.setTabInputLocked",
                             AGENT_TASKS_SETTABINPUTLOCKED)
  AgentTasksSetTabInputLockedFunction();
  AgentTasksSetTabInputLockedFunction(
      const AgentTasksSetTabInputLockedFunction&) = delete;
  AgentTasksSetTabInputLockedFunction& operator=(
      const AgentTasksSetTabInputLockedFunction&) = delete;

 private:
  ~AgentTasksSetTabInputLockedFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.tasks.respondToNavigationReview()`.
class AgentTasksRespondToNavigationReviewFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.tasks.respondToNavigationReview",
                             AGENT_TASKS_RESPONDTONAVIGATIONREVIEW)
  AgentTasksRespondToNavigationReviewFunction();
  AgentTasksRespondToNavigationReviewFunction(
      const AgentTasksRespondToNavigationReviewFunction&) = delete;
  AgentTasksRespondToNavigationReviewFunction& operator=(
      const AgentTasksRespondToNavigationReviewFunction&) = delete;

 private:
  ~AgentTasksRespondToNavigationReviewFunction() override;
  ResponseAction Run() override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_TASKS_API_H_
