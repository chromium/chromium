// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_SITE_BASED_SEARCH_TOOL_REQUEST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_SITE_BASED_SEARCH_TOOL_REQUEST_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/types/expected.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "url/gurl.h"

class Profile;

namespace actor {

class ToolRequestVisitorFunctor;

// Searches a website named by the user (e.g. "search for X on Y") using the
// site's search TemplateURL, which Chrome learns from the site's OpenSearch
// Description Document (OSDD) or from searchable forms.
//
// If the profile has a search TemplateURL for the site, this navigates the tab
// straight to the search results URL. Otherwise it searches the default search
// engine for the query restricted to the site, e.g. "hats site:example.com".
// TODO(b/586637613): Consider adding option to open the site in a new tab.
class SiteBasedSearchToolRequest : public TabToolRequest {
 public:
  static constexpr char kName[] = "SiteBasedSearch";

  // Model-facing tool name for registry lookup.
  static constexpr std::string_view kModelFacingName = "site_based_search";

  // JSON argument key for the URL of the site to search.
  static constexpr std::string_view kUrlParam = "url";

  // JSON argument key for the search query string parameter.
  static constexpr std::string_view kQueryParam = "query";

  SiteBasedSearchToolRequest(ActorSurfaceHandle actor_surface_handle,
                             GURL site_url,
                             std::string query);
  ~SiteBasedSearchToolRequest() override;

  SiteBasedSearchToolRequest(const SiteBasedSearchToolRequest&);
  SiteBasedSearchToolRequest& operator=(const SiteBasedSearchToolRequest&);

  // Returns the `ToolId::kSiteBasedSearch` tool schema definition.
  static std::optional<ToolDefinition> GetToolDefinition();

  // ToolRequest:
  bool RequiresUrlCheckInCurrentTab() const override;
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  std::string_view Name() const override;

  const GURL& site_url() const { return site_url_; }
  const std::string& query() const { return query_; }

 private:
  // Resolves the URL to navigate to, synchronously: the site's search results
  // URL if the profile has a usable search engine for the site, otherwise a
  // default search engine search for the query restricted to the site with
  // `site:`.
  base::expected<GURL, mojom::ActionResultPtr> ResolveSearchUrl(
      Profile& profile) const;

  GURL site_url_;
  std::string query_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_SITE_BASED_SEARCH_TOOL_REQUEST_H_
