// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/history/model/history_utils.h"

#include "components/history/core/browser/history_types.h"
#include "components/query_parser/query_parser.h"
#include "components/web_distiller/core/url_constants.h"
#include "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#include "ios/components/webui/web_ui_url_constants.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace ios {

// Returns true if this looks like the type of URL that should be added to the
// history. This filters out URLs such a JavaScript.
bool CanAddURLToHistory(const GURL& url) {
  if (!url.is_valid()) {
    return false;
  }

  // TODO(crbug.com/40649212): Don't store the URL as we aren't persiting the
  // files. Maybe we should start persisting the files and store the URL.
  // TODO: We should allow ChromeUIScheme URLs if they have been explicitly
  // typed.  Right now, however, these are marked as typed even when triggered
  // by a shortcut or menu action.
  if (url.SchemeIs(url::kJavaScriptScheme) ||
      url.SchemeIs(web_distiller::kWebDistillerScheme) ||
      url.SchemeIs(kChromeUIScheme) || url.SchemeIs(url::kFileScheme)) {
    return false;
  }

  // Allow all about: URLs except about:blank|newtab.
  if (url == url::kAboutBlankURL || url == kChromeUIAboutNewTabURL) {
    return false;
  }

  return true;
}

history::QueryOptions CreateBrowsingHistoryQueryOptions(
    bool remove_all_duplicates) {
  history::QueryOptions options;
  options.policy_for_404_visits = history::VisitQuery404sPolicy::kExclude404s;
  options.duplicate_policy =
      remove_all_duplicates ? history::QueryOptions::REMOVE_ALL_DUPLICATES
                            : history::QueryOptions::REMOVE_DUPLICATES_PER_DAY;
  options.include_actor_visits = true;
  options.matching_algorithm =
      query_parser::MatchingAlgorithm::ALWAYS_PREFIX_SEARCH;
  return options;
}

}  // namespace ios
