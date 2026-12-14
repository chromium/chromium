// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SEARCH_ENGINES_MODEL_SEARCH_ENGINES_UTIL_H_
#define IOS_CHROME_BROWSER_SEARCH_ENGINES_MODEL_SEARCH_ENGINES_UTIL_H_

class GURL;
class TemplateURLService;

namespace search_engines {

// Checks whether the default url of the given template url supports searching
// by image.
bool SupportsSearchByImage(TemplateURLService* service);

// Checks whether the default url of the given template url supports searching
// an image with Google Lens.
bool SupportsSearchImageWithLens(TemplateURLService* service);

// Returns true if `url` matches the default search engine's search URL or
// root homepage, excluding non-search paths on the same origin (e.g.,
// `https://www.google.com/maps/...`) and other subdomains (e.g.,
// `maps.google.com`).
bool IsDefaultSearchEngineSearchOrRootURL(const TemplateURLService* service,
                                          const GURL& url);

}  // namespace search_engines

#endif  // IOS_CHROME_BROWSER_SEARCH_ENGINES_MODEL_SEARCH_ENGINES_UTIL_H_
