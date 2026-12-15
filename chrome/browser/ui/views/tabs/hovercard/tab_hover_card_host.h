// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_HOVERCARD_TAB_HOVER_CARD_HOST_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_HOVERCARD_TAB_HOVER_CARD_HOST_H_

namespace views {
class Widget;
}  // namespace views

class HoverCardAnchorTarget;

// Interface implemented by a tab strip host (such as TabStripRegionView or a
// WebUI tab strip bridge) to supply window, visibility, focus, and sizing
// queries needed by TabHoverCardController without coupling it to a concrete
// Views tab strip class.
class TabHoverCardHost {
 public:
  virtual ~TabHoverCardHost() = default;

  // Returns the widget hosting the tab strip, used for window-scoped event
  // monitoring. May return nullptr if the host is not attached to a widget.
  virtual views::Widget* GetHostWidget() = 0;

  // Returns whether the host window is currently visible on screen. Hover
  // cards are not created when the host is not visible on screen.
  virtual bool IsVisibleOnScreen() const = 0;

  // Returns the width in DIPs used to calculate the hover card show delay for
  // `anchor_target`. For vertical tab strips this is the width of the strip;
  // for horizontal tab strips this is the maximum tab width across the strip.
  virtual int GetShowDelayWidth(
      const HoverCardAnchorTarget* anchor_target) const = 0;

  // Returns whether keyboard focus is currently within the tab strip. Used to
  // avoid dismissing the hover card during tab strip keyboard navigation.
  virtual bool IsTabStripFocused() const = 0;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_HOVERCARD_TAB_HOVER_CARD_HOST_H_
