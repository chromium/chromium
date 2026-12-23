// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_panes_api.h"

#include "chrome/common/extensions/api/agent_panes.h"

namespace extensions {

namespace {

constexpr char kNotImplementedError[] = "Not implemented.";

}  // namespace

AgentPanesCreatePaneFunction::AgentPanesCreatePaneFunction() = default;
AgentPanesCreatePaneFunction::~AgentPanesCreatePaneFunction() = default;

ExtensionFunction::ResponseAction AgentPanesCreatePaneFunction::Run() {
  std::optional<api::agent_panes::CreatePane::Params> params =
      api::agent_panes::CreatePane::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentPanesCreatePaneFromTabFunction::AgentPanesCreatePaneFromTabFunction() =
    default;
AgentPanesCreatePaneFromTabFunction::~AgentPanesCreatePaneFromTabFunction() =
    default;

ExtensionFunction::ResponseAction AgentPanesCreatePaneFromTabFunction::Run() {
  std::optional<api::agent_panes::CreatePaneFromTab::Params> params =
      api::agent_panes::CreatePaneFromTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentPanesBindToTabsFunction::AgentPanesBindToTabsFunction() = default;
AgentPanesBindToTabsFunction::~AgentPanesBindToTabsFunction() = default;

ExtensionFunction::ResponseAction AgentPanesBindToTabsFunction::Run() {
  std::optional<api::agent_panes::BindToTabs::Params> params =
      api::agent_panes::BindToTabs::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentPanesShowAsTabFunction::AgentPanesShowAsTabFunction() = default;
AgentPanesShowAsTabFunction::~AgentPanesShowAsTabFunction() = default;

ExtensionFunction::ResponseAction AgentPanesShowAsTabFunction::Run() {
  std::optional<api::agent_panes::ShowAsTab::Params> params =
      api::agent_panes::ShowAsTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentPanesShowAsPipFunction::AgentPanesShowAsPipFunction() = default;
AgentPanesShowAsPipFunction::~AgentPanesShowAsPipFunction() = default;

ExtensionFunction::ResponseAction AgentPanesShowAsPipFunction::Run() {
  std::optional<api::agent_panes::ShowAsPip::Params> params =
      api::agent_panes::ShowAsPip::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentPanesSetPaneTaskFunction::AgentPanesSetPaneTaskFunction() = default;
AgentPanesSetPaneTaskFunction::~AgentPanesSetPaneTaskFunction() = default;

ExtensionFunction::ResponseAction AgentPanesSetPaneTaskFunction::Run() {
  std::optional<api::agent_panes::SetPaneTask::Params> params =
      api::agent_panes::SetPaneTask::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentPanesGetPanesFunction::AgentPanesGetPanesFunction() = default;
AgentPanesGetPanesFunction::~AgentPanesGetPanesFunction() = default;

ExtensionFunction::ResponseAction AgentPanesGetPanesFunction::Run() {
  std::optional<api::agent_panes::GetPanes::Params> params =
      api::agent_panes::GetPanes::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentPanesGetCurrentPaneFunction::AgentPanesGetCurrentPaneFunction() = default;
AgentPanesGetCurrentPaneFunction::~AgentPanesGetCurrentPaneFunction() = default;

ExtensionFunction::ResponseAction AgentPanesGetCurrentPaneFunction::Run() {
  return RespondNow(Error(kNotImplementedError));
}

AgentPanesClosePaneFunction::AgentPanesClosePaneFunction() = default;
AgentPanesClosePaneFunction::~AgentPanesClosePaneFunction() = default;

ExtensionFunction::ResponseAction AgentPanesClosePaneFunction::Run() {
  std::optional<api::agent_panes::ClosePane::Params> params =
      api::agent_panes::ClosePane::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

}  // namespace extensions
