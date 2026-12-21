// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_view_horizontal_layout.h"

#include <algorithm>

#include "base/check.h"
#include "base/check_op.h"
#include "base/time/time.h"
#include "chrome/browser/glic/browser_ui/tab_underline_view.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab/agent_tab_indicator_view.h"
#include "chrome/browser/ui/views/tabs/tab/alert_indicator_button.h"
#include "chrome/browser/ui/views/tabs/tab/tab_close_button.h"
#include "chrome/browser/ui/views/tabs/tab/tab_icon.h"
#include "chrome/browser/ui/views/tabs/tab/tab_title.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "content/public/browser/navigation_controller.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/favicon_size.h"
#include "ui/views/view_utils.h"

namespace {
// When the content's width of the tab shrinks to below this size we should
// hide the close button on inactive tabs. Any smaller and they're too easy
// to hit on accident.
static constexpr int kMinimumContentsWidthForCloseButtons = 68;
static constexpr int kTouchMinimumContentsWidthForCloseButtons = 100;

// Additional padding of close button to the right of the tab
// indicator when `extra_alert_indicator_padding` is true.
constexpr int kTabAlertIndicatorCloseButtonPaddingAdjustmentTouchUI = 8;
constexpr int kTabAlertIndicatorCloseButtonPaddingAdjustment = 4;

// Horizontal gap between the leading agent indicator badge and the tab favicon.
constexpr int kAgentIndicatorToFaviconGap = 4;

// Returns the coordinate for an object of size `item_size` centered in a region
// of size `size`, biasing towards placing any extra space ahead of the object.
int Center(int size, int item_size) {
  int extra_space = size - item_size;
  // Integer division below truncates, thus effectively "rounding toward zero";
  // to always place extra space ahead of the object, we want to round towards
  // positive infinity, which means we need to bias the division only when the
  // size difference is positive.  (Adding one unconditionally will stack with
  // the truncation if `extra_space` is negative, resulting in off-by-one
  // errors.)
  if (extra_space > 0) {
    ++extra_space;
  }
  return extra_space / 2;
}
}  // namespace

TabViewHorizontalLayout::TabViewHorizontalLayout() : title_animation_(this) {
  title_animation_.SetDuration(base::Milliseconds(100));
}
TabViewHorizontalLayout::~TabViewHorizontalLayout() = default;

void TabViewHorizontalLayout::OnTabClosing() {
  center_icon_override_ =
      CalculateChildVisibilities(TabView().width(),
                                 TabView().GetContentsBounds().width())
          .center_icon;
}

void TabViewHorizontalLayout::AnimationEnded(const gfx::Animation* animation) {
  CHECK_EQ(animation, &title_animation_);
  TabView().title_->SetBoundsRect(target_title_bounds_);
}

void TabViewHorizontalLayout::AnimationProgressed(
    const gfx::Animation* animation) {
  CHECK_EQ(animation, &title_animation_);
  TabView().title_->SetBoundsRect(GetCurrentTitleBounds());
}

gfx::Size TabViewHorizontalLayout::GetPreferredSize(
    const views::View* host) const {
  return GetPreferredSize(host, views::SizeBounds());
}

gfx::Size TabViewHorizontalLayout::GetPreferredSize(
    const views::View* host,
    const views::SizeBounds& available_size) const {
  const int preferred_width =
      TabView().pinned_
          ? TabView().tab_styling()->tab_style()->GetPinnedWidth(
                TabView().split())
          : TabView().tab_styling()->tab_style()->GetStandardWidth(
                TabView().split());
  const int minimum_width =
      TabView().IsClosing() ? 0 : TabView().GetMinimumSize().width();
  const int width = std::clamp(available_size.width().value_or(preferred_width),
                               minimum_width, preferred_width);
  return gfx::Size(width,
                   TabView().tab_styling()->tab_style()->GetStandardHeight());
}

views::ProposedLayout TabViewHorizontalLayout::CalculateProposedLayout(
    const views::SizeBounds& size_bounds) const {
  const gfx::Size preferred_size = GetPreferredSize(host_view());
  const int minimum_width =
      TabView().IsClosing() ? 0 : TabView().GetMinimumSize().width();
  // Avoid clamping to `preferred_size.width()` so a tab animating down from
  // unsplit width into a split lays out its contents at its live width.
  const int width = std::max(
      size_bounds.width().value_or(preferred_size.width()), minimum_width);
  const int height = preferred_size.height();

  views::ProposedLayout layouts;
  layouts.host_size = gfx::Size(width, height);
  gfx::Rect contents_rect = gfx::Rect(layouts.host_size);
  contents_rect.Inset(TabView().GetInsets());

  auto [showing_icon, showing_agent_indicator, showing_alert_indicator,
        showing_close_button, show_title, center_icon,
        extra_alert_indicator_padding] =
      CalculateChildVisibilities(width, contents_rect.width());

  const int start = contents_rect.x();

  // Position the underline under the tab contents.
  if (TabView().glic_tab_underline_view_) {
    constexpr int kGlicUnderlineYOffset = 8;
    gfx::Rect glic_bounds =
        contents_rect + gfx::Vector2d(0, kGlicUnderlineYOffset);
    // Use the full width of the tab in order to accommodate small tab sizes
    // where the width of the contents bounds is 0.
    glic_bounds.set_x(0);
    glic_bounds.set_width(width);
    layouts.child_layouts.emplace_back(
        TabView().glic_tab_underline_view_.get(),
        TabView().glic_tab_underline_view_->GetVisible(), glic_bounds);
  }

  gfx::Rect agent_indicator_bounds;
  if (showing_agent_indicator) {
    const gfx::Size badge_size = TabView().agent_indicator_->GetPreferredSize();
    const int x = center_icon ? Center(width, badge_size.width()) : start;
    const int y =
        contents_rect.y() + Center(contents_rect.height(), badge_size.height());
    agent_indicator_bounds =
        gfx::Rect(x, y, badge_size.width(), badge_size.height());
  }
  layouts.child_layouts.emplace_back(TabView().agent_indicator_.get(),
                                     showing_agent_indicator,
                                     agent_indicator_bounds);

  // The bounds for the favicon will include extra width for the attention
  // indicator, but visually it will be smaller at kFaviconSize wide.
  gfx::Rect favicon_bounds(start, contents_rect.y(), 0, 0);
  if (showing_icon) {
    if (center_icon) {
      // When centering the favicon, the favicon is allowed to escape the normal
      // contents rect.
      favicon_bounds.set_x(Center(width, gfx::kFaviconSize));
    } else if (showing_agent_indicator) {
      favicon_bounds.set_x(agent_indicator_bounds.right() +
                           kAgentIndicatorToFaviconGap);
    }

    // Add space for insets outside the favicon bounds.
    favicon_bounds -= gfx::Vector2d(TabView().icon_->GetInsets().left(),
                                    TabView().icon_->GetInsets().top());
    favicon_bounds.set_size(TabView().icon_->GetPreferredSize());
  }
  layouts.child_layouts.emplace_back(TabView().icon_.get(), showing_icon,
                                     favicon_bounds);

  const int after_title_padding =
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);

  int close_x = contents_rect.right();
  gfx::Rect close_button_bounds;
  if (showing_close_button) {
    // The visible size is the button's hover shape size. The actual size
    // includes the border insets for the button.
    const int close_button_visible_size =
        GetLayoutConstant(LayoutConstant::kTabCloseButtonSize);
    const gfx::Size close_button_actual_size =
        TabView().close_button_->GetPreferredSize();

    // The close button is vertically centered in the contents_rect.
    const int top =
        contents_rect.y() +
        Center(contents_rect.height(), close_button_actual_size.height());

    // The visible part of the close button should be placed against the
    // right of the contents rect unless the tab is so small that it would
    // overflow the left side of the contents_rect, in that case it will be
    // placed in the middle of the tab.
    const int visible_left =
        (center_icon && features::IsTabStripDeclutterEnabled())
            ? Center(width, close_button_visible_size)
            : std::max(close_x - close_button_visible_size,
                       Center(width, close_button_visible_size));

    // Offset the new bounds rect by the extra padding in the close button.
    const int non_visible_left_padding =
        (close_button_actual_size.width() - close_button_visible_size) / 2;

    close_button_bounds =
        gfx::Rect(gfx::Point(visible_left - non_visible_left_padding, top),
                  close_button_actual_size);
    close_x = visible_left - after_title_padding;
  }
  layouts.child_layouts.emplace_back(TabView().close_button_.get(),
                                     showing_close_button, close_button_bounds);

  gfx::Rect alert_indicator_bounds;
  if (showing_alert_indicator) {
    int right = contents_rect.right();
    if (showing_close_button) {
      right = close_x;
      if (extra_alert_indicator_padding) {
        right -= ui::TouchUiController::Get()->touch_ui()
                     ? kTabAlertIndicatorCloseButtonPaddingAdjustmentTouchUI
                     : kTabAlertIndicatorCloseButtonPaddingAdjustment;
      }
    }
    const gfx::Size image_size = TabView().alert_indicator_->GetPreferredSize();
    alert_indicator_bounds = gfx::Rect(
        std::max(contents_rect.x(), right - image_size.width()),
        contents_rect.y() + Center(contents_rect.height(), image_size.height()),
        image_size.width(), image_size.height());
    if (center_icon) {
      // When centering the alert icon, it is allowed to escape the normal
      // contents rect.
      alert_indicator_bounds.set_x(
          Center(width, alert_indicator_bounds.width()));
    }
  }
  layouts.child_layouts.emplace_back(TabView().alert_indicator_.get(),
                                     showing_alert_indicator,
                                     alert_indicator_bounds);

  // Size the title to fill the remaining width and use all available height.
  gfx::Rect title_bounds;
  if (show_title) {
    int title_left = start;
    if (showing_icon) {
      // When computing the spacing from the favicon, don't count the actual
      // icon view width (which will include extra room for the alert
      // indicator), but rather the normal favicon width which is what it will
      // look like.
      const int after_favicon =
          favicon_bounds.x() + TabView().icon_->GetInsets().left() +
          gfx::kFaviconSize +
          GetLayoutConstant(LayoutConstant::kTabPreTitlePadding);
      title_left = std::max(title_left, after_favicon);
    } else if (showing_agent_indicator) {
      const int after_agent_indicator =
          agent_indicator_bounds.right() +
          GetLayoutConstant(LayoutConstant::kTabPreTitlePadding);
      title_left = std::max(title_left, after_agent_indicator);
    }
    int title_right = contents_rect.right();
    if (showing_alert_indicator) {
      title_right = alert_indicator_bounds.x() - after_title_padding;
    } else if (showing_close_button) {
      // `close_x` is already offset by `after_title_padding` from the close
      // button's visible left edge; subtract it again for a total gap of
      // `2 * kTabAfterTitlePadding` between the title and close button.
      title_right = close_x - after_title_padding;
    }
    const int title_width = std::max(title_right - title_left, 0);
    // The Label will automatically center the font's cap height within the
    // provided vertical space.
    title_bounds = gfx::Rect(title_left, 0, title_width, height);
    show_title = title_width > 0;
  }
  layouts.child_layouts.emplace_back(TabView().title_.get(), show_title,
                                     title_bounds);

  return layouts;
}

void TabViewHorizontalLayout::LayoutImpl() {
  views::ProposedLayout layout = GetProposedLayout(host_view()->size());

  const bool was_showing_icon = showing_icon_;
  const views::ChildLayout* icon_layout =
      layout.GetLayoutFor(TabView().icon_.get());
  CHECK(icon_layout);
  showing_icon_ = icon_layout->visible;

  views::ChildLayout* title_layout =
      layout.GetLayoutFor(TabView().title_.get());
  CHECK(title_layout);

  const gfx::Rect target_title_bounds =
      title_layout->visible ? title_layout->bounds : gfx::Rect();

  if (target_title_bounds != target_title_bounds_) {
    target_title_bounds_ = target_title_bounds;
    const bool was_showing_title = TabView().title_->GetVisible();
    const gfx::Rect current_title_bounds = TabView().title_->bounds();
    if (was_showing_icon == showing_icon_ || !was_showing_title ||
        current_title_bounds.IsEmpty() || target_title_bounds.IsEmpty() ||
        current_title_bounds == target_title_bounds ||
        !gfx::Animation::ShouldRenderRichAnimation()) {
      title_animation_.Stop();
    } else {
      start_title_bounds_ = current_title_bounds;
      title_animation_.Stop();
      title_animation_.Start();
    }
  }

  if (title_animation_.is_animating()) {
    title_layout->bounds = GetCurrentTitleBounds();
  }

  ApplyLayout(layout);
}

TabViewHorizontalLayout::ChildVisibilities
TabViewHorizontalLayout::CalculateChildVisibilities(int width,
                                                    int available_width) const {
  ChildVisibilities icon_visibilities;
  auto& [showing_icon, showing_agent_indicator, showing_alert_indicator,
         showing_close_button, show_title, center_icon,
         extra_alert_indicator_padding] = icon_visibilities;

  // When a tab is less than its minimum inactive width it's implied that it's
  // closing, but some favicon functionality can escape the bounds of the tab
  // causing artifacts. Fix this by explicitly disabling the visibility of the
  // views in the tab if the width is such that it is collapsed.
  if (width < TabView().tab_styling()->tab_style()->GetMinimumInactiveWidth()) {
    return icon_visibilities;
  }

  const bool has_favicon = TabView().data().should_display_favicon;
  const bool has_agent_indicator = TabView().agent_indicator_->HasIndicator();
  bool has_alert_icon =
      TabView().alert_indicator_->showing_alert_state().has_value();
  std::optional<tabs::TabAlert> current_alert_state =
      TabView().alert_indicator_->showing_alert_state();
  if (TabView().glic_tab_underline_view_ &&
      (current_alert_state == tabs::TabAlert::kGlicAccessing ||
       current_alert_state == tabs::TabAlert::kGlicSharing ||
       current_alert_state == tabs::TabAlert::kAiModeSharing)) {
    // Tab underlines for glic multitab replace `alert_indicator_` as the
    // UI indicator for sharing. In this case, ensure the alert indicator is
    // hidden.
    has_alert_icon = false;
  }

  if (TabView().pinned_) {
    // When the tab is pinned, only one icon fits: alert icon takes priority,
    // followed by the favicon, then the leading agent badge if no favicon is
    // shown. The close button is never shown.
    showing_alert_indicator = has_alert_icon;
    showing_icon = has_favicon && !has_alert_icon;
    showing_agent_indicator =
        has_agent_indicator && !showing_alert_indicator && !showing_icon;
    showing_close_button = false;

    show_title = false;
    center_icon = true;

    // While animating to or from the pinned state, pinned tabs are rendered as
    // normal tabs. Force the extra padding on so the favicon doesn't jitter
    // left and then back right again as it resizes through layout regimes.
    extra_alert_indicator_padding = true;
    return icon_visibilities;
  }

  const bool touch_ui = ui::TouchUiController::Get()->touch_ui();
  const int extra_alert_padding =
      touch_ui ? kTabAlertIndicatorCloseButtonPaddingAdjustmentTouchUI
               : kTabAlertIndicatorCloseButtonPaddingAdjustment;
  const int favicon_width = gfx::kFaviconSize;
  const int agent_indicator_width =
      TabView().agent_indicator_->GetPreferredSize().width();
  const int alert_icon_width =
      TabView().alert_indicator_->GetPreferredSize().width();
  // In case of touch optimized UI, the close button has an extra padding on the
  // left that needs to be considered.
  const int close_button_width =
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const bool large_enough_for_close_button =
      available_width >= (touch_ui ? kTouchMinimumContentsWidthForCloseButtons
                                   : kMinimumContentsWidthForCloseButtons);

  const bool declutter_eligible =
      features::IsTabStripDeclutterEnabled() &&
      !(TabView().IsHovering() || TabView().HasFocus() ||
        (TabView().close_button_ && TabView().close_button_->HasFocus()));

  bool should_show_close_button = true;
#if BUILDFLAG(IS_CHROMEOS)
  // Hide tab close button for OnTask if locked. Only applicable for non-web
  // browser scenarios.
  const TabCollectionNode* collection_node = TabView().collection_node();
  if (collection_node && collection_node->GetController()) {
    should_show_close_button =
        !collection_node->GetController()->IsLockedForOnTask();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  if (!TabView().active_ && TabView().data().agent_activity_state ==
                                tabs::AgentActivityState::kWorking) {
    should_show_close_button = false;
  }

  if (TabView().active_) {
    const bool active_tab_declutter_eligible =
        declutter_eligible &&
        features::IsTabStripDeclutterActiveTabCloseHideEnabled();
    if (!active_tab_declutter_eligible) {
      // Close button is shown on active tabs regardless of the size.
      showing_close_button = should_show_close_button;
      if (showing_close_button) {
        available_width -= close_button_width;
      }
    }

    const int alert_padding =
        showing_close_button && large_enough_for_close_button
            ? extra_alert_padding
            : 0;
    showing_alert_indicator =
        has_alert_icon && alert_icon_width + alert_padding <= available_width;
    if (showing_alert_indicator) {
      available_width -= alert_icon_width + alert_padding;
    }

    showing_icon = has_favicon && favicon_width <= available_width;
    if (showing_icon) {
      available_width -= favicon_width;
    }

    const int needed_agent_width =
        agent_indicator_width +
        (showing_icon ? kAgentIndicatorToFaviconGap : 0);
    showing_agent_indicator =
        has_agent_indicator && needed_agent_width <= available_width;
    if (showing_agent_indicator) {
      available_width -= needed_agent_width;
    }

    if (active_tab_declutter_eligible) {
      const int needed_close_width =
          close_button_width +
          (showing_alert_indicator && large_enough_for_close_button
               ? extra_alert_padding
               : 0);
      showing_close_button = should_show_close_button &&
                             ((!showing_alert_indicator && !showing_icon &&
                               !showing_agent_indicator) ||
                              needed_close_width <= available_width);
      if (showing_close_button) {
        available_width -= needed_close_width;
      }
    }
  } else {
    showing_alert_indicator =
        has_alert_icon && alert_icon_width <= available_width;
    if (showing_alert_indicator) {
      available_width -= alert_icon_width;
    }

    showing_icon = has_favicon && favicon_width <= available_width;
    if (showing_icon) {
      available_width -= favicon_width;
    }

    const int needed_agent_width =
        agent_indicator_width +
        (showing_icon ? kAgentIndicatorToFaviconGap : 0);
    showing_agent_indicator =
        has_agent_indicator && needed_agent_width <= available_width;
    if (showing_agent_indicator) {
      available_width -= needed_agent_width;
    }

    showing_close_button =
        should_show_close_button && large_enough_for_close_button &&
        !(declutter_eligible &&
          features::IsTabStripDeclutterInactiveTabCloseHideEnabled() &&
          available_width <=
              features::kTabStripDeclutterMaxTabWidthForCloseHide.Get());
    if (showing_close_button) {
      available_width -= close_button_width;
      if (showing_alert_indicator && large_enough_for_close_button) {
        available_width -= extra_alert_padding;
      }
      if (showing_agent_indicator && available_width < 0) {
        showing_agent_indicator = false;
        available_width += needed_agent_width;
      }
    }

    // If no other controls are visible, show the alert icon, favicon, or
    // leading agent badge even though we don't have enough space. We'll clip
    // the icon in PaintChildren().
    if (!showing_close_button && !showing_alert_indicator && !showing_icon &&
        !showing_agent_indicator) {
      showing_alert_indicator = has_alert_icon;
      showing_icon = !showing_alert_indicator && has_favicon;
      showing_agent_indicator =
          !showing_alert_indicator && !showing_icon && has_agent_indicator;

      // See comments near top of function on why this conditional is here.
      if (showing_alert_indicator || showing_icon || showing_agent_indicator) {
        center_icon = true;
      }
    }
  }

  if (features::IsTabStripDeclutterEnabled()) {
    const int max_width_to_center_icon =
        GetLayoutConstant(LayoutConstant::kTabPreTitlePadding) +
        GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);

    const int num_icons_showing = showing_icon + showing_agent_indicator +
                                  showing_alert_indicator +
                                  showing_close_button;

    if (available_width < max_width_to_center_icon && num_icons_showing == 1) {
      center_icon = true;
    }
  }

  extra_alert_indicator_padding = showing_alert_indicator &&
                                  showing_close_button &&
                                  large_enough_for_close_button;

  if (center_icon_override_.has_value()) {
    center_icon = center_icon_override_.value();
  }

  show_title = !(features::IsTabStripDeclutterEnabled() && center_icon);

  return icon_visibilities;
}

gfx::Rect TabViewHorizontalLayout::GetCurrentTitleBounds() const {
  return gfx::Tween::RectValueBetween(
      gfx::Tween::CalculateValue(gfx::Tween::FAST_OUT_SLOW_IN,
                                 title_animation_.GetCurrentValue()),
      start_title_bounds_, target_title_bounds_);
}
