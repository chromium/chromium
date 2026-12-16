// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/test_support/glic_api_test.h"

#include <optional>
#include <string_view>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/types/expected_macros.h"

namespace glic::internal {
namespace {
base::expected<tabs::TabHandle, std::string> ParseTabId(
    const base::DictValue& command,
    bool must_exist = true) {
  auto* tab_id = command.FindString("tabId");
  if (!tab_id) {
    return base::unexpected("Missing tabId");
  }
  int tab_id_val;
  if (!base::StringToInt(*tab_id, &tab_id_val)) {
    return base::unexpected("Invalid tabId");
  }
  auto handle = tabs::TabHandle(tab_id_val);
  if (must_exist && !handle.Get()) {
    return base::unexpected("Tab not found");
  }
  return base::ok(handle);
}

base::expected<tabs::TabHandle, std::string> ParseOptionalTabId(
    const base::DictValue& command) {
  if (!command.FindString("tabId")) {
    return base::ok(tabs::TabHandle());
  }
  return ParseTabId(command);
}

}  // namespace

base::expected<Command, std::string> DeserializeCommand(
    const base::DictValue& dict) {
  auto* command_field = dict.FindString("command");
  if (!command_field) {
    return base::unexpected("Missing command");
  }

  if (*command_field == "close-tab") {
    ASSIGN_OR_RETURN(tabs::TabHandle tab_handle, ParseTabId(dict));
    return CloseTabCommand{tab_handle};
  }
  if (*command_field == "exec-js-in-tab") {
    auto* script = dict.FindString("script");
    if (!script) {
      return base::unexpected("Missing script");
    }
    ASSIGN_OR_RETURN(tabs::TabHandle tab_handle, ParseTabId(dict));
    return ExecJsCommand{tab_handle, *script};
  }
  if (*command_field == "navigate-tab") {
    auto* url = dict.FindString("url");
    if (!url) {
      return base::unexpected("Missing url");
    }
    ASSIGN_OR_RETURN(tabs::TabHandle tab_handle, ParseOptionalTabId(dict));
    return NavigateTabCommand{tab_handle, *url};
  }
  if (*command_field == "parse-actions-result") {
    auto* actions_result = dict.FindString("actionsResult");
    if (!actions_result) {
      return base::unexpected("Missing actionsResult");
    }
    return ParseActionsResultCommand{*actions_result};
  }
  if (*command_field == "make-wait-action") {
    ASSIGN_OR_RETURN(tabs::TabHandle tab_handle, ParseOptionalTabId(dict));
    auto task_id = dict.FindInt("taskId");
    if (!task_id) {
      return base::unexpected("Missing taskId");
    }
    std::optional<base::TimeDelta> duration;
    auto duration_ms = dict.FindInt("durationMs");
    if (duration_ms) {
      duration = base::Milliseconds(*duration_ms);
    }
    return MakeWaitActionCommand{duration, tab_handle, *task_id};
  }
  if (*command_field == "make-navigate-action") {
    ASSIGN_OR_RETURN(tabs::TabHandle tab_handle, ParseOptionalTabId(dict));
    auto* url = dict.FindString("url");
    if (!url) {
      return base::unexpected("Missing url");
    }
    auto task_id = dict.FindInt("taskId");
    if (!task_id) {
      return base::unexpected("Missing taskId");
    }
    return MakeNavigateActionCommand{tab_handle, *url, *task_id};
  }
  if (*command_field == "make-attempt-otp-filling-action") {
    ASSIGN_OR_RETURN(tabs::TabHandle tab_handle, ParseOptionalTabId(dict));
    auto task_id = dict.FindInt("taskId");
    if (!task_id) {
      return base::unexpected("Missing taskId");
    }
    auto node_id = dict.FindInt("nodeId");
    if (!node_id) {
      return base::unexpected("Missing nodeId");
    }
    auto* document_identifier = dict.FindString("documentIdentifier");
    if (!document_identifier) {
      return base::unexpected("Missing documentIdentifier");
    }
    auto for_signin = dict.FindBool("forSignin");
    if (!for_signin.has_value()) {
      return base::unexpected("Missing forSignin");
    }
    auto otp_type = dict.FindInt("otpType");
    if (!otp_type) {
      return base::unexpected("Missing otpType");
    }
    return MakeAttemptOtpFillingActionCommand{tab_handle,  *task_id,
                                              *node_id,    *document_identifier,
                                              *for_signin, *otp_type};
  }
  if (*command_field == "make-script-tool-action") {
    ASSIGN_OR_RETURN(tabs::TabHandle tab_handle, ParseOptionalTabId(dict));
    std::optional<int> task_id = dict.FindInt("taskId");
    if (!task_id) {
      return base::unexpected("Missing taskId");
    }
    std::optional<std::string_view> tool_name = dict.FindStr("toolName");
    if (!tool_name) {
      return base::unexpected("Missing toolName");
    }
    std::optional<std::string_view> input_arguments =
        dict.FindStr("inputArguments");
    if (!input_arguments) {
      return base::unexpected("Missing inputArguments");
    }
    return MakeScriptToolActionCommand{tab_handle, *task_id,
                                       std::string(*tool_name),
                                       std::string(*input_arguments)};
  }
  return base::unexpected(base::StrCat({"Unknown command: ", *command_field}));
}

}  // namespace glic::internal
