// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_TAB_AGENT_TAB_INDICATOR_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_TAB_AGENT_TAB_INDICATOR_VIEW_H_

#include <optional>

#include "chrome/browser/ui/tabs/tab_enums.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/view.h"

namespace gfx {
class Canvas;
}  // namespace gfx

// Renders the leading rounded-square per-tab agent badge (Option 2: left of
// the tab favicon) with the owning agent's icon and optional corner status dot.
class AgentTabIndicatorView : public views::View {
  METADATA_HEADER(AgentTabIndicatorView, views::View)

 public:
  AgentTabIndicatorView();
  AgentTabIndicatorView(const AgentTabIndicatorView&) = delete;
  AgentTabIndicatorView& operator=(const AgentTabIndicatorView&) = delete;
  ~AgentTabIndicatorView() override;

  // Updates the displayed agent indicator state and owning agent icon.
  void SetIndicator(tabs::AgentIndicatorState state,
                    const ui::ImageModel& icon);

  // Returns true when an active agent indicator state is set.
  bool HasIndicator() const {
    return state_ != tabs::AgentIndicatorState::kNone;
  }

  tabs::AgentIndicatorState state() const { return state_; }

 protected:
  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void OnPaint(gfx::Canvas* canvas) override;
  void OnThemeChanged() override;

 private:
  tabs::AgentIndicatorState state_ = tabs::AgentIndicatorState::kNone;
  ui::ImageModel agent_icon_;
  // Cached 12x12 rasterized icon, invalidated when `agent_icon_`, the fallback
  // state, or the theme changes.
  gfx::ImageSkia cached_icon_skia_;
  std::optional<tabs::AgentIndicatorState> cached_fallback_state_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_TAB_AGENT_TAB_INDICATOR_VIEW_H_
