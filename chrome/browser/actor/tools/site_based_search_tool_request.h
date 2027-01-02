// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_SITE_BASED_SEARCH_TOOL_REQUEST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_SITE_BASED_SEARCH_TOOL_REQUEST_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/tab_disposition.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "url/gurl.h"

namespace actor {

class ExecutionEngineDispatcher;
class ToolDelegate;
class ToolRequestVisitorFunctor;

// Searches a website named by the user (e.g. "search for X on Y") using the
// site's search TemplateURL, which Chrome learns from the site's OpenSearch
// Description Document (OSDD) or from searchable forms.
//
// This is a composite tool: it doesn't create a Tool itself, but runs other
// tool requests. It first runs a `TemplateUrlSearchToolRequest` for the site,
// which navigates to the site's search results URL if the profile has a usable
// search TemplateURL for the site. If it doesn't, it then runs a
// `TemplateUrlSearchToolRequest` with no site URL (using the default search
// engine) for the query restricted to the site, e.g. "hats site:example.com".
class SiteBasedSearchToolRequest : public TabToolRequest {
 public:
  static constexpr char kName[] = "SiteBasedSearch";

  // Model-facing tool name for registry lookup.
  static constexpr std::string_view kModelFacingName = "site_based_search";

  // JSON argument key for the URL of the site to search.
  static constexpr std::string_view kUrlParam = "url";

  // JSON argument key for the search query string parameter.
  static constexpr std::string_view kQueryParam = "query";

  // JSON argument key for the optional tab disposition override parameter.
  static constexpr std::string_view kOpenDispositionParam =
      kTabOpenDispositionParamName;

  SiteBasedSearchToolRequest(
      ActorSurfaceHandle actor_surface_handle,
      GURL site_url,
      std::string query,
      TabDisposition tab_disposition = TabDisposition::kDefault);
  ~SiteBasedSearchToolRequest() override;

  SiteBasedSearchToolRequest(const SiteBasedSearchToolRequest&);
  SiteBasedSearchToolRequest& operator=(const SiteBasedSearchToolRequest&);

  // Returns the `ToolId::kSiteBasedSearch` tool schema definition.
  static std::optional<ToolDefinition> GetToolDefinition();

  // ToolRequest:
  bool ActsOnWebContents() const override;
  bool RequiresUrlCheckInCurrentTab() const override;
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  std::unique_ptr<ExecutionEngineDispatcher> CreateDispatcher() const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  std::string_view Name() const override;

  const GURL& site_url() const { return site_url_; }
  const std::string& query() const { return query_; }
  TabDisposition tab_disposition() const { return tab_disposition_; }

 private:
  GURL site_url_;
  std::string query_;
  TabDisposition tab_disposition_ = TabDisposition::kDefault;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_SITE_BASED_SEARCH_TOOL_REQUEST_H_
