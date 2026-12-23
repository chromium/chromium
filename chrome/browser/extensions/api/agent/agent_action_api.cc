// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_action_api.h"

#include "chrome/common/extensions/api/agent_action.h"

namespace extensions {

namespace {

constexpr char kNotImplementedError[] = "Not implemented.";

}  // namespace

AgentActionSetFlyoutFunction::AgentActionSetFlyoutFunction() = default;
AgentActionSetFlyoutFunction::~AgentActionSetFlyoutFunction() = default;

ExtensionFunction::ResponseAction AgentActionSetFlyoutFunction::Run() {
  std::optional<api::agent_action::SetFlyout::Params> params =
      api::agent_action::SetFlyout::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentActionSetBadgeFunction::AgentActionSetBadgeFunction() = default;
AgentActionSetBadgeFunction::~AgentActionSetBadgeFunction() = default;

ExtensionFunction::ResponseAction AgentActionSetBadgeFunction::Run() {
  std::optional<api::agent_action::SetBadge::Params> params =
      api::agent_action::SetBadge::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentActionClearBadgeFunction::AgentActionClearBadgeFunction() = default;
AgentActionClearBadgeFunction::~AgentActionClearBadgeFunction() = default;

ExtensionFunction::ResponseAction AgentActionClearBadgeFunction::Run() {
  return RespondNow(Error(kNotImplementedError));
}

}  // namespace extensions
