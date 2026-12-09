// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/primary_main_frame_navigation_tracker.h"

#include "content/public/browser/navigation_handle.h"

namespace glic {

PrimaryMainFrameNavigationTracker::PrimaryMainFrameNavigationTracker() =
    default;

PrimaryMainFrameNavigationTracker::~PrimaryMainFrameNavigationTracker() =
    default;

void PrimaryMainFrameNavigationTracker::ObservePrimaryContents(
    content::WebContents* web_contents) {
  in_flight_ids_.clear();
  Observe(web_contents);
}

// static
bool PrimaryMainFrameNavigationTracker::IsTracked(
    const content::NavigationHandle* navigation_handle) {
  return navigation_handle && navigation_handle->IsInPrimaryMainFrame() &&
         !navigation_handle->IsSameDocument();
}

void PrimaryMainFrameNavigationTracker::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!IsTracked(navigation_handle)) {
    return;
  }
  in_flight_ids_.insert(navigation_handle->GetNavigationId());
  OnPrimaryNavigationStarted(navigation_handle);
}

void PrimaryMainFrameNavigationTracker::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!IsTracked(navigation_handle)) {
    return;
  }
  in_flight_ids_.erase(navigation_handle->GetNavigationId());
  OnPrimaryNavigationFinished(navigation_handle);
}

void PrimaryMainFrameNavigationTracker::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  in_flight_ids_.clear();
  OnPrimaryRenderProcessGone(status);
}

}  // namespace glic
