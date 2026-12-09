// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_TEST_SUPPORT_INITIATOR_CAPTURING_NAVIGATION_OBSERVER_H_
#define CHROME_BROWSER_GLIC_TEST_SUPPORT_INITIATOR_CAPTURING_NAVIGATION_OBSERVER_H_

#include "base/memory/weak_ptr.h"
#include "content/public/test/test_navigation_observer.h"

class GURL;

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace glic {

// TestNavigationObserver that also records whether the observed navigation was
// renderer-initiated, carried an InitiatorNavigationState, and which
// WebContents it finished in.
class InitiatorCapturingNavigationObserver
    : public content::TestNavigationObserver {
 public:
  explicit InitiatorCapturingNavigationObserver(const GURL& target_url);
  ~InitiatorCapturingNavigationObserver() override;

  bool last_is_renderer_initiated() const {
    return last_is_renderer_initiated_;
  }
  bool last_has_initiator_navigation_state() const {
    return last_has_initiator_navigation_state_;
  }
  content::WebContents* last_navigated_web_contents() const {
    return last_navigated_web_contents_.get();
  }

 protected:
  void NavigationOfInterestDidFinish(
      content::NavigationHandle* navigation_handle) override;

 private:
  bool last_is_renderer_initiated_ = false;
  bool last_has_initiator_navigation_state_ = false;
  base::WeakPtr<content::WebContents> last_navigated_web_contents_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_TEST_SUPPORT_INITIATOR_CAPTURING_NAVIGATION_OBSERVER_H_
