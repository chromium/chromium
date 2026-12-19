// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/content/public/download_navigation_observer.h"

#include "components/download/public/background_service/navigation_monitor.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"

namespace download {

DownloadNavigationObserver::DownloadNavigationObserver(
    content::WebContents* web_contents,
    NavigationMonitor* navigation_monitor)
    : content::WebContentsObserver(web_contents),
      navigation_monitor_(navigation_monitor ? navigation_monitor->GetWeakPtr()
                                             : nullptr),
      is_loading_(web_contents && web_contents->IsLoading()),
      is_visible_(web_contents && web_contents->GetVisibility() !=
                                      content::Visibility::HIDDEN) {
  UpdateReportedLoading();
}

DownloadNavigationObserver::~DownloadNavigationObserver() {
  is_loading_ = false;
  UpdateReportedLoading();
}

void DownloadNavigationObserver::DidStartLoading() {
  is_loading_ = true;
  UpdateReportedLoading();
}

void DownloadNavigationObserver::DidStopLoading() {
  is_loading_ = false;
  UpdateReportedLoading();
}

void DownloadNavigationObserver::OnVisibilityChanged(
    content::Visibility visibility) {
  is_visible_ = visibility != content::Visibility::HIDDEN;
  UpdateReportedLoading();
}

void DownloadNavigationObserver::UpdateReportedLoading() {
  const bool should_report = is_loading_ && is_visible_;
  if (should_report == is_reported_loading_) {
    return;
  }
  is_reported_loading_ = should_report;
  NotifyNavigationEvent(should_report ? NavigationEvent::START_NAVIGATION
                                      : NavigationEvent::NAVIGATION_COMPLETE);
}

void DownloadNavigationObserver::NotifyNavigationEvent(
    NavigationEvent navigation_event) {
  if (!navigation_monitor_) {
    return;
  }
  navigation_monitor_->OnNavigationEvent(navigation_event);
}

}  // namespace download
