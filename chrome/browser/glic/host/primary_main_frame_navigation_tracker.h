// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_PRIMARY_MAIN_FRAME_NAVIGATION_TRACKER_H_
#define CHROME_BROWSER_GLIC_HOST_PRIMARY_MAIN_FRAME_NAVIGATION_TRACKER_H_

#include <cstdint>

#include "base/containers/flat_set.h"
#include "base/process/kill.h"
#include "content/public/browser/web_contents_observer.h"

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace glic {

// Tracks in-flight cross-document primary-main-frame navigations on an observed
// `WebContents`, updating `HasInFlightNavigation()` before subclass hooks run.
class PrimaryMainFrameNavigationTracker : public content::WebContentsObserver {
 public:
  PrimaryMainFrameNavigationTracker(const PrimaryMainFrameNavigationTracker&) =
      delete;
  PrimaryMainFrameNavigationTracker& operator=(
      const PrimaryMainFrameNavigationTracker&) = delete;

  bool HasInFlightNavigation() const { return !in_flight_ids_.empty(); }

 protected:
  PrimaryMainFrameNavigationTracker();
  ~PrimaryMainFrameNavigationTracker() override;

  void ObservePrimaryContents(content::WebContents* web_contents);

  virtual void OnPrimaryNavigationStarted(
      content::NavigationHandle* navigation_handle) {}
  virtual void OnPrimaryNavigationFinished(
      content::NavigationHandle* navigation_handle) {}
  virtual void OnPrimaryRenderProcessGone(base::TerminationStatus status) {}

 private:
  static bool IsTracked(const content::NavigationHandle* navigation_handle);

  // content::WebContentsObserver:
  void DidStartNavigation(content::NavigationHandle* navigation_handle) final;
  void DidFinishNavigation(content::NavigationHandle* navigation_handle) final;
  void PrimaryMainFrameRenderProcessGone(base::TerminationStatus status) final;

  base::flat_set<int64_t> in_flight_ids_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_PRIMARY_MAIN_FRAME_NAVIGATION_TRACKER_H_
