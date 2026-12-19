// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DOWNLOAD_CONTENT_PUBLIC_DOWNLOAD_NAVIGATION_OBSERVER_H_
#define COMPONENTS_DOWNLOAD_CONTENT_PUBLIC_DOWNLOAD_NAVIGATION_OBSERVER_H_

#include "base/memory/weak_ptr.h"
#include "components/download/public/background_service/navigation_monitor.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_observer.h"

namespace download {

// Forwards foreground page loading events to download service.
// Each DownloadNavigationObserver is associated with a particular WebContents.
class DownloadNavigationObserver : public content::WebContentsObserver {
 public:
  DownloadNavigationObserver(content::WebContents* web_contents,
                             NavigationMonitor* navigation_monitor);

  DownloadNavigationObserver(const DownloadNavigationObserver&) = delete;
  DownloadNavigationObserver& operator=(const DownloadNavigationObserver&) =
      delete;

  ~DownloadNavigationObserver() override;

 private:
  // content::WebContentsObserver implementation.
  void DidStartLoading() override;
  void DidStopLoading() override;
  void OnVisibilityChanged(content::Visibility visibility) override;

  // Synchronizes `is_reported_loading_` with `is_loading_ && is_visible_` and
  // notifies `navigation_monitor_` on transitions.
  void UpdateReportedLoading();

  // Notifies |navigation_monitor_| about navigation events.
  void NotifyNavigationEvent(NavigationEvent navigation_event);

  // Used to inform the navigation events to download systems. Weak pointer
  // prevents UAF if the `KeyedService` shuts down before this observer is
  // destroyed.
  base::WeakPtr<NavigationMonitor> navigation_monitor_;

  bool is_loading_ = false;
  bool is_visible_ = false;
  // Tracks whether this observer has reported an unmatched `START_NAVIGATION`
  // so destruction always balances it with `NAVIGATION_COMPLETE`.
  bool is_reported_loading_ = false;
};

}  // namespace download

#endif  // COMPONENTS_DOWNLOAD_CONTENT_PUBLIC_DOWNLOAD_NAVIGATION_OBSERVER_H_
