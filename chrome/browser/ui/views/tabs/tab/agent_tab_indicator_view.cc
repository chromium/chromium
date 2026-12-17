// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab/agent_tab_indicator_view.h"

#include <optional>
#include <utility>

#include "base/i18n/rtl.h"
#include "chrome/browser/ui/views/tabs/tab/agent_tab_badge_painter.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"

AgentTabIndicatorView::AgentTabIndicatorView() {
  SetCanProcessEventsWithinSubtree(false);
}

AgentTabIndicatorView::~AgentTabIndicatorView() = default;

void AgentTabIndicatorView::SetIndicator(tabs::AgentIndicatorState state,
                                         const ui::ImageModel& icon) {
  const bool state_changed = state_ != state;
  const bool icon_changed = agent_icon_ != icon;
  if (!state_changed && !icon_changed) {
    return;
  }

  state_ = state;
  if (icon_changed) {
    agent_icon_ = icon;
    cached_icon_skia_ = gfx::ImageSkia();
    cached_fallback_state_.reset();
  }
  SchedulePaint();
}

gfx::Size AgentTabIndicatorView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  return gfx::Size(kAgentTabBadgeContainerSize, kAgentTabBadgeContainerSize);
}

void AgentTabIndicatorView::OnPaint(gfx::Canvas* canvas) {
  if (!HasIndicator()) {
    return;
  }

  const ui::ColorProvider* color_provider = GetColorProvider();
  if (!color_provider) {
    return;
  }

  const bool using_fallback = agent_icon_.IsEmpty();
  if (cached_icon_skia_.isNull() ||
      (using_fallback && cached_fallback_state_ != state_)) {
    cached_icon_skia_ =
        RasterizeAgentTabBadgeIcon(agent_icon_, state_, color_provider);
    cached_fallback_state_ =
        using_fallback ? std::make_optional(state_) : std::nullopt;
  }

  const bool is_rtl = base::i18n::IsRTL();
  const gfx::Rect contents = GetContentsBounds();
  const float origin_x =
      contents.x() + (contents.width() - kAgentTabBadgeContainerSize) * 0.5f;
  const float origin_y =
      contents.y() + (contents.height() - kAgentTabBadgeContainerSize) * 0.5f;
  const float badge_x =
      origin_x +
      (is_rtl ? kAgentTabBadgeContainerSize - kAgentTabBadgeSize - 0.5f : 0.5f);
  const gfx::RectF badge_rect(badge_x, origin_y + 0.5f, kAgentTabBadgeSize,
                              kAgentTabBadgeSize);
  PaintAgentTabBadge(canvas, color_provider, badge_rect, cached_icon_skia_,
                     state_, /*mirror_dot_for_rtl=*/is_rtl);
}

void AgentTabIndicatorView::OnThemeChanged() {
  views::View::OnThemeChanged();
  cached_icon_skia_ = gfx::ImageSkia();
  cached_fallback_state_.reset();
}

BEGIN_METADATA(AgentTabIndicatorView)
END_METADATA
