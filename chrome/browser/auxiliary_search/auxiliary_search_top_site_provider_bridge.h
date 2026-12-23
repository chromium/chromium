// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AUXILIARY_SEARCH_AUXILIARY_SEARCH_TOP_SITE_PROVIDER_BRIDGE_H_
#define CHROME_BROWSER_AUXILIARY_SEARCH_AUXILIARY_SEARCH_TOP_SITE_PROVIDER_BRIDGE_H_

#include <memory>

#include "base/containers/flat_set.h"
#include "base/gtest_prod_util.h"
#include "chrome/browser/auxiliary_search/jni_headers/AuxiliarySearchTopSiteProviderBridge_shared_jni.h"
#include "components/ntp_tiles/most_visited_sites.h"
#include "components/ntp_tiles/ntp_tile.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// AuxiliarySearchTopSiteProviderBridge is responsible for providing top sites
// information for the auxiliary search.
class AuxiliarySearchTopSiteProviderBridge
    : public ntp_tiles::MostVisitedSites::Observer {
 public:
  AuxiliarySearchTopSiteProviderBridge(
      std::unique_ptr<ntp_tiles::MostVisitedSites> most_visited_sites,
      base::flat_set<GURL> excluded_urls);

  AuxiliarySearchTopSiteProviderBridge(
      const AuxiliarySearchTopSiteProviderBridge&) = delete;
  AuxiliarySearchTopSiteProviderBridge& operator=(
      const AuxiliarySearchTopSiteProviderBridge&) = delete;

  ~AuxiliarySearchTopSiteProviderBridge() override;

  // Sets an observer and immediately fetches the current most visited sites
  // suggestions.
  void SetObserverAndTrigger(
      jni_zero::JavaRef<JAuxiliarySearchTopSiteProviderBridge> j_ref_obj);

  // Starts a fetch of the current most visited sites suggestions.
  void GetMostVisitedSites() const;

 private:
  FRIEND_TEST_ALL_PREFIXES(AuxiliarySearchTopSiteProviderBridgeTest,
                           AddAndRemoveObservers);

  void RemoveObserver();

  // ntp_tiles::MostVisitedSites::Observer implementation.
  void OnURLsAvailable(
      bool is_user_triggered,
      const std::map<ntp_tiles::SectionType, ntp_tiles::NTPTilesVector>&
          sections) override;
  void OnIconMadeAvailable(const GURL& site_url) override;

  jni_zero::ScopedJavaGlobalRef<JAuxiliarySearchTopSiteProviderBridge>
      observer_;
  bool is_observing_ = false;

  std::unique_ptr<ntp_tiles::MostVisitedSites> most_visited_sites_;

  const base::flat_set<GURL> excluded_urls_;
};

#endif  // CHROME_BROWSER_AUXILIARY_SEARCH_AUXILIARY_SEARCH_TOP_SITE_PROVIDER_BRIDGE_H_
