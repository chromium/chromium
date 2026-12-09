// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/test_support/initiator_capturing_navigation_observer.h"

#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace glic {

InitiatorCapturingNavigationObserver::InitiatorCapturingNavigationObserver(
    const GURL& target_url)
    : content::TestNavigationObserver(target_url) {}

InitiatorCapturingNavigationObserver::~InitiatorCapturingNavigationObserver() =
    default;

void InitiatorCapturingNavigationObserver::NavigationOfInterestDidFinish(
    content::NavigationHandle* navigation_handle) {
  last_is_renderer_initiated_ = navigation_handle->IsRendererInitiated();
  last_has_initiator_navigation_state_ =
      navigation_handle->GetInitiatorNavigationState() != nullptr;
  last_navigated_web_contents_ =
      navigation_handle->GetWebContents()->GetWeakPtr();
}

}  // namespace glic
