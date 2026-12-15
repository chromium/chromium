// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_SCRUBBER_TARGET_H_
#define CHROME_BROWSER_UI_TABS_TAB_SCRUBBER_TARGET_H_

#include <optional>

#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"

class BrowserWindowInterface;

// Interface registered via UnownedUserData on BrowserWindowInterface so
// ChromeOS ash::TabScrubber can scrub across tabs without depending directly on
// BrowserView or Views TabStrip internals.
class TabScrubberTarget {
 public:
  DECLARE_USER_DATA(TabScrubberTarget);

  explicit TabScrubberTarget(BrowserWindowInterface& browser);
  TabScrubberTarget(const TabScrubberTarget&) = delete;
  TabScrubberTarget& operator=(const TabScrubberTarget&) = delete;
  virtual ~TabScrubberTarget();

  static TabScrubberTarget* From(BrowserWindowInterface* browser);

  // Returns true if the target currently displays a horizontal tab strip that
  // supports scrubbing.
  virtual bool CanScrub() const = 0;

  // Returns true if the tab strip is currently animating or dragging tabs, in
  // which case an active scrub should be canceled.
  virtual bool IsAnimating() const = 0;

  // Returns the number of tabs in the strip.
  virtual int GetTabCount() const = 0;

  // Returns the bounds of the tab at model `index` in the target's virtual
  // horizontal tab strip coordinate space (mirrored for RTL), or an empty rect
  // if unavailable.
  virtual gfx::Rect GetTabBoundsInStrip(int index) const = 0;

  // Returns the logical contents insets of the tab at model `index`.
  virtual gfx::Insets GetTabContentsInsets(int index) const = 0;

  // Returns the horizontal overlap between adjacent tabs for the tab at model
  // `index`.
  virtual int GetTabOverlap(int index) const = 0;

  // Returns the model index of the tab at `point` in the target's virtual
  // horizontal tab strip coordinate space, or std::nullopt if none matches.
  virtual std::optional<int> GetTabIndexAtPoint(
      const gfx::Point& point) const = 0;

  // Shows or hides the scrub hover highlight on the tab at model `index`.
  virtual void ShowTabHover(int index) = 0;
  virtual void HideTabHover(int index) = 0;

  // Ensures the tab at model `index` (and its split peer container, if any) is
  // scrolled into view during scrubbing.
  virtual void ScrollTabToVisible(int index) = 0;

 private:
  ui::ScopedUnownedUserData<TabScrubberTarget> scoped_unowned_user_data_;
};

#endif  // CHROME_BROWSER_UI_TABS_TAB_SCRUBBER_TARGET_H_
