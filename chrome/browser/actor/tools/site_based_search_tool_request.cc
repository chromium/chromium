// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/site_based_search_tool_request.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "chrome/browser/actor/composite_tool_dispatcher.h"
#include "chrome/browser/actor/execution_engine_dispatcher.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"
#include "chrome/browser/actor/tools/registry/tool_schema_builder.h"
#include "chrome/browser/actor/tools/tab_disposition.h"
#include "chrome/browser/actor/tools/template_url_search_tool_request.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "url/gurl.h"

namespace actor {

namespace {

// Default description for the `site_based_search` tool.
constexpr std::string_view kSiteBasedSearchToolDescription =
    "Searches a specific website that the user names (for example \"search "
    "for hats on ExampleSite\" or \"search ExampleSite for hats\") using its "
    "registered OpenSearch Description Document (OSDD) template, if it "
    "exists, and shows the site's own search results.";

// Description for the `url` parameter of the `site_based_search` tool.
constexpr std::string_view kUrlParamDescription =
    "URL of the website to search, e.g. \"https://www.amazon.com\".";

// Description for the `query` parameter of the `site_based_search` tool.
constexpr std::string_view kQueryParamDescription =
    "Search terms to search for on the website.";

// Runs `site_based_search` as a composite of existing tools. It first runs a
// `TemplateUrlSearchToolRequest` for the site, which navigates to the site's
// own search results using the search TemplateURL registered for the site. If
// the site has no usable search TemplateURL, it then runs a
// `TemplateUrlSearchToolRequest` with no site URL (using the default search
// engine) for the query restricted to the site, e.g. "hats site:example.com".
// Each sub-request goes through all of ExecutionEngine's usual checks, and the
// merged result is reported as the result of `site_based_search`.
class SiteBasedSearchDispatcher : public CompositeToolDispatcher {
 public:
  SiteBasedSearchDispatcher(ActorSurfaceHandle actor_surface_handle,
                            GURL site_url,
                            std::string query,
                            TabDisposition tab_disposition,
                            bool skip_observation_delay)
      : CompositeToolDispatcher(SiteBasedSearchToolRequest::kName),
        actor_surface_handle_(actor_surface_handle),
        site_url_(std::move(site_url)),
        query_(std::move(query)),
        tab_disposition_(tab_disposition),
        skip_observation_delay_(skip_observation_delay) {}
  ~SiteBasedSearchDispatcher() override = default;

 protected:
  // CompositeToolDispatcher:
  StepGenerators GetToolSequence() override {
    return DefineToolSequence(
        // First `GetNext()` call: search the site with its registered search
        // TemplateURL, forwarding `tab_disposition_` to
        // `TemplateUrlSearchToolRequest` (which resolves `kDefault` against the
        // site search URL and preserves explicit overrides).
        base::BindOnce(
            [](SiteBasedSearchDispatcher* self, ToolDelegate&) -> StepResult {
              return std::make_unique<TemplateUrlSearchToolRequest>(
                  self->actor_surface_handle_, self->site_url_, self->query_,
                  self->tab_disposition_);
            },
            base::Unretained(this)),

        // Second `GetNext()` call: if the site has no usable search
        // TemplateURL, fall back to a default search restricted to the site,
        // forwarding `tab_disposition_` so `TemplateUrlSearchToolRequest`
        // resolves `kDefault` against the DSE destination and preserves
        // explicit overrides. Otherwise, report the site search's result.
        base::BindOnce(
            [](SiteBasedSearchDispatcher* self, ToolDelegate&,
               const ToolResultWithLatencyInfo* result) -> StepResult {
              CHECK(result);
              if (result->tool_result.Ok()) {
                return self->GetMergedResult();
              }
              if (result->tool_result.deprecated_action_result()->code !=
                  mojom::ActionResultCode::kSiteBasedSearchNotAvailable) {
                return self->GetMergedResult();
              }
              return std::make_unique<TemplateUrlSearchToolRequest>(
                  self->actor_surface_handle_, /*site_url=*/std::nullopt,
                  base::StrCat({self->query_, " site:",
                                TemplateUrlSearchToolRequest::GetSiteDomain(
                                    self->site_url_)}),
                  self->tab_disposition_);
            },
            base::Unretained(this)),

        // Third `GetNext()` call (fallback only): report the default search's
        // result as the result of `site_based_search`.
        base::BindOnce(
            [](SiteBasedSearchDispatcher* self, ToolDelegate&,
               const ToolResultWithLatencyInfo* result) -> StepResult {
              CHECK(result);
              return self->GetMergedResult();
            },
            base::Unretained(this)));
  }

  bool ShouldSkipObservationDelay() const override {
    return skip_observation_delay_;
  }

 private:
  const ActorSurfaceHandle actor_surface_handle_;
  const GURL site_url_;
  const std::string query_;
  const TabDisposition tab_disposition_;
  const bool skip_observation_delay_;
};

}  // namespace

SiteBasedSearchToolRequest::SiteBasedSearchToolRequest(
    ActorSurfaceHandle actor_surface_handle,
    GURL site_url,
    std::string query,
    TabDisposition tab_disposition)
    : TabToolRequest(actor_surface_handle),
      site_url_(std::move(site_url)),
      query_(base::TrimWhitespaceASCII(query, base::TRIM_ALL)),
      tab_disposition_(tab_disposition) {}

SiteBasedSearchToolRequest::~SiteBasedSearchToolRequest() = default;

SiteBasedSearchToolRequest::SiteBasedSearchToolRequest(
    const SiteBasedSearchToolRequest&) = default;
SiteBasedSearchToolRequest& SiteBasedSearchToolRequest::operator=(
    const SiteBasedSearchToolRequest&) = default;

// static
std::optional<ToolDefinition> SiteBasedSearchToolRequest::GetToolDefinition() {
  return ToolDefinitionBuilder(ToolId::kSiteBasedSearch, kModelFacingName,
                               kSiteBasedSearchToolDescription)
      .SetToolParameterSchema(
          ToolSchemaBuilder()
              .AddStringProperty(kUrlParam, kUrlParamDescription)
              .AddStringProperty(kQueryParam, kQueryParamDescription)
              .AddOptionalStringEnumProperty(
                  kOpenDispositionParam, kTabOpenDispositionParamDescription,
                  kTabOpenDispositionValues))
      .Build();
}

// Delegates to navigation/search tools that can run on a crashed tab and
// recover it by loading the search results page.
bool SiteBasedSearchToolRequest::ActsOnWebContents() const {
  return false;
}

// Navigates away from the current page (to the site or its search results),
// rather than acting within it.
bool SiteBasedSearchToolRequest::RequiresUrlCheckInCurrentTab() const {
  return false;
}

ToolRequest::CreateToolResult SiteBasedSearchToolRequest::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  // ExecutionEngine runs this request through `CreateDispatcher()` instead.
  NOTREACHED();
}

std::unique_ptr<ExecutionEngineDispatcher>
SiteBasedSearchToolRequest::CreateDispatcher() const {
  return std::make_unique<SiteBasedSearchDispatcher>(
      GetActorSurfaceHandle(), site_url_, query_, tab_disposition_,
      ShouldSkipObservationDelay());
}

void SiteBasedSearchToolRequest::Apply(ToolRequestVisitorFunctor& f) const {
  f.Apply(*this);
}

std::string_view SiteBasedSearchToolRequest::Name() const {
  return kName;
}

}  // namespace actor
