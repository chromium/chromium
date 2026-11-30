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

#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_surface.h"
#include "chrome/browser/actor/tools/navigate_tool_request.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"
#include "chrome/browser/actor/tools/registry/tool_schema_builder.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "url/gurl.h"
#include "url/origin.h"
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

// Returns the search results URL for `query` on the site at `site_url`, using
// a search TemplateURL registered for that site (looked up by the site's
// generated keyword, then by host with and without a "www." prefix). Only HTTPS
// search URLs on the same site as `site_url` (same eTLD+1, including private
// registries) are used; registered template URLs aren't guaranteed to be https,
// and keywords can be user-defined and may not match the URL they map to.
// Returns nullopt if there is no such TemplateURL, or if `site_url` has no
// registrable domain (e.g. an IP literal).
std::optional<GURL> FindSiteSearchUrl(
    const TemplateURLService& template_url_service,
    const GURL& site_url,
    std::string_view query) {
  if (!site_url.is_valid() || !site_url.SchemeIsHTTPOrHTTPS()) {
    return std::nullopt;
  }

  // The site's registrable domain (eTLD+1, with private registries such as
  // github.io treated as public suffixes). Hosts without one (IP literals,
  // localhost, single-label hosts) can't be matched safely.
  const std::string site_domain =
      net::registry_controlled_domains::GetDomainAndRegistry(
          site_url,
          net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  if (site_domain.empty()) {
    return std::nullopt;
  }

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

// Navigates away from the current page (to the site or its search results),
// rather than acting within it.
bool SiteBasedSearchToolRequest::RequiresUrlCheckInCurrentTab() const {
  return false;
}

base::expected<GURL, mojom::ActionResultPtr>
SiteBasedSearchToolRequest::ResolveSiteSearchUrl(Profile& profile) const {
  if (query_.empty()) {
    return base::unexpected(MakeResult(
        mojom::ActionResultCode::kArgumentsInvalid,
        /*requires_page_stabilization=*/false, "Search query is empty."));
  }

  if (!site_url_.is_valid() || !site_url_.SchemeIsHTTPOrHTTPS() ||
      !site_url_.has_host()) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kArgumentsInvalid,
                   /*requires_page_stabilization=*/false,
                   "Site URL must be a valid http(s) URL."));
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

  std::optional<GURL> search_url =
      FindSiteSearchUrl(*template_url_service, site_url_, query_);
  if (!search_url) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSiteBasedSearchNotAvailable,
                   /*requires_page_stabilization=*/false,
                   base::StrCat({"No search engine is registered for ",
                                 site_url_.host(), "."})));
  }

  return *search_url;
}

ToolRequest::CreateToolResult SiteBasedSearchToolRequest::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  ActorSurface* actor_surface = GetActorSurfaceHandle().Get();
  if (!actor_surface) {
    return {/*tool=*/nullptr,
            MakeResult(mojom::ActionResultCode::kTabWentAway,
                       /*requires_page_stabilization=*/false,
                       "The target surface is no longer present.")};
  }

  base::expected<GURL, mojom::ActionResultPtr> search_url =
      ResolveSiteSearchUrl(tool_delegate.GetProfile());
  if (!search_url.has_value()) {
    return {/*tool=*/nullptr, std::move(search_url.error())};
  }

  return NavigateToolRequest(GetActorSurfaceHandle(), std::move(*search_url))
      .CreateTool(task_id, tool_delegate);
}

std::optional<url::Origin> SiteBasedSearchToolRequest::AssociatedOriginGrant()
    const {
  const ActorSurface* actor_surface = GetActorSurfaceHandle().Get();
  if (!actor_surface) {
    return std::nullopt;
  }

  Profile* profile = Profile::FromBrowserContext(
      actor_surface->GetWebContents()->GetBrowserContext());
  if (!profile) {
    return std::nullopt;
  }

  const base::expected<GURL, mojom::ActionResultPtr> search_url =
      ResolveSiteSearchUrl(*profile);
  if (!search_url.has_value()) {
    return std::nullopt;
  }

  url::Origin origin = url::Origin::Create(*search_url);
  if (origin.opaque()) {
    return std::nullopt;
  }
  return origin;
}

void SiteBasedSearchToolRequest::Apply(ToolRequestVisitorFunctor& f) const {
  f.Apply(*this);
}

std::string_view SiteBasedSearchToolRequest::Name() const {
  return kName;
}

}  // namespace actor
