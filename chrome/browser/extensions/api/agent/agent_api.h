// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_H_

#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_histogram_value.h"

namespace extensions {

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

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_API_H_
