// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TEMPLATE_URL_SEARCH_TOOL_REQUEST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TEMPLATE_URL_SEARCH_TOOL_REQUEST_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/types/expected.h"
#include "chrome/browser/actor/tools/tab_disposition.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "url/gurl.h"

class Profile;

namespace actor {

class ExecutionEngineDispatcher;
class ToolDelegate;
class ToolRequestVisitorFunctor;

// Navigates a tab to the search results for a query using a registered search
// TemplateURL. When `site_url` is provided, uses the search TemplateURL that
// Chrome has registered for that site, requiring an HTTPS search URL on the
// same site. Chrome registers search engines to the "Site search" entries in
// chrome://settings/searchEngines, populating them automatically from a site's
// OpenSearch Description Document (OSDD); from searchable <form>s once the
// user has visited and searched the site; or from manual user entries. When
// `site_url` is nullopt, uses the profile's default search engine.
//
// This isn't exposed directly to the model via ToolRegistry;
// `SiteBasedSearchToolRequest` uses it internally, and clients such as TTC can
// invoke it directly for default-engine searches. When `site_url` is provided
// and the profile has no usable search TemplateURL for the site, it fails with
// `kSiteBasedSearchNotAvailable` (and with other codes for other failures), so
// the caller can fall back to a default search.
class TemplateUrlSearchToolRequest : public TabToolRequest {
 public:
  static constexpr char kName[] = "TemplateUrlSearch";

  TemplateUrlSearchToolRequest(
      ActorSurfaceHandle actor_surface_handle,
      std::optional<GURL> site_url,
      std::string query,
      TabDisposition tab_disposition = TabDisposition::kDefault);
  ~TemplateUrlSearchToolRequest() override;

  TemplateUrlSearchToolRequest(const TemplateUrlSearchToolRequest&);
  TemplateUrlSearchToolRequest& operator=(const TemplateUrlSearchToolRequest&);

  // Returns the registrable domain of `site_url` (eTLD+1, with private
  // registries such as github.io treated as public suffixes), or an empty
  // string for hosts that don't have one (IP literals, localhost, single-label
  // hosts), which can't be matched safely.
  static std::string GetSiteDomain(const GURL& site_url);

  // Returns the URL of the profile's default search engine's results page for
  // `query`, or an error result if the query is blank or the default search
  // engine can't produce a search URL.
  static base::expected<GURL, mojom::ActionResultPtr> ResolveDefaultSearchUrl(
      Profile& profile,
      std::string_view query);

  // ToolRequest:
  bool RequiresUrlCheckInCurrentTab() const override;
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  std::unique_ptr<ExecutionEngineDispatcher> CreateDispatcher() const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  std::string_view Name() const override;
  bool ActsOnWebContents() const override;

  const std::optional<GURL>& site_url() const { return site_url_; }
  const std::string& query() const { return query_; }
  TabDisposition tab_disposition() const { return tab_disposition_; }

 private:
  std::optional<GURL> site_url_;
  std::string query_;
  TabDisposition tab_disposition_ = TabDisposition::kDefault;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_TEMPLATE_URL_SEARCH_TOOL_REQUEST_H_
