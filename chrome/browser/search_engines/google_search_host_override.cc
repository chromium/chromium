// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/search_engines/google_search_host_override.h"

#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "components/google/core/common/google_util.h"
#include "components/google/core/common/search_host_override.h"
#include "components/search_engines/template_url_service.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

GURL ApplyGoogleSearchHostOverrideForProfile(Profile& profile,
                                             const GURL& url) {
  // Match google_util::ApplyGoogleSearchHostOverride() so non-matching URLs
  // (including http:// or non-default ports) skip the checks below without
  // activating the trial.
  static const base::NoDestructor<url::SchemeHostPort> kGoogleHomepage{
      GURL(google_util::kGoogleHomepageURL)};
  if (url::SchemeHostPort(url) != *kGoogleHomepage) {
    return url;
  }
  // Clients outside the study, and tests that don't set the feature, skip
  // TemplateURLService.
  if (!base::FeatureList::GetInstance()->IsFeatureOverridden(
          google_util::kGoogleSearchHostOverride.name)) {
    return url;
  }
  const TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(&profile);
  // Some profiles, such as the system profile, have no TemplateURLService and
  // show no Search pages.
  if (!template_url_service) {
    return url;
  }
  return template_url_service
                 ->DefaultSearchProviderUsesGoogleSearchHostOverride()
             ? google_util::ApplyGoogleSearchHostOverride(url)
             : url;
}
