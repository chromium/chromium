// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_GOOGLE_WEB_ACCOUNT_ALIGNMENT_SERVICE_H_
#define CHROME_BROWSER_SIGNIN_GOOGLE_WEB_ACCOUNT_ALIGNMENT_SERVICE_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/metrics/tab_stats/tab_stats_observer.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/browser/google_web_account_alignment_recorder.h"

static_assert(BUILDFLAG(ENABLE_DICE_SUPPORT));

class PrefService;
class Profile;
class ProfileBrowserCollection;

namespace content {
class WebContents;
}  // namespace content

namespace metrics {
class ProfileMetricsService;
class TabStatsTracker;
}  // namespace metrics

namespace signin {
class AccountPreviewDataService;
class IdentityManager;
}  // namespace signin

// Desktop profile service that listens to visible tab transitions and primary
// main-frame navigations via `metrics::TabStatsTracker` for its own regular
// `Profile`, sweeps currently visible tabs before daily metric emission, and
// forwards visible tab URLs to `signin::GoogleWebAccountAlignmentRecorder`.
class GoogleWebAccountAlignmentService : public KeyedService,
                                         public metrics::TabStatsObserver {
 public:
  // `account_preview_data_service`, `tab_stats_tracker`, and
  // `browser_collection` may be null.
  GoogleWebAccountAlignmentService(
      Profile& profile,
      PrefService& pref_service,
      signin::IdentityManager& identity_manager,
      signin::AccountPreviewDataService* account_preview_data_service,
      const metrics::ProfileMetricsService& profile_metrics_service,
      metrics::TabStatsTracker* tab_stats_tracker,
      ProfileBrowserCollection* browser_collection);

  GoogleWebAccountAlignmentService(const GoogleWebAccountAlignmentService&) =
      delete;
  GoogleWebAccountAlignmentService& operator=(
      const GoogleWebAccountAlignmentService&) = delete;

  ~GoogleWebAccountAlignmentService() override;

  const signin::GoogleWebAccountAlignmentRecorder& recorder_for_testing()
      const {
    return recorder_;
  }

  // KeyedService:
  void Shutdown() override;

  // metrics::TabStatsObserver:
  void OnTabVisibilityChanged(content::WebContents* web_contents) override;
  void OnPrimaryMainFrameNavigationCommitted(
      content::WebContents* web_contents) override;

 private:
  void RecordVisibleTabs();
  void RecordTabUrl(content::WebContents* web_contents);

  const raw_ref<Profile> profile_;
  raw_ptr<metrics::TabStatsTracker> tab_stats_tracker_;
  raw_ptr<ProfileBrowserCollection> browser_collection_;
  signin::GoogleWebAccountAlignmentRecorder recorder_;
};

#endif  // CHROME_BROWSER_SIGNIN_GOOGLE_WEB_ACCOUNT_ALIGNMENT_SERVICE_H_
