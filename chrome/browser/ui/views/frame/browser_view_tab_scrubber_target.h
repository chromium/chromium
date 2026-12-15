// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_VIEW_TAB_SCRUBBER_TARGET_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_VIEW_TAB_SCRUBBER_TARGET_H_

#include <optional>

#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/tabs/tab_scrubber_target.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"

class BrowserView;
class TabStrip;
class TabView;

namespace views {
class View;
}

// Views implementation of TabScrubberTarget backed by BrowserView, supporting
// both the legacy horizontal TabStrip and the unified TabStripView.
class BrowserViewTabScrubberTarget : public TabScrubberTarget {
 public:
  explicit BrowserViewTabScrubberTarget(BrowserView& browser_view);
  BrowserViewTabScrubberTarget(const BrowserViewTabScrubberTarget&) = delete;
  BrowserViewTabScrubberTarget& operator=(const BrowserViewTabScrubberTarget&) =
      delete;
  ~BrowserViewTabScrubberTarget() override;

  // TabScrubberTarget:
  bool CanScrub() const override;
  bool IsAnimating() const override;
  int GetTabCount() const override;
  gfx::Rect GetTabBoundsInStrip(int index) const override;
  gfx::Insets GetTabContentsInsets(int index) const override;
  int GetTabOverlap(int index) const override;
  std::optional<int> GetTabIndexAtPoint(const gfx::Point& point) const override;
  void ShowTabHover(int index) override;
  void HideTabHover(int index) override;
  void ScrollTabToVisible(int index) override;

 private:
  views::View* GetTabStripView() const;
  TabStrip* GetLegacyTabStrip() const;
  TabView* GetUnifiedTabViewAt(int index) const;

  const raw_ref<BrowserView> browser_view_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_VIEW_TAB_SCRUBBER_TARGET_H_
