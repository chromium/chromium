// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/perform_search_tool_request.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"
#include "chrome/browser/actor/tools/registry/tool_schema_builder.h"
#include "chrome/browser/actor/tools/template_url_search_tool_request.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"

namespace actor {

namespace {

// Default description for the `perform_search` tool.
constexpr std::string_view kPerformSearchToolDescription =
    "Search using the default search engine.";

// Description for the `query` parameter of the `perform_search` tool.
constexpr std::string_view kQueryParamDescription = "The terms to search for.";

}  // namespace

PerformSearchToolRequest::PerformSearchToolRequest(
    ActorSurfaceHandle actor_surface_handle,
    std::string query)
    : TabToolRequest(actor_surface_handle), query_(std::move(query)) {}

PerformSearchToolRequest::~PerformSearchToolRequest() = default;

// static
std::optional<ToolDefinition> PerformSearchToolRequest::GetToolDefinition() {
  return ToolDefinitionBuilder(ToolId::kPerformSearch, kModelFacingName,
                               kPerformSearchToolDescription)
      .SetToolParameterSchema(ToolSchemaBuilder().AddStringProperty(
          kQueryParam, kQueryParamDescription))
      .Build();
}

// Uses the navigate tool, which can run on a crashed tab and recover it by
// loading the search results page.
bool PerformSearchToolRequest::ActsOnWebContents() const {
  return false;
}

// Uses the navigate tool, which is tab scoped, but navigates away from the
// current URL.
bool PerformSearchToolRequest::RequiresUrlCheckInCurrentTab() const {
  return false;
}

void PerformSearchToolRequest::Apply(ToolRequestVisitorFunctor& f) const {
  f.Apply(*this);
}

ToolRequest::CreateToolResult PerformSearchToolRequest::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  return TemplateUrlSearchToolRequest(GetActorSurfaceHandle(),
                                      /*site_url=*/std::nullopt, query_)
      .CreateTool(task_id, tool_delegate);
}

std::string_view PerformSearchToolRequest::Name() const {
  return kName;
}

}  // namespace actor
