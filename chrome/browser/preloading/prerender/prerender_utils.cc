// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/prerender/prerender_utils.h"

#include <string>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "components/google/core/common/google_util.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/browser_context.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

namespace prerender_utils {

// If you add a new type of prerender trigger, please refer to the internal
// document go/update-prerender-new-trigger-metrics to make sure that metrics
// include the newly added trigger type.
// LINT.IfChange
const char kPrewarmDefaultSearchEngineMetricSuffix[] =
    "PrewarmDefaultSearchEngine";
// TODO(crbug.com/394213503): Move this to `preloading_utils`.
const char kDefaultSearchEngineMetricSuffix[] = "DefaultSearchEngine";
const char kDirectUrlInputMetricSuffix[] = "DirectURLInput";
// LINT.ThenChange()

namespace {

bool IsDefaultGoogleOrigin(const GURL& url) {
  static const base::NoDestructor<url::SchemeHostPort> kGoogleHomepage{
      GURL(google_util::kGoogleHomepageURL)};
  return url::SchemeHostPort(url) == *kGoogleHomepage;
}

bool DefaultSearchProviderUsesGoogleSearchHostOverride(
    const TemplateURLService& template_url_service) {
  const TemplateURL* dse = template_url_service.GetDefaultSearchProvider();
  return dse &&
         dse->prepopulate_id() == TemplateURLPrepopulateData::google.id &&
         !dse->CreatedByPolicy();
}

}  // namespace

GURL GetBasePrewarmUrl() {
  const std::string override_url = features::kPrewarmUrlOverride.Get();
  if (!override_url.empty()) {
    return GURL(override_url);
  }
  static const base::NoDestructor<GURL> kDefaultUrl(
      "https://www.google.com/search/warmup.html");
  return *kDefaultUrl;
}

GURL GetPrewarmUrl(const TemplateURLService& template_url_service) {
  return DefaultSearchProviderUsesGoogleSearchHostOverride(template_url_service)
             ? ChromeContentBrowserClient::GetPrewarmUrl()
             : GetBasePrewarmUrl();
}

bool IsPrewarmUrl(const GURL& url,
                  const url::Origin& dse_origin,
                  bool use_google_search_host_override) {
  // Check the origin first so that other URLs don't query the features that
  // GetPrewarmUrl() reads.
  if (!dse_origin.IsSameOriginWith(url)) {
    return false;
  }
  const GURL base_url = GetBasePrewarmUrl();
  if (!base_url.is_valid()) {
    return false;
  }
  if (!use_google_search_host_override || !IsDefaultGoogleOrigin(base_url)) {
    return url == base_url;
  }
  if (url.scheme() != base_url.scheme() || url.port() != base_url.port() ||
      url.path() != base_url.path() ||
      url.has_query() != base_url.has_query() ||
      url.query() != base_url.query() || url.has_ref() != base_url.has_ref() ||
      url.ref() != base_url.ref() || url.username() != base_url.username() ||
      url.password() != base_url.password()) {
    return false;
  }
  if (url.host() != "www.google.com" &&
      !google_util::MatchesGoogleSearchHostOverride(url.host())) {
    return false;
  }
  const GURL prewarm_url = ChromeContentBrowserClient::GetPrewarmUrl();
  return prewarm_url.is_valid() && url == prewarm_url;
}

bool IsPrewarmUrl(const GURL& url,
                  const TemplateURLService& template_url_service) {
  return IsPrewarmUrl(
      url, template_url_service.GetDefaultSearchProviderOrigin(),
      DefaultSearchProviderUsesGoogleSearchHostOverride(template_url_service));
}

bool IsDefaultSearchEngine(Profile* profile, const GURL& url) {
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  if (!template_url_service) {
    return false;
  }

  const TemplateURL* default_search_engine =
      template_url_service->GetDefaultSearchProvider();
  if (!default_search_engine) {
    return false;
  }

  if (template_url_service->IsSearchResultsPageFromDefaultSearchProvider(url)) {
    return true;
  }

  return IsPrewarmUrl(url, *template_url_service);
}

bool ShouldReuseAnyExistingProcessForNewMainFrameSiteInstance(
    content::BrowserContext* browser_context,
    const GURL& site_instance_original_url) {
  // When `kProcessPerSiteForDSE` is disabled,
  // `ProcessPerSiteUpToMainFrameThreshold` can be used for any site.
  if (!base::FeatureList::IsEnabled(features::kProcessPerSiteForDSE)) {
    return true;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context);
  CHECK(profile);

  return IsDefaultSearchEngine(profile, site_instance_original_url);
}

}  // namespace prerender_utils
