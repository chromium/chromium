// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/search_engines/model/search_engines_util.h"

#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace search_engines {

bool SupportsSearchByImage(TemplateURLService* service) {
  if (!service) {
    return false;
  }
  const TemplateURL* default_url = service->GetDefaultSearchProvider();
  return default_url && !default_url->image_url().empty() &&
         default_url->image_url_ref().IsValid(service->search_terms_data());
}

bool SupportsSearchImageWithLens(TemplateURLService* service) {
  if (!service) {
    return false;
  }
  const TemplateURL* default_url = service->GetDefaultSearchProvider();
  return default_url &&
         default_url->url_ref().HasGoogleBaseURLs(service->search_terms_data());
}

bool IsDefaultSearchEngineSearchOrRootURL(const TemplateURLService* service,
                                          const GURL& url) {
  if (!service || !url.is_valid()) {
    return false;
  }
  if (service->IsSearchResultsPageFromDefaultSearchProvider(url)) {
    return true;
  }

  // Match the DSE homepage/root URL while excluding non-search paths on the
  // same origin (e.g., `https://www.google.com/maps/...`) and other subdomains
  // (e.g., `maps.google.com`, `drive.google.com`) so native Universal Links
  // remain enabled for non-search ecosystem apps.
  url::Origin default_search_engine_origin =
      service->GetDefaultSearchProviderOrigin();
  return !default_search_engine_origin.opaque() &&
         url::Origin::Create(url) == default_search_engine_origin &&
         (url.path().empty() || url.path() == "/");
}

}  // namespace search_engines
