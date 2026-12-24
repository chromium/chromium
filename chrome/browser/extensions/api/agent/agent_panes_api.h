// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_PANES_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_PANES_API_H_

#include "build/build_config.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_histogram_value.h"

#if !BUILDFLAG(IS_ANDROID)
namespace agents {
struct AgentPanePresentationChange;
}  // namespace agents

namespace content {
class BrowserContext;
}  // namespace content
#endif  // !BUILDFLAG(IS_ANDROID)

namespace extensions {

#if !BUILDFLAG(IS_ANDROID)
// Dispatches `chrome.agent.panes.onPanePresentationChanged` to the owning agent
// extension.
void DispatchAgentPanesPresentationChanged(
    content::BrowserContext* browser_context,
    const agents::AgentPanePresentationChange& change);
#endif  // !BUILDFLAG(IS_ANDROID)

// Implements `chrome.agent.panes.createPane()`.
class AgentPanesCreatePaneFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.panes.createPane", AGENT_PANES_CREATEPANE)
  AgentPanesCreatePaneFunction();
  AgentPanesCreatePaneFunction(const AgentPanesCreatePaneFunction&) = delete;
  AgentPanesCreatePaneFunction& operator=(const AgentPanesCreatePaneFunction&) =
      delete;

 private:
  ~AgentPanesCreatePaneFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.panes.createPaneFromTab()`.
class AgentPanesCreatePaneFromTabFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.panes.createPaneFromTab",
                             AGENT_PANES_CREATEPANEFROMTAB)
  AgentPanesCreatePaneFromTabFunction();
  AgentPanesCreatePaneFromTabFunction(
      const AgentPanesCreatePaneFromTabFunction&) = delete;
  AgentPanesCreatePaneFromTabFunction& operator=(
      const AgentPanesCreatePaneFromTabFunction&) = delete;

 private:
  ~AgentPanesCreatePaneFromTabFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.panes.bindToTabs()`.
class AgentPanesBindToTabsFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.panes.bindToTabs", AGENT_PANES_BINDTOTABS)
  AgentPanesBindToTabsFunction();
  AgentPanesBindToTabsFunction(const AgentPanesBindToTabsFunction&) = delete;
  AgentPanesBindToTabsFunction& operator=(const AgentPanesBindToTabsFunction&) =
      delete;

 private:
  ~AgentPanesBindToTabsFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.panes.showAsTab()`.
class AgentPanesShowAsTabFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.panes.showAsTab", AGENT_PANES_SHOWASTAB)
  AgentPanesShowAsTabFunction();
  AgentPanesShowAsTabFunction(const AgentPanesShowAsTabFunction&) = delete;
  AgentPanesShowAsTabFunction& operator=(const AgentPanesShowAsTabFunction&) =
      delete;

 private:
  ~AgentPanesShowAsTabFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.panes.showAsPip()`.
class AgentPanesShowAsPipFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.panes.showAsPip", AGENT_PANES_SHOWASPIP)
  AgentPanesShowAsPipFunction();
  AgentPanesShowAsPipFunction(const AgentPanesShowAsPipFunction&) = delete;
  AgentPanesShowAsPipFunction& operator=(const AgentPanesShowAsPipFunction&) =
      delete;

 private:
  ~AgentPanesShowAsPipFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.panes.setPaneTask()`.
class AgentPanesSetPaneTaskFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.panes.setPaneTask", AGENT_PANES_SETPANETASK)
  AgentPanesSetPaneTaskFunction();
  AgentPanesSetPaneTaskFunction(const AgentPanesSetPaneTaskFunction&) = delete;
  AgentPanesSetPaneTaskFunction& operator=(
      const AgentPanesSetPaneTaskFunction&) = delete;

 private:
  ~AgentPanesSetPaneTaskFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.panes.getPanes()`.
class AgentPanesGetPanesFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.panes.getPanes", AGENT_PANES_GETPANES)
  AgentPanesGetPanesFunction();
  AgentPanesGetPanesFunction(const AgentPanesGetPanesFunction&) = delete;
  AgentPanesGetPanesFunction& operator=(const AgentPanesGetPanesFunction&) =
      delete;

 private:
  ~AgentPanesGetPanesFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.panes.getCurrentPane()`.
class AgentPanesGetCurrentPaneFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.panes.getCurrentPane",
                             AGENT_PANES_GETCURRENTPANE)
  AgentPanesGetCurrentPaneFunction();
  AgentPanesGetCurrentPaneFunction(const AgentPanesGetCurrentPaneFunction&) =
      delete;
  AgentPanesGetCurrentPaneFunction& operator=(
      const AgentPanesGetCurrentPaneFunction&) = delete;

 private:
  ~AgentPanesGetCurrentPaneFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.panes.closePane()`.
class AgentPanesClosePaneFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.panes.closePane", AGENT_PANES_CLOSEPANE)
  AgentPanesClosePaneFunction();
  AgentPanesClosePaneFunction(const AgentPanesClosePaneFunction&) = delete;
  AgentPanesClosePaneFunction& operator=(const AgentPanesClosePaneFunction&) =
      delete;

 private:
  ~AgentPanesClosePaneFunction() override;
  ResponseAction Run() override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_PANES_API_H_
