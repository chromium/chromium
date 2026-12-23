// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_notifications_api.h"

#include "chrome/common/extensions/api/agent_notifications.h"

namespace extensions {

namespace {

constexpr char kNotImplementedError[] = "Not implemented.";

}  // namespace

AgentNotificationsDeliverFunction::AgentNotificationsDeliverFunction() =
    default;
AgentNotificationsDeliverFunction::~AgentNotificationsDeliverFunction() =
    default;

ExtensionFunction::ResponseAction AgentNotificationsDeliverFunction::Run() {
  std::optional<api::agent_notifications::Deliver::Params> params =
      api::agent_notifications::Deliver::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentNotificationsGetDeliveredFunction::
    AgentNotificationsGetDeliveredFunction() = default;
AgentNotificationsGetDeliveredFunction::
    ~AgentNotificationsGetDeliveredFunction() = default;

ExtensionFunction::ResponseAction
AgentNotificationsGetDeliveredFunction::Run() {
  return RespondNow(Error(kNotImplementedError));
}

AgentNotificationsRemoveDeliveredFunction::
    AgentNotificationsRemoveDeliveredFunction() = default;
AgentNotificationsRemoveDeliveredFunction::
    ~AgentNotificationsRemoveDeliveredFunction() = default;

ExtensionFunction::ResponseAction
AgentNotificationsRemoveDeliveredFunction::Run() {
  std::optional<api::agent_notifications::RemoveDelivered::Params> params =
      api::agent_notifications::RemoveDelivered::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

}  // namespace extensions
