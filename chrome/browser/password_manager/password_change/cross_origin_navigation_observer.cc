// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/password_change/cross_origin_navigation_observer.h"

#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "content/public/browser/navigation_details.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace {

base::flat_set<std::string> BuildAllowedMainDomains(
    const GURL& initial_url,
    base::span<const affiliations::FacetURI> affiliations,
    const base::flat_set<std::string>& psl_extension_list) {
  std::vector<std::string> domains;
  domains.reserve(affiliations.size() + 1);

  auto add_main_domain = [&](const GURL& url) {
    if (std::string domain =
            affiliations::GetExtendedTopLevelDomain(url, psl_extension_list);
        !domain.empty()) {
      domains.push_back(std::move(domain));
    }
  };

  add_main_domain(initial_url);
  for (const affiliations::FacetURI& facet : affiliations) {
    if (!facet.IsValidWebFacetURI()) {
      continue;
    }
    // TODO(crbug.com/595596862): Allowing comparison against the subdomains and
    // sibling domains of strong affiliations is not how strong
    // affiliations are meant to be used. They only guarantee that
    // the facet itself is affiliated. This might still be okay
    // to allow navigation closer towards an affiliated domain.
    add_main_domain(GURL(facet.canonical_spec()));
  }

  return base::flat_set<std::string>(std::move(domains));
}

}  // namespace

CrossOriginNavigationObserver::CrossOriginNavigationObserver(
    content::WebContents* web_contents,
    const GURL& initial_url,
    base::span<const affiliations::FacetURI> affiliations,
    base::flat_set<std::string> psl_extension_list,
    base::OnceClosure on_cross_origin_navigation_detected)
    : content::WebContentsObserver(web_contents),
      initial_origin_(url::Origin::Create(initial_url)),
      psl_extension_list_(std::move(psl_extension_list)),
      allowed_main_domains_(BuildAllowedMainDomains(initial_url,
                                                    affiliations,
                                                    psl_extension_list_)),
      on_cross_origin_navigation_detected_(
          std::move(on_cross_origin_navigation_detected)) {
  CHECK(on_cross_origin_navigation_detected_);
}

CrossOriginNavigationObserver::~CrossOriginNavigationObserver() = default;

void CrossOriginNavigationObserver::NavigationEntryCommitted(
    const content::LoadCommittedDetails& load_details) {
  if (!load_details.entry) {
    return;
  }
  if (IsNavigationAllowed(load_details.entry->GetURL())) {
    return;
  }

  NotifyCrossOriginNavigation();
}

bool CrossOriginNavigationObserver::IsNavigationAllowed(const GURL& url) const {
  if (url.scheme() != initial_origin_.scheme() ||
      url.EffectiveIntPort() != initial_origin_.port()) {
    return false;
  }
  std::string domain =
      affiliations::GetExtendedTopLevelDomain(url, psl_extension_list_);
  // An empty domain should not match anything, unless it's the exact same
  // origin as the initial URL (e.g. IP addresses where eTLD+1 is empty).
  if (domain.empty()) {
    return initial_origin_.IsSameOriginWith(url);
  }
  return allowed_main_domains_.contains(domain);
}

void CrossOriginNavigationObserver::NotifyCrossOriginNavigation() {
  CHECK(on_cross_origin_navigation_detected_);
  // Stop observing before running the `OnceClosure` so subsequent navigations
  // cannot trigger it again.
  Observe(nullptr);
  std::move(on_cross_origin_navigation_detected_).Run();
}
