// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/switch_tab_tool_request.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"
#include "chrome/browser/actor/tools/registry/tool_schema_builder.h"
#include "chrome/browser/actor/tools/switch_tab_tool.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/common/actor/action_result.h"
#include "components/sessions/core/session_id.h"

namespace actor {

namespace {

// Default description for the `switch_tab` tool.
constexpr std::string_view kSwitchTabToolDescription =
    "Switches to an open tab in the current browser window matching the query.";

// Description for the `query` parameter of the `switch_tab` tool.
constexpr std::string_view kQueryParamDescription =
    "The search query to match against open tab titles and URLs.";

// A tab switch acts on the window the user is looking at, and the request has
// no way to name a window yet, so resolve the profile's most recently active
// one here. This mirrors LoadAndExtractContentToolRequest, which also picks
// its window at CreateTool() time and hands the tool a SessionID.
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

SwitchTabToolRequest::SwitchTabToolRequest(std::string query)
    : query_(std::move(query)) {}

SwitchTabToolRequest::~SwitchTabToolRequest() = default;

SwitchTabToolRequest::SwitchTabToolRequest(const SwitchTabToolRequest&) =
    default;
SwitchTabToolRequest& SwitchTabToolRequest::operator=(
    const SwitchTabToolRequest&) = default;

// static
std::optional<ToolDefinition> SwitchTabToolRequest::GetToolDefinition() {
  return ToolDefinitionBuilder(ToolId::kSwitchTab, kModelFacingName,
                               kSwitchTabToolDescription)
      .SetToolParameterSchema(ToolSchemaBuilder().AddStringProperty(
          kQueryParam, kQueryParamDescription))
      .Build();
}

ToolRequest::CreateToolResult SwitchTabToolRequest::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  std::string trimmed_query = base::UTF16ToUTF8(
      base::TrimWhitespace(base::UTF8ToUTF16(query_), base::TRIM_ALL));
  if (trimmed_query.empty()) {
    return {/*tool=*/nullptr,
            MakeResult(mojom::ActionResultCode::kArgumentsInvalid,
                       /*requires_page_stabilization=*/false,
                       "Query cannot be empty.")};
  }
  return {std::make_unique<SwitchTabTool>(task_id, tool_delegate,
                                          GetActiveWindowId(tool_delegate),
                                          std::move(trimmed_query)),
          MakeOkResult()};
}

void SwitchTabToolRequest::Apply(ToolRequestVisitorFunctor& f) const {
  f.Apply(*this);
}

std::string_view SwitchTabToolRequest::Name() const {
  return kName;
}

}  // namespace actor
