// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_headless_tabs_api.h"

#include "chrome/common/extensions/api/agent_headless_tabs.h"

namespace extensions {

namespace {

constexpr char kNotImplementedError[] = "Not implemented.";

}  // namespace

AgentHeadlessTabsCreateFunction::AgentHeadlessTabsCreateFunction() = default;
AgentHeadlessTabsCreateFunction::~AgentHeadlessTabsCreateFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsCreateFunction::Run() {
  std::optional<api::agent_headless_tabs::Create::Params> params =
      api::agent_headless_tabs::Create::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentHeadlessTabsCloseFunction::AgentHeadlessTabsCloseFunction() = default;
AgentHeadlessTabsCloseFunction::~AgentHeadlessTabsCloseFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsCloseFunction::Run() {
  std::optional<api::agent_headless_tabs::Close::Params> params =
      api::agent_headless_tabs::Close::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentHeadlessTabsAdoptFromTabFunction::AgentHeadlessTabsAdoptFromTabFunction() =
    default;
AgentHeadlessTabsAdoptFromTabFunction::
    ~AgentHeadlessTabsAdoptFromTabFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsAdoptFromTabFunction::Run() {
  std::optional<api::agent_headless_tabs::AdoptFromTab::Params> params =
      api::agent_headless_tabs::AdoptFromTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentHeadlessTabsToTabFunction::AgentHeadlessTabsToTabFunction() = default;
AgentHeadlessTabsToTabFunction::~AgentHeadlessTabsToTabFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsToTabFunction::Run() {
  std::optional<api::agent_headless_tabs::ToTab::Params> params =
      api::agent_headless_tabs::ToTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentHeadlessTabsGetFunction::AgentHeadlessTabsGetFunction() = default;
AgentHeadlessTabsGetFunction::~AgentHeadlessTabsGetFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsGetFunction::Run() {
  std::optional<api::agent_headless_tabs::Get::Params> params =
      api::agent_headless_tabs::Get::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentHeadlessTabsQueryFunction::AgentHeadlessTabsQueryFunction() = default;
AgentHeadlessTabsQueryFunction::~AgentHeadlessTabsQueryFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsQueryFunction::Run() {
  std::optional<api::agent_headless_tabs::Query::Params> params =
      api::agent_headless_tabs::Query::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

}  // namespace extensions
