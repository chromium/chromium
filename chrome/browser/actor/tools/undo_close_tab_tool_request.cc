// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/undo_close_tab_tool_request.h"

#include <memory>
#include <optional>
#include <string_view>

#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "chrome/browser/actor/tools/undo_close_tab_tool.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/common/actor/action_result.h"
#include "components/sessions/core/session_id.h"

namespace actor {

namespace {

constexpr std::string_view kUndoCloseTabToolDescription =
    "Reopens the most recently closed tab in reverse chronological order.";

SessionID GetActiveWindowId(ToolDelegate& tool_delegate) {
  ProfileBrowserCollection* collection =
      ProfileBrowserCollection::GetForProfile(&tool_delegate.GetProfile());
  if (!collection) {
    return SessionID::InvalidValue();
  }
  BrowserWindowInterface* browser = collection->GetLastActiveBrowser();
  return browser ? browser->GetSessionID() : SessionID::InvalidValue();
}

}  // namespace

UndoCloseTabToolRequest::UndoCloseTabToolRequest() = default;

UndoCloseTabToolRequest::~UndoCloseTabToolRequest() = default;

// static
std::optional<ToolDefinition> UndoCloseTabToolRequest::GetToolDefinition() {
  return ToolDefinitionBuilder(ToolId::kUndoCloseTab, kModelFacingName,
                               kUndoCloseTabToolDescription)
      .Build();
}

ToolRequest::CreateToolResult UndoCloseTabToolRequest::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  return {std::make_unique<UndoCloseTabTool>(
              task_id, tool_delegate, GetActiveWindowId(tool_delegate),
              UndoCloseTabTool::DefaultLiveTabContextResolver()),
          MakeOkResult()};
}

void UndoCloseTabToolRequest::Apply(ToolRequestVisitorFunctor& f) const {
  f.Apply(*this);
}

std::string_view UndoCloseTabToolRequest::Name() const {
  return kName;
}

bool UndoCloseTabToolRequest::ActsOnWebContents() const {
  return false;
}

}  // namespace actor
