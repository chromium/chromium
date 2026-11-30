// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/preloading_utils.h"

#include "base/feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/pref_names.h"
#include "components/google/core/common/google_util.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/universal_optout/features.h"
#include "components/universal_optout/prefs.h"
#include "content/public/browser/browser_context.h"
#include "content/public/common/content_features.h"
#include "net/http/http_request_headers.h"
#include "third_party/blink/public/common/global_privacy_control/global_privacy_control_util.h"
#include "third_party/blink/public/common/loader/loader_constants.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "url/gurl.h"

namespace preloading_utils {

// If you add a new type of preloading trigger, please refer to the internal
// document go/update-prerender-new-trigger-metrics to make sure that metrics
// include the newly added trigger type.
// LINT.IfChange(PreloadingEmbedderTriggerType)
const char kBookmarkBarMetricSuffix[] = "BookmarkBar";
const char kNewTabPageMetricSuffix[] = "NewTabPage";
// LINT.ThenChange(//chrome/browser/preloading/preloading_utils.h:PreloadingEmbedderTriggerType)

bool ShouldAllowPrefetchRedirection(
    content::BrowserContext& browser_context,
    const GURL& url,
    const std::string& embedder_histogram_suffix) {
  // This function is only interested in specific triggers. The related triggers
  // don't generate parameters to be identified by search results providers, so
  // the triggering search related urls is avoided. See crbug.com/40282403 for
  // more details.
  if (embedder_histogram_suffix != kBookmarkBarMetricSuffix &&
      embedder_histogram_suffix != kNewTabPageMetricSuffix) {
    return true;
  }
  Profile* profile = Profile::FromBrowserContext(&browser_context);
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  return !((template_url_service &&
            template_url_service->IsSearchResultsPageFromDefaultSearchProvider(
                url)) ||
           google_util::IsGoogleSearchUrl(url));
}

void AddPrefetchPrivacyHeaders(const PrefService* prefs,
                               net::HttpRequestHeaders& headers) {
  if (!base::FeatureList::IsEnabled(features::kPrefetchPrivacyHeaders)) {
    return;
  }

  blink::RendererPreferences renderer_prefs;
  if (prefs) {
    if (prefs->GetBoolean(prefs::kEnableDoNotTrack)) {
      headers.SetHeaderIfMissing(blink::kDoNotTrackHeader, "1");
    }
    if (base::FeatureList::IsEnabled(
            universal_optout::features::kUniversalOptOut) &&
        base::FeatureList::IsEnabled(
            universal_optout::features::kUniversalOptOutSettings)) {
      renderer_prefs.is_global_privacy_control_setting_enabled =
          prefs->GetBoolean(universal_optout::prefs::kUniversalOptOutEnabled);
    }
  }

  if (blink::IsGlobalPrivacyControlFeatureAndSettingEnabled(renderer_prefs)) {
    headers.SetHeaderIfMissing(blink::kGlobalPrivacyControlHeader, "1");
    blink::MaybeRecordGlobalPrivacyControlSourceMetric(
        blink::GPCSignalSourceType::kPrefetch);
  }
}

}  // namespace preloading_utils
