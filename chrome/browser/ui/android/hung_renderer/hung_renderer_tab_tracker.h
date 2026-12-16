// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_HUNG_RENDERER_HUNG_RENDERER_TAB_TRACKER_H_
#define CHROME_BROWSER_UI_ANDROID_HUNG_RENDERER_HUNG_RENDERER_TAB_TRACKER_H_

#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback.h"

class SkBitmap;

namespace content {
class RenderProcessHost;
class WebContents;
}  // namespace content

// Collects page titles and favicons for tabs sharing a hung renderer process
// and observes those tabs for navigation or destruction while the dialog is
// visible.
class HungRendererTabTracker {
 public:
  struct HungPages {
    HungPages();
    HungPages(HungPages&&) noexcept;
    HungPages& operator=(HungPages&&);
    ~HungPages();

    std::vector<std::u16string> titles;
    std::vector<SkBitmap> favicons;
  };

  // Both closures must be non-null. `on_no_longer_hung` runs when the primary
  // tab becomes responsive or closes; `on_navigation_while_hung` runs when the
  // primary tab navigates while still unresponsive or a secondary tab changes.
  HungRendererTabTracker(base::RepeatingClosure on_no_longer_hung,
                         base::RepeatingClosure on_navigation_while_hung);
  HungRendererTabTracker(const HungRendererTabTracker&) = delete;
  HungRendererTabTracker& operator=(const HungRendererTabTracker&) = delete;
  ~HungRendererTabTracker();

  // Resets previous observations, discovers all tabs backed by non-null
  // `render_process_host` starting from non-null `primary_contents`, observes
  // them, and returns their titles and favicons.
  HungPages CollectAndObserve(content::WebContents* primary_contents,
                              content::RenderProcessHost* render_process_host);

  // Stops observing all tracked tabs.
  void Reset();

 private:
  class AffectedTabObserver;

  void OnTabNoLongerHung();
  void OnTabNavigatedWhileHung();

  base::RepeatingClosure on_no_longer_hung_;
  base::RepeatingClosure on_navigation_while_hung_;
  std::vector<std::unique_ptr<AffectedTabObserver>> tab_observers_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_HUNG_RENDERER_HUNG_RENDERER_TAB_TRACKER_H_
