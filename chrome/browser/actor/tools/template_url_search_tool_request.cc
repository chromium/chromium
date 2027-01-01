// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/template_url_search_tool_request.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/execution_engine_dispatcher.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/actor/tools/tab_disposition.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/search_engines/search_terms_data.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace actor {

namespace {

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

base::expected<GURL, mojom::ActionResultPtr> ResolveSiteSearchUrl(
    Profile& profile,
    const GURL& site_url,
    std::string_view query) {
  const std::string_view trimmed_query =
      base::TrimWhitespaceASCII(query, base::TRIM_ALL);
  if (trimmed_query.empty()) {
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

  const std::string site_domain =
      TemplateUrlSearchToolRequest::GetSiteDomain(site_url);
  if (site_domain.empty()) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kArgumentsInvalid,
                   /*requires_page_stabilization=*/false,
                   base::StrCat({"Can't search ", site_url.host(),
                                 " because it has no registrable domain."})));
  }

  const TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(&profile);
  if (!template_url_service) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSearchServiceUnavailable,
                   /*requires_page_stabilization=*/false,
                   "TemplateURLService is unavailable."));
  }

  if (!template_url_service->loaded()) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSearchServiceUnavailable,
                   /*requires_page_stabilization=*/false,
                   "Search engines haven't loaded yet."));
  }

  std::optional<GURL> search_url = FindSiteSearchUrl(
      *template_url_service, site_url, site_domain, trimmed_query);
  if (!search_url) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSiteBasedSearchNotAvailable,
                   /*requires_page_stabilization=*/false,
                   base::StrCat({"No search engine is registered for ",
                                 site_url.host(), "."})));
  }

  return *search_url;
}

OpenUrlToolRequest::TargetTab ToOpenUrlTargetTab(
    ResolvedTabDisposition disposition) {
  switch (disposition) {
    case ResolvedTabDisposition::kExistingTab:
      return OpenUrlToolRequest::TargetTab::kExistingTab;
    case ResolvedTabDisposition::kNewForegroundTab:
      return OpenUrlToolRequest::TargetTab::kNewForegroundTab;
    case ResolvedTabDisposition::kNewBackgroundTab:
      return OpenUrlToolRequest::TargetTab::kNewBackgroundTab;
  }
  NOTREACHED();
}

}  // namespace

TemplateUrlSearchToolRequest::TemplateUrlSearchToolRequest(
    ActorSurfaceHandle actor_surface_handle,
    std::optional<GURL> site_url,
    std::string query,
    TabDisposition tab_disposition)
    : TabToolRequest(actor_surface_handle),
      site_url_(std::move(site_url)),
      query_(std::move(query)),
      tab_disposition_(tab_disposition) {}

TemplateUrlSearchToolRequest::~TemplateUrlSearchToolRequest() = default;

TemplateUrlSearchToolRequest::TemplateUrlSearchToolRequest(
    const TemplateUrlSearchToolRequest&) = default;
TemplateUrlSearchToolRequest& TemplateUrlSearchToolRequest::operator=(
    const TemplateUrlSearchToolRequest&) = default;

// static
std::string TemplateUrlSearchToolRequest::GetSiteDomain(const GURL& site_url) {
  return net::registry_controlled_domains::GetDomainAndRegistry(
      site_url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
}

// static
base::expected<GURL, mojom::ActionResultPtr>
TemplateUrlSearchToolRequest::ResolveDefaultSearchUrl(Profile& profile,
                                                      std::string_view query) {
  const std::string_view trimmed_query =
      base::TrimWhitespaceASCII(query, base::TRIM_ALL);
  if (trimmed_query.empty()) {
    return base::unexpected(MakeResult(
        mojom::ActionResultCode::kArgumentsInvalid,
        /*requires_page_stabilization=*/false, "Search query is empty."));
  }

  const TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(&profile);
  if (!template_url_service) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSearchServiceUnavailable,
                   /*requires_page_stabilization=*/false,
                   "TemplateURLService is unavailable."));
  }

  const TemplateURL* default_provider =
      template_url_service->GetDefaultSearchProvider();
  if (!default_provider) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kDefaultSearchProviderNotSet,
                   /*requires_page_stabilization=*/false,
                   "Default search provider is not set."));
  }

  if (!default_provider->url_ref().SupportsReplacement(
          template_url_service->search_terms_data())) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSearchUrlGenerationFailed,
                   /*requires_page_stabilization=*/false,
                   "Default search provider does not support search term "
                   "replacement."));
  }

  GURL search_url = default_provider->GenerateSearchURL(
      template_url_service->search_terms_data(),
      base::UTF8ToUTF16(trimmed_query));
  if (!search_url.is_valid()) {
    return base::unexpected(
        MakeResult(mojom::ActionResultCode::kSearchUrlGenerationFailed,
                   /*requires_page_stabilization=*/false,
                   "Default search provider generated an invalid search URL."));
  }

  return search_url;
}

// Either navigates away from the current page or opens a new tab; never acts
// within the current page.
bool TemplateUrlSearchToolRequest::RequiresUrlCheckInCurrentTab() const {
  return false;
}

ToolRequest::CreateToolResult TemplateUrlSearchToolRequest::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  // ExecutionEngine calls `CreateTool()` only when `CreateDispatcher()` returns
  // `nullptr` because the surface went away or search URL resolution failed.
  ActorSurface* surface = GetActorSurfaceHandle().Get();
  content::WebContents* contents =
      surface ? surface->GetWebContents() : nullptr;
  Profile* profile =
      contents ? Profile::FromBrowserContext(contents->GetBrowserContext())
               : nullptr;
  if (!profile) {
    return {/*tool=*/nullptr,
            MakeResult(mojom::ActionResultCode::kTabWentAway,
                       /*requires_page_stabilization=*/false,
                       "The target tab is no longer present.")};
  }
  base::expected<GURL, mojom::ActionResultPtr> search_url =
      site_url_.has_value() ? ResolveSiteSearchUrl(*profile, *site_url_, query_)
                            : ResolveDefaultSearchUrl(*profile, query_);
  if (!search_url.has_value()) {
    return {/*tool=*/nullptr, std::move(search_url.error())};
  }
  return {/*tool=*/nullptr, MakeResult(mojom::ActionResultCode::kTabWentAway,
                                       /*requires_page_stabilization=*/false,
                                       "The target tab is no longer present.")};
}

std::unique_ptr<ExecutionEngineDispatcher>
TemplateUrlSearchToolRequest::CreateDispatcher() const {
  ActorSurface* surface = GetActorSurfaceHandle().Get();
  content::WebContents* contents =
      surface ? surface->GetWebContents() : nullptr;
  Profile* profile =
      contents ? Profile::FromBrowserContext(contents->GetBrowserContext())
               : nullptr;
  if (!profile) {
    return nullptr;
  }

  base::expected<GURL, mojom::ActionResultPtr> search_url =
      site_url_.has_value() ? ResolveSiteSearchUrl(*profile, *site_url_, query_)
                            : ResolveDefaultSearchUrl(*profile, query_);
  if (!search_url.has_value()) {
    return nullptr;
  }

  const ResolvedTabDisposition resolved = ResolveTabDisposition(
      tab_disposition_, *profile, contents->GetLastCommittedURL(), *search_url);
  return OpenUrlToolRequest::CreateDispatcher(
      GetActorSurfaceHandle(), std::move(*search_url),
      ToOpenUrlTargetTab(resolved), ShouldSkipObservationDelay(), kName);
}

void TemplateUrlSearchToolRequest::Apply(ToolRequestVisitorFunctor& f) const {
  f.Apply(*this);
}

std::string_view TemplateUrlSearchToolRequest::Name() const {
  return kName;
}

bool TemplateUrlSearchToolRequest::ActsOnWebContents() const {
  return false;
}

}  // namespace actor
