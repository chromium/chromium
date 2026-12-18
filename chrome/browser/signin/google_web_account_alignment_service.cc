// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/google_web_account_alignment_service.h"

#include "base/functional/bind.h"
#include "chrome/browser/metrics/tab_stats/tab_stats_tracker.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"

GoogleWebAccountAlignmentService::GoogleWebAccountAlignmentService(
    Profile& profile,
    PrefService& pref_service,
    signin::IdentityManager& identity_manager,
    signin::AccountPreviewDataService* account_preview_data_service,
    const metrics::ProfileMetricsService& profile_metrics_service,
    metrics::TabStatsTracker* tab_stats_tracker,
    ProfileBrowserCollection* browser_collection)
    : profile_(profile),
      tab_stats_tracker_(tab_stats_tracker),
      browser_collection_(browser_collection),
      recorder_(pref_service,
                identity_manager,
                account_preview_data_service,
                profile_metrics_service,
                base::BindRepeating(
                    &GoogleWebAccountAlignmentService::RecordVisibleTabs,
                    base::Unretained(this))) {
  if (tab_stats_tracker_) {
    tab_stats_tracker_->AddObserverAndSetInitialState(this);
  }
}

GoogleWebAccountAlignmentService::~GoogleWebAccountAlignmentService() = default;

void GoogleWebAccountAlignmentService::Shutdown() {
  if (tab_stats_tracker_) {
    tab_stats_tracker_->RemoveObserver(this);
    tab_stats_tracker_ = nullptr;
  }
  browser_collection_ = nullptr;
  recorder_.Shutdown();
}

void GoogleWebAccountAlignmentService::OnTabVisibilityChanged(
    content::WebContents* web_contents) {
  RecordTabUrl(web_contents);
}

void GoogleWebAccountAlignmentService::OnPrimaryMainFrameNavigationCommitted(
    content::WebContents* web_contents) {
  RecordTabUrl(web_contents);
}

void GoogleWebAccountAlignmentService::RecordVisibleTabs() {
  if (!browser_collection_) {
    return;
  }
  browser_collection_->ForEach([this](BrowserWindowInterface* browser) {
    if (TabStripModel* const tab_strip_model = browser->GetTabStripModel()) {
      for (int i = 0; i < tab_strip_model->count(); ++i) {
        RecordTabUrl(tab_strip_model->GetWebContentsAt(i));
      }
    }
    return true;
  });
}

void GoogleWebAccountAlignmentService::RecordTabUrl(
    content::WebContents* web_contents) {
  if (!web_contents ||
      web_contents->GetVisibility() != content::Visibility::VISIBLE ||
      Profile::FromBrowserContext(web_contents->GetBrowserContext()) !=
          &profile_.get()) {
    return;
  }
  content::RenderFrameHost* primary_main_frame =
      web_contents->GetPrimaryMainFrame();
  if (!primary_main_frame || primary_main_frame->IsErrorDocument()) {
    return;
  }
  recorder_.RecordUrlInteraction(web_contents->GetLastCommittedURL());
}
