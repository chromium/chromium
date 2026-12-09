// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/site_based_search_tool_request.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/composite_tool_dispatcher.h"
#include "chrome/browser/actor/execution_engine_dispatcher.h"
#include "chrome/browser/actor/tools/navigate_tool_request.h"
#include "chrome/browser/actor/tools/perform_search_tool_request.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"
#include "chrome/browser/actor/tools/registry/tool_schema_builder.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/search_engines/search_terms_data.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "url/gurl.h"
#include "url/url_constants.h"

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

// Returns the registrable domain of `site_url` (eTLD+1, with private registries
// such as github.io treated as public suffixes), or an empty string for hosts
// that don't have one (IP literals, localhost, single-label hosts), which can't
// be matched safely.
std::string GetSiteDomain(const GURL& site_url) {
  return net::registry_controlled_domains::GetDomainAndRegistry(
      site_url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
}

// Returns the search results URL for `query` on the site at `site_url`, whose
// registrable domain is `site_domain`, using a search TemplateURL registered
// for that site (looked up by the site's generated keyword, then by host with
// and without a "www." prefix). Only HTTPS search URLs on the same site as
// `site_url` are used; registered template URLs aren't guaranteed to be https,
// and keywords can be user-defined and may not match the URL they map to.
// Returns nullopt if there is no such TemplateURL.
std::optional<GURL> FindSiteSearchUrl(
    const TemplateURLService& template_url_service,
    const GURL& site_url,
    std::string_view site_domain,
    std::string_view query) {
  const std::string host(site_url.host());
  std::vector<const TemplateURL*> candidates;
  const std::u16string keyword = TemplateURL::GenerateKeyword(site_url);
  if (!keyword.empty()) {
    candidates.push_back(
        template_url_service.GetTemplateURLForKeyword(keyword));
  }
  candidates.push_back(template_url_service.GetTemplateURLForHost(host));
  if (base::StartsWith(host, "www.")) {
    candidates.push_back(
        template_url_service.GetTemplateURLForHost(host.substr(4)));
  } else if (host == site_domain) {
    candidates.push_back(template_url_service.GetTemplateURLForHost(
        base::StrCat({"www.", host})));
  }

  const SearchTermsData& search_terms_data =
      template_url_service.search_terms_data();
  const std::u16string query_utf16 = base::UTF8ToUTF16(query);
  for (const TemplateURL* turl : candidates) {
    if (!turl || turl->type() != TemplateURL::NORMAL ||
        !turl->url_ref().SupportsReplacement(search_terms_data)) {
      continue;
    }
    GURL search_url = turl->GenerateSearchURL(search_terms_data, query_utf16);
    // The process that downloads search URLs does not do any checks on the URL
    // it harvests from OSDDs. And, since keywords can be user-defined, they
    // might map to URLs unrelated to `site_url`. Ergo, only use search URLs
    // that are HTTPS and stay on the requested site (same eTLD+1).
    if (!search_url.is_valid() || !search_url.SchemeIs(url::kHttpsScheme)) {
      continue;
    }
    if (!net::registry_controlled_domains::SameDomainOrHost(
            search_url, site_url,
            net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)) {
      continue;
    }
    return search_url;
  }
  return std::nullopt;
}

// Returns the request that runs the search for `query` on the site at
// `site_url`, resolved synchronously: a navigation to the site's search results
// URL if the profile has a usable search engine for the site, otherwise a
// default search engine search for the query restricted to the site with
// `site:`. Returns an error result if neither is possible.
base::expected<std::unique_ptr<ToolRequest>, mojom::ActionResultPtr>
CreateSearchRequest(const ActorSurfaceHandle& actor_surface_handle,
                    const GURL& site_url,
                    std::string_view query,
                    Profile& profile) {
  if (query.empty()) {
    return base::unexpected(MakeResult(
        mojom::ActionResultCode::kArgumentsInvalid,
        /*requires_page_stabilization=*/false, "Search query is empty."));
  }

  if (!site_url.is_valid() || !site_url.SchemeIsHTTPOrHTTPS() ||
      !site_url.has_host()) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kArgumentsInvalid,
                   /*requires_page_stabilization=*/false,
                   "Site URL must be a valid http(s) URL."));
  }

  const std::string site_domain = GetSiteDomain(site_url);
  if (site_domain.empty()) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSiteBasedSearchNotAvailable,
                   /*requires_page_stabilization=*/false,
                   base::StrCat({"Can't search ", site_url.host(),
                                 " because it has no registrable domain."})));
  }

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(&profile);
  if (!template_url_service) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSearchServiceUnavailable,
                   /*requires_page_stabilization=*/false,
                   "TemplateURLService is unavailable."));
  }

  if (!template_url_service->loaded()) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSiteBasedSearchNotAvailable,
                   /*requires_page_stabilization=*/false,
                   "Search engines haven't loaded yet."));
  }

  if (std::optional<GURL> search_url = FindSiteSearchUrl(
          *template_url_service, site_url, site_domain, query)) {
    return std::make_unique<NavigateToolRequest>(actor_surface_handle,
                                                 std::move(*search_url));
  }

  // No usable search engine for the site: search the default search engine
  // for the query, restricted to the site.
  return std::make_unique<PerformSearchToolRequest>(
      actor_surface_handle, base::StrCat({query, " site:", site_domain}));
}

// Runs `site_based_search` as a composite of existing tools: a
// `NavigateToolRequest` to the site's search results URL, or a
// `PerformSearchToolRequest` for the site-scoped default search fallback. The
// sub-request goes through all of ExecutionEngine's usual checks, and its
// result is reported as the result of `site_based_search`.
class SiteBasedSearchDispatcher : public CompositeToolDispatcher {
 public:
  SiteBasedSearchDispatcher(ActorSurfaceHandle actor_surface_handle,
                            GURL site_url,
                            std::string query,
                            bool skip_observation_delay)
      : CompositeToolDispatcher(SiteBasedSearchToolRequest::kName),
        actor_surface_handle_(actor_surface_handle),
        site_url_(std::move(site_url)),
        query_(std::move(query)),
        skip_observation_delay_(skip_observation_delay) {}
  ~SiteBasedSearchDispatcher() override = default;

 protected:
  // CompositeToolDispatcher:
  StepGenerators GetToolSequence() override {
    return DefineToolSequence(
        // First `GetNext()` call: resolve and return the search request, or
        // fail without running any tool.
        base::BindOnce(
            [](SiteBasedSearchDispatcher* self,
               ToolDelegate& tool_delegate) -> StepResult {
              base::expected<std::unique_ptr<ToolRequest>,
                             mojom::ActionResultPtr>
                  search_request = CreateSearchRequest(
                      self->actor_surface_handle_, self->site_url_,
                      self->query_, tool_delegate.GetProfile());
              if (!search_request.has_value()) {
                const base::TimeTicks now = base::TimeTicks::Now();
                return ToolResultWithLatencyInfo(
                    now, now, std::move(search_request.error()),
                    SiteBasedSearchToolRequest::kName);
              }
              (*search_request)
                  ->SetSkipObservationDelay(self->skip_observation_delay_);
              return std::move(*search_request);
            },
            base::Unretained(this)),

        // Second `GetNext()` call: report the search request's result as the
        // result of `site_based_search`.
        base::BindOnce([](SiteBasedSearchDispatcher* self, ToolDelegate&,
                          const ToolResultWithLatencyInfo*)
                           -> StepResult { return self->GetMergedResult(); },
                       base::Unretained(this)));
  }

 private:
  const ActorSurfaceHandle actor_surface_handle_;
  const GURL site_url_;
  const std::string query_;
  const bool skip_observation_delay_;
};

}  // namespace

SiteBasedSearchToolRequest::SiteBasedSearchToolRequest(
    ActorSurfaceHandle actor_surface_handle,
    GURL site_url,
    std::string query)
    : TabToolRequest(actor_surface_handle),
      site_url_(std::move(site_url)),
      query_(base::TrimWhitespaceASCII(query, base::TRIM_ALL)) {}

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
              .AddStringProperty(kQueryParam, kQueryParamDescription))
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
      GetActorSurfaceHandle(), site_url_, query_, ShouldSkipObservationDelay());
}

void SiteBasedSearchToolRequest::Apply(ToolRequestVisitorFunctor& f) const {
  f.Apply(*this);
}

std::string_view SiteBasedSearchToolRequest::Name() const {
  return kName;
}

}  // namespace actor
