// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_HEADLESS_TABS_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_HEADLESS_TABS_API_H_

#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_histogram_value.h"

namespace extensions {

// Implements `chrome.agent.headlessTabs.create()`.
class AgentHeadlessTabsCreateFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.headlessTabs.create",
                             AGENT_HEADLESSTABS_CREATE)
  AgentHeadlessTabsCreateFunction();
  AgentHeadlessTabsCreateFunction(const AgentHeadlessTabsCreateFunction&) =
      delete;
  AgentHeadlessTabsCreateFunction& operator=(
      const AgentHeadlessTabsCreateFunction&) = delete;

 private:
  ~AgentHeadlessTabsCreateFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.headlessTabs.close()`.
class AgentHeadlessTabsCloseFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.headlessTabs.close",
                             AGENT_HEADLESSTABS_CLOSE)
  AgentHeadlessTabsCloseFunction();
  AgentHeadlessTabsCloseFunction(const AgentHeadlessTabsCloseFunction&) =
      delete;
  AgentHeadlessTabsCloseFunction& operator=(
      const AgentHeadlessTabsCloseFunction&) = delete;

 private:
  ~AgentHeadlessTabsCloseFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.headlessTabs.adoptFromTab()`.
class AgentHeadlessTabsAdoptFromTabFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.headlessTabs.adoptFromTab",
                             AGENT_HEADLESSTABS_ADOPTFROMTAB)
  AgentHeadlessTabsAdoptFromTabFunction();
  AgentHeadlessTabsAdoptFromTabFunction(
      const AgentHeadlessTabsAdoptFromTabFunction&) = delete;
  AgentHeadlessTabsAdoptFromTabFunction& operator=(
      const AgentHeadlessTabsAdoptFromTabFunction&) = delete;

 private:
  ~AgentHeadlessTabsAdoptFromTabFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.headlessTabs.toTab()`.
class AgentHeadlessTabsToTabFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.headlessTabs.toTab",
                             AGENT_HEADLESSTABS_TOTAB)
  AgentHeadlessTabsToTabFunction();
  AgentHeadlessTabsToTabFunction(const AgentHeadlessTabsToTabFunction&) =
      delete;
  AgentHeadlessTabsToTabFunction& operator=(
      const AgentHeadlessTabsToTabFunction&) = delete;

 private:
  ~AgentHeadlessTabsToTabFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.headlessTabs.get()`.
class AgentHeadlessTabsGetFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.headlessTabs.get", AGENT_HEADLESSTABS_GET)
  AgentHeadlessTabsGetFunction();
  AgentHeadlessTabsGetFunction(const AgentHeadlessTabsGetFunction&) = delete;
  AgentHeadlessTabsGetFunction& operator=(const AgentHeadlessTabsGetFunction&) =
      delete;

 private:
  ~AgentHeadlessTabsGetFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.headlessTabs.query()`.
class AgentHeadlessTabsQueryFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.headlessTabs.query",
                             AGENT_HEADLESSTABS_QUERY)
  AgentHeadlessTabsQueryFunction();
  AgentHeadlessTabsQueryFunction(const AgentHeadlessTabsQueryFunction&) =
      delete;
  AgentHeadlessTabsQueryFunction& operator=(
      const AgentHeadlessTabsQueryFunction&) = delete;

 private:
  ~AgentHeadlessTabsQueryFunction() override;
  ResponseAction Run() override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_HEADLESS_TABS_API_H_
