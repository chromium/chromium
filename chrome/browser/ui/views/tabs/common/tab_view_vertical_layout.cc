// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_view_vertical_layout.h"

#include "chrome/browser/glic/browser_ui/tab_underline_view.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab/agent_tab_badge_painter.h"
#include "chrome/browser/ui/views/tabs/tab/agent_tab_indicator_view.h"
#include "chrome/browser/ui/views/tabs/tab/alert_indicator_button.h"
#include "chrome/browser/ui/views/tabs/tab/tab_close_button.h"
#include "chrome/browser/ui/views/tabs/tab/tab_icon.h"
#include "chrome/browser/ui/views/tabs/tab/tab_title.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "ui/views/view_utils.h"

namespace {
constexpr int kIconDesignWidth = 16;
constexpr int kTitleMinWidth = 10;
constexpr int kHorizontalInset = 8;
constexpr int kDefaultPadding = 4;
}  // namespace

TabViewVerticalLayout::TabViewVerticalLayout() = default;
TabViewVerticalLayout::~TabViewVerticalLayout() = default;

void TabViewVerticalLayout::OnInstalled(views::View* host) {
  TabView::LayoutManager::OnInstalled(host);
  tab_children_configs_ = {
      TabChildConfig(TabView().close_button_, kIconDesignWidth, kDefaultPadding,
                     /*align_leading=*/false,
                     /*expand=*/false),
      TabChildConfig(TabView().alert_indicator_, kIconDesignWidth,
                     kDefaultPadding,
                     /*align_leading=*/false,
                     /*expand=*/false,
                     /*decorate_on_collapse=*/true),
      TabChildConfig(TabView().agent_indicator_, kAgentTabBadgeContainerSize,
                     kDefaultPadding,
                     /*align_leading=*/true,
                     /*expand=*/false),
      TabChildConfig(TabView().icon_, kIconDesignWidth, kHorizontalInset,
                     /*align_leading=*/true,
                     /*expand=*/false),
      TabChildConfig(TabView().title_, kTitleMinWidth, kDefaultPadding,
                     /*align_leading=*/true,
                     /*expand=*/true)};
}

gfx::Size TabViewVerticalLayout::GetPreferredSize(
    const views::View* host) const {
  return GetPreferredSize(host, views::SizeBounds());
}

gfx::Size TabViewVerticalLayout::GetPreferredSize(
    const views::View* host,
    const views::SizeBounds& available_size) const {
  return gfx::Size(
      available_size.width().value_or(
          tabs::kVerticalTabStripUncollapsedMaxWidth),
      GetLayoutConstant(TabView().pinned_
                            ? LayoutConstant::kVerticalTabPinnedHeight
                            : LayoutConstant::kVerticalTabHeight));
}

views::ProposedLayout TabViewVerticalLayout::CalculateProposedLayout(
    const views::SizeBounds& size_bounds) const {
  views::ProposedLayout layouts;
  layouts.host_size = GetPreferredSize(host_view(), size_bounds);
  const int width = layouts.host_size.width();
  const int height = layouts.host_size.height();

  gfx::Rect bounds_remaining = gfx::Rect(layouts.host_size);
  bounds_remaining.Inset(TabView().tab_styling()->GetContentsInsets());

  // If the tab is collapsed but animating with a wider width then we shouldn't
  // center the contents.
  const bool is_centered = (TabView().pinned_ || TabView().collapsed_) &&
                           !TabView().IsInExpandOnHover(width);

  int placed_children = 0;
  for (const auto& child : tab_children_configs_) {
    const bool can_render_child =
        is_centered
            ? (placed_children == 0)
            : (child.min_width + child.padding < bounds_remaining.width() ||
               placed_children < 2);
    const bool is_child_visible = IsChildVisible(child.view, width);
    if (is_child_visible && can_render_child) {
      layouts.child_layouts.emplace_back(
          child.view.get(), is_child_visible,
          GetChildBounds(bounds_remaining, child, is_centered));

      if (!is_centered) {
        bounds_remaining.Inset(
            child.align_leading
                ? gfx::Insets().set_left(child.padding + child.min_width)
                : gfx::Insets().set_right(child.padding + child.min_width));
      }

      placed_children += 1;
    } else if (child.decorate_on_collapse) {
      layouts.child_layouts.emplace_back(
          child.view.get(), is_child_visible,
          gfx::Rect(width / 2, height / 2, 0, 0));
    } else {
      layouts.child_layouts.emplace_back(
          child.view.get(), is_child_visible,
          gfx::Rect(bounds_remaining.x(), bounds_remaining.y(), 0, 0));
    }
  }

  if (TabView().glic_tab_underline_view_) {
    const gfx::Rect glic_bounds =
        gfx::Rect(0, 0, 2 * glic::TabUnderlineView::kEffectThickness, height);
    layouts.child_layouts.emplace_back(
        TabView().glic_tab_underline_view_.get(),
        TabView().glic_tab_underline_view_->GetVisible(), glic_bounds);
  }

  return layouts;
}

gfx::Rect TabViewVerticalLayout::GetChildBounds(const gfx::Rect& container,
                                                const TabChildConfig& config,
                                                const bool center) const {
  int preferred_width;
  int preferred_height;
  if (config.expand) {
    preferred_width = container.width() - config.padding;
    // The only expandable view is the views::Label. Just get the line height to
    // make calculating bounds cheaper.
    views::Label* label = views::AsViewClass<views::Label>(config.view);
    CHECK(label);
    preferred_height = label->GetLineHeight();
  } else {
    const gfx::Size preferred_size = config.view->GetPreferredSize();
    preferred_width = preferred_size.width();
    preferred_height = preferred_size.height();
  }

  // Some icons have larger sizes to account for decoration. Make a distinction
  // between the design width and the actual width.
  const int design_width =
      config.expand ? container.width() - config.padding : config.min_width;

  int x = container.x();
  if (center) {
    x += 0.5 * (container.width() - preferred_width);
  } else if (config.align_leading) {
    x += 0.5 * (design_width - preferred_width);
  } else {
    x += container.width() - 0.5 * (design_width + preferred_width);
  }
  const int y = container.y() + 0.5 * (container.height() - preferred_height);

  return gfx::Rect(x, y, preferred_width, preferred_height);
}

bool TabViewVerticalLayout::IsChildVisible(const views::View* child_view,
                                           const int width) const {
  if (child_view == TabView().title_) {
    // Pinned titles should be visible in the expand on hover state when the
    // width is sufficient to show the title.
    return !TabView().pinned_ || TabView().IsInExpandOnHover(width);
  }

  if (child_view == TabView().alert_indicator_) {
    const std::optional<tabs::TabAlert> current_alert_state =
        TabView().alert_indicator_->showing_alert_state();
    if (TabView().glic_tab_underline_view_ &&
        (current_alert_state == tabs::TabAlert::kGlicAccessing ||
         current_alert_state == tabs::TabAlert::kGlicSharing ||
         current_alert_state == tabs::TabAlert::kAiModeSharing)) {
      return false;
    }
    return current_alert_state.has_value();
  }

  if (child_view == TabView().agent_indicator_) {
    if (!TabView().agent_indicator_->HasIndicator()) {
      return false;
    }
    const bool has_favicon = TabView().data().should_display_favicon;
    const bool is_centered = (TabView().pinned_ || TabView().collapsed_) &&
                             !TabView().IsInExpandOnHover(width);
    if (is_centered) {
      // Favicon takes priority over the leading agent badge in single-slot
      // pinned/collapsed vertical tabs.
      return !has_favicon && !IsChildVisible(TabView().alert_indicator_, width);
    }
    const int contents_width =
        width - TabView().tab_styling()->GetContentsInsets().width();
    int trailing_children = 0;
    if (IsChildVisible(TabView().close_button_, width)) {
      ++trailing_children;
    }
    if (IsChildVisible(TabView().alert_indicator_, width)) {
      ++trailing_children;
    }
    const int remaining_width =
        contents_width -
        trailing_children * (kIconDesignWidth + kDefaultPadding);
    constexpr int kMinWidthForAgentAndFavicon =
        kAgentTabBadgeContainerSize + kDefaultPadding + kIconDesignWidth +
        kHorizontalInset;
    if (has_favicon && (trailing_children > 0
                            ? remaining_width <= kMinWidthForAgentAndFavicon
                            : remaining_width < kMinWidthForAgentAndFavicon)) {
      return false;
    }
    return true;
  }

  if (child_view == TabView().icon_) {
    return !TabView().pinned_ ||
           !IsChildVisible(TabView().alert_indicator_, width);
  }

  if (child_view == TabView().close_button_) {
    if (TabView().pinned_) {
      return false;
    }
    if (!TabView().active_ && TabView().data().agent_activity_state ==
                                  tabs::AgentActivityState::kWorking) {
      return false;
    }

    // When uncollapsing the tabstrip, intentionally start showing the close
    // button on active non-hovered tabs a little bit sooner than reaching the
    // uncollapsed min width, because otherwise the close buttons in a grouped
    // split tab will visibly show up at different times due to rounding.
    constexpr int kUncollapsedMinWidthThreshold = 3;

    const bool hovered_or_focused =
        TabView().IsHovering() || TabView().HasFocus() ||
        (TabView().close_button_ && TabView().close_button_->HasFocus());
    if (width <
        TabView().UncollapsedMinWidth() - kUncollapsedMinWidthThreshold) {
      return TabView().active_ && hovered_or_focused;
    }

    return TabView().active_ || hovered_or_focused;
  }

  NOTREACHED() << "Unknown tab child view";
}
