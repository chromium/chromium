// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_CROSS_ORIGIN_NAVIGATION_OBSERVER_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_CROSS_ORIGIN_NAVIGATION_OBSERVER_H_

#include <string>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "content/public/browser/web_contents_observer.h"
#include "url/gurl.h"
#include "url/origin.h"

// Observes web_contents for navigations leaving `initial_url` or
// affiliated domains.
//
// Any change to the `initial_url`'s scheme or port is CrossOrigin.
// Navigation to other domains is allowed if the new domain shares the same
// eTLD+1 (considering the ePSL) with the `initial_url` or any of the affiliated
// domains. The affiliations can come from the credential, and are not
// necessarily `initial_url`'s affiliations.
//
// Observation starts immediately on construction and stops before running the
// callback, so the callback may safely destroy this observer.
class CrossOriginNavigationObserver : public content::WebContentsObserver {
 public:
  CrossOriginNavigationObserver(
      content::WebContents* web_contents,
      const GURL& initial_url,
      base::span<const affiliations::FacetURI> affiliations,
      base::flat_set<std::string> psl_extension_list,
      base::OnceClosure on_cross_origin_navigation_detected);
  ~CrossOriginNavigationObserver() override;

  // content::WebContentsObserver:
  void NavigationEntryCommitted(
      const content::LoadCommittedDetails& load_details) override;

  // Returns true if `url` matches `initial_url`'s scheme and effective port and
  // shares the eTLD+1 with `initial_url` or with an affiliated web facet.
  // If the eTLD+1 cannot be computed (e.g. for IP addresses), it checks exact
  // origin equality.
  bool IsNavigationAllowed(const GURL& url) const;

#if defined(UNIT_TEST)
  void TriggerCrossOriginNavigationForTesting() {
    NotifyCrossOriginNavigation();
  }
#endif

 private:
  void NotifyCrossOriginNavigation();

  // Origin of the initial URL used during initialization.
  const url::Origin initial_origin_;

  // PSL extension list. Necessary for converting `GURL`s into eTLD+1.
  const base::flat_set<std::string> psl_extension_list_;

  // Main domains (eTLD+1 considering `psl_extension_list_`) that are allowed
  // for navigation. Derived from `initial_url` and the provided affiliations
  // (which may come from the credential, not the `initial_url`).
  const base::flat_set<std::string> allowed_main_domains_;

  // Callback which is invoked when cross origin navigation is detected.
  base::OnceClosure on_cross_origin_navigation_detected_;
};

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_CROSS_ORIGIN_NAVIGATION_OBSERVER_H_
