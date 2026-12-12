// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/content/public/download_navigation_observer.h"

#include "components/download/public/background_service/navigation_monitor.h"

namespace download {

DownloadNavigationObserver::DownloadNavigationObserver(
    content::WebContents* web_contents,
    NavigationMonitor* navigation_monitor)
    : content::WebContentsObserver(web_contents),
      navigation_monitor_(navigation_monitor ? navigation_monitor->GetWeakPtr()
                                             : nullptr) {}

DownloadNavigationObserver::~DownloadNavigationObserver() {
  if (is_loading_) {
    is_loading_ = false;
    NotifyNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
  }
}

void DownloadNavigationObserver::DidStartLoading() {
  if (is_loading_) {
    return;
  }
  is_loading_ = true;
  NotifyNavigationEvent(NavigationEvent::START_NAVIGATION);
}

void DownloadNavigationObserver::DidStopLoading() {
  if (!is_loading_) {
    return;
  }
  is_loading_ = false;
  NotifyNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
}

void DownloadNavigationObserver::NotifyNavigationEvent(
    NavigationEvent navigation_event) {
  if (!navigation_monitor_) {
    return;
  }
  navigation_monitor_->OnNavigationEvent(navigation_event);
}

}  // namespace download
