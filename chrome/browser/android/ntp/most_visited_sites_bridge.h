// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_NTP_MOST_VISITED_SITES_BRIDGE_H_
#define CHROME_BROWSER_ANDROID_NTP_MOST_VISITED_SITES_BRIDGE_H_

#include <stdint.h>

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/android/chrome_jni_headers/MostVisitedSitesBridge_shared_jni.h"
#include "components/prefs/pref_change_registrar.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

class Profile;

namespace ntp_tiles {
class MostVisitedSites;
}  // namespace ntp_tiles

// Provides the list of most visited sites and their thumbnails to Java.
class MostVisitedSitesBridge {
 public:
  explicit MostVisitedSitesBridge(Profile* profile);

  MostVisitedSitesBridge(const MostVisitedSitesBridge&) = delete;
  MostVisitedSitesBridge& operator=(const MostVisitedSitesBridge&) = delete;

  ~MostVisitedSitesBridge();

  void OnHomepageStateChanged();

  void SetObserver(jni_zero::JavaRef<JMostVisitedSitesBridge> j_observer,
                   int32_t num_sites);

  void SetHomepageClient(
      jni_zero::JavaRef<JMostVisitedSites_HomepageClient> j_client);

  bool AddCustomLinkTo(const std::u16string& name,
                       const GURL& url,
                       int32_t pos);

  bool AddCustomLink(const std::u16string& name, const GURL& url);

  bool AssignCustomLink(const GURL& key_url,
                        const std::u16string& j_name,
                        const GURL& url);

  bool DeleteCustomLink(const GURL& key_url);

  bool HasCustomLink(const GURL& key_url);

  bool ReorderCustomLink(const GURL& key_url, int32_t new_pos);

  void AddOrRemoveBlockedUrl(const GURL& url, bool add_url);

  double GetSuggestionScore(const GURL& url);

 private:
  class JavaObserver;

  // Enables the tile types that should be visible for the profile's current
  // NTPShortcuts policy and organization shortcuts pref.
  void UpdateMostVisitedTileTypes();

  std::unique_ptr<JavaObserver> java_observer_;

  std::unique_ptr<ntp_tiles::MostVisitedSites> most_visited_;
  raw_ptr<Profile> profile_;

  // Watches the NTPShortcuts policy and the organization shortcuts pref.
  PrefChangeRegistrar pref_change_registrar_;

  base::WeakPtrFactory<MostVisitedSitesBridge> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_ANDROID_NTP_MOST_VISITED_SITES_BRIDGE_H_
