// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/tab_disposition.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/webui_url_constants.h"
#include "components/google/core/common/google_util.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

namespace {

std::string_view StripCommonSubdomainPrefix(std::string_view host) {
  if (base::StartsWith(host, "www.", base::CompareCase::INSENSITIVE_ASCII)) {
    return host.substr(4);
  }
  if (base::StartsWith(host, "m.", base::CompareCase::INSENSITIVE_ASCII)) {
    return host.substr(2);
  }
  return host;
}

bool SameHostIgnoringCommonPrefix(const GURL& lhs, const GURL& rhs) {
  if (!lhs.SchemeIsHTTPOrHTTPS() || !rhs.SchemeIsHTTPOrHTTPS() ||
      !lhs.has_host() || !rhs.has_host()) {
    return false;
  }
  return base::EqualsCaseInsensitiveASCII(
      StripCommonSubdomainPrefix(lhs.host()),
      StripCommonSubdomainPrefix(rhs.host()));
}

bool IsBlankOrNewTabPageUrl(Profile& profile, const GURL& url) {
  return !url.is_valid() || url.is_empty() || url.IsAboutBlank() ||
         url == GURL(chrome::kChromeUINewTabURL) || search::IsNTPURL(url) ||
         search::IsNTPOrRelatedURL(url, &profile);
}

bool IsDefaultSearchProviderHomePage(
    const TemplateURLService& template_url_service,
    const GURL& url) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }

  const TemplateURL* default_provider =
      template_url_service.GetDefaultSearchProvider();
  if (!default_provider) {
    return false;
  }

  if (default_provider->GetEngineType(
          template_url_service.search_terms_data()) == SEARCH_ENGINE_GOOGLE &&
      google_util::IsGoogleHomePageUrl(url)) {
    return true;
  }

  const std::string_view path = url.path();
  if (!path.empty() && path != "/") {
    return false;
  }

  const url::Origin dse_origin =
      template_url_service.GetDefaultSearchProviderOrigin();
  if (dse_origin.opaque()) {
    return false;
  }
  if (dse_origin.IsSameOriginWith(url)) {
    return true;
  }

  const auto strip_www = [](std::string_view host) {
    return base::StartsWith(host, "www.", base::CompareCase::INSENSITIVE_ASCII)
               ? host.substr(4)
               : host;
  };
  return url.scheme() == dse_origin.scheme() &&
         url.EffectiveIntPort() == dse_origin.port() &&
         base::EqualsCaseInsensitiveASCII(strip_www(url.host()),
                                          strip_www(dse_origin.host()));
}

}  // namespace

std::optional<TabDisposition> ParseTabOpenDispositionParam(
    const base::DictValue& arguments) {
  const base::Value* value = arguments.Find(kTabOpenDispositionParamName);
  if (!value) {
    return TabDisposition::kDefault;
  }
  if (!value->is_string()) {
    return std::nullopt;
  }
  const std::string& target_tab = value->GetString();
  if (target_tab == kTabOpenDispositionCurrentTab) {
    return TabDisposition::kExistingTab;
  }
  if (target_tab == kTabOpenDispositionNewTab) {
    return TabDisposition::kNewForegroundTab;
  }
  return std::nullopt;
}

ResolvedTabDisposition ResolveExplicitTabDisposition(
    TabDisposition disposition) {
  switch (disposition) {
    case TabDisposition::kDefault:
      NOTREACHED();
    case TabDisposition::kExistingTab:
      return ResolvedTabDisposition::kExistingTab;
    case TabDisposition::kNewForegroundTab:
      return ResolvedTabDisposition::kNewForegroundTab;
    case TabDisposition::kNewBackgroundTab:
      return ResolvedTabDisposition::kNewBackgroundTab;
  }
  NOTREACHED();
}

ResolvedTabDisposition ResolveTabDisposition(
    TabDisposition disposition,
    Profile& profile,
    const GURL& current_url,
    base::optional_ref<const GURL> target_url) {
  if (disposition != TabDisposition::kDefault) {
    return ResolveExplicitTabDisposition(disposition);
  }
  if (IsBlankOrNewTabPageUrl(profile, current_url)) {
    return ResolvedTabDisposition::kExistingTab;
  }

  const TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(&profile);
  const bool is_dse_search =
      !target_url.has_value() ||
      (template_url_service &&
       template_url_service->IsSearchResultsPageFromDefaultSearchProvider(
           *target_url));
  if (is_dse_search) {
    const bool reuse_current_tab =
        template_url_service &&
        (template_url_service->IsSearchResultsPageFromDefaultSearchProvider(
             current_url) ||
         IsDefaultSearchProviderHomePage(*template_url_service, current_url));
    return reuse_current_tab ? ResolvedTabDisposition::kExistingTab
                             : ResolvedTabDisposition::kNewForegroundTab;
  }

  return SameHostIgnoringCommonPrefix(current_url, *target_url)
             ? ResolvedTabDisposition::kExistingTab
             : ResolvedTabDisposition::kNewForegroundTab;
}

}  // namespace actor
