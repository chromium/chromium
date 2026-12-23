// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_NOTIFICATIONS_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_NOTIFICATIONS_API_H_

#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_histogram_value.h"

namespace extensions {

// Implements `chrome.agent.notifications.deliver()`.
class AgentNotificationsDeliverFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.notifications.deliver",
                             AGENT_NOTIFICATIONS_DELIVER)
  AgentNotificationsDeliverFunction();
  AgentNotificationsDeliverFunction(const AgentNotificationsDeliverFunction&) =
      delete;
  AgentNotificationsDeliverFunction& operator=(
      const AgentNotificationsDeliverFunction&) = delete;

 private:
  ~AgentNotificationsDeliverFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.notifications.getDelivered()`.
class AgentNotificationsGetDeliveredFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.notifications.getDelivered",
                             AGENT_NOTIFICATIONS_GETDELIVERED)
  AgentNotificationsGetDeliveredFunction();
  AgentNotificationsGetDeliveredFunction(
      const AgentNotificationsGetDeliveredFunction&) = delete;
  AgentNotificationsGetDeliveredFunction& operator=(
      const AgentNotificationsGetDeliveredFunction&) = delete;

 private:
  ~AgentNotificationsGetDeliveredFunction() override;
  ResponseAction Run() override;
};

// Implements `chrome.agent.notifications.removeDelivered()`.
class AgentNotificationsRemoveDeliveredFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("agent.notifications.removeDelivered",
                             AGENT_NOTIFICATIONS_REMOVEDELIVERED)
  AgentNotificationsRemoveDeliveredFunction();
  AgentNotificationsRemoveDeliveredFunction(
      const AgentNotificationsRemoveDeliveredFunction&) = delete;
  AgentNotificationsRemoveDeliveredFunction& operator=(
      const AgentNotificationsRemoveDeliveredFunction&) = delete;

 private:
  ~AgentNotificationsRemoveDeliveredFunction() override;
  ResponseAction Run() override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_AGENT_AGENT_NOTIFICATIONS_API_H_
