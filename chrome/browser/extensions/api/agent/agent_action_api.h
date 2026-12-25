// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_ACTION_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_ACTION_API_H_

#include "chrome/browser/agents/agent_service.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_histogram_value.h"
#include "extensions/common/extension_id.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace extensions {

// Dispatches `chrome.agent.action.onEntryPointAction` with a user gesture to
// the owning agent extension.
void DispatchAgentActionEntryPointAction(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const agents::AgentService::EntryPointAction& action);

// Implements `chrome.agent.action.setFlyout()`.
class AgentActionSetFlyoutFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.action.setFlyout", AGENT_ACTION_SETFLYOUT)
  AgentActionSetFlyoutFunction();
  AgentActionSetFlyoutFunction(const AgentActionSetFlyoutFunction&) = delete;
  AgentActionSetFlyoutFunction& operator=(const AgentActionSetFlyoutFunction&) =
      delete;

 private:
  ~AgentActionSetFlyoutFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.action.setBadge()`.
class AgentActionSetBadgeFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.action.setBadge", AGENT_ACTION_SETBADGE)
  AgentActionSetBadgeFunction();
  AgentActionSetBadgeFunction(const AgentActionSetBadgeFunction&) = delete;
  AgentActionSetBadgeFunction& operator=(const AgentActionSetBadgeFunction&) =
      delete;

 private:
  ~AgentActionSetBadgeFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.action.clearBadge()`.
class AgentActionClearBadgeFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.action.clearBadge", AGENT_ACTION_CLEARBADGE)
  AgentActionClearBadgeFunction();
  AgentActionClearBadgeFunction(const AgentActionClearBadgeFunction&) = delete;
  AgentActionClearBadgeFunction& operator=(
      const AgentActionClearBadgeFunction&) = delete;

 private:
  ~AgentActionClearBadgeFunction() override;
  ResponseAction Run() override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_ACTION_API_H_
