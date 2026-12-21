// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_VIEW_HORIZONTAL_LAYOUT_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_VIEW_HORIZONTAL_LAYOUT_H_

#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_delegate.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/geometry/rect.h"

class TabViewHorizontalLayout : public TabView::LayoutManager,
                                public gfx::AnimationDelegate {
 public:
  TabViewHorizontalLayout();
  TabViewHorizontalLayout(const TabViewHorizontalLayout&) = delete;
  TabViewHorizontalLayout& operator=(const TabViewHorizontalLayout&) = delete;
  ~TabViewHorizontalLayout() override;

  // views::LayoutManagerBase:
  gfx::Size GetPreferredSize(const views::View* host) const override;
  gfx::Size GetPreferredSize(
      const views::View* host,
      const views::SizeBounds& available_size) const override;

  // TabView::LayoutManager:
  void OnTabClosing() override;

  // gfx::AnimationDelegate:
  void AnimationEnded(const gfx::Animation* animation) override;
  void AnimationProgressed(const gfx::Animation* animation) override;

  bool is_title_animating_for_testing() const {
    return title_animation_.is_animating();
  }
  gfx::Animation& title_animation_for_testing() { return title_animation_; }

 protected:
  // views::LayoutManagerBase:
  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override;
  void LayoutImpl() override;

 private:
  struct ChildVisibilities {
    bool showing_icon = false;
    bool showing_agent_indicator = false;
    bool showing_alert_indicator = false;
    bool showing_close_button = false;
    bool show_title = false;
    bool center_icon = false;
    bool extra_alert_indicator_padding = false;
  };
  ChildVisibilities CalculateChildVisibilities(int width,
                                               int available_width) const;

  // Returns the current interpolated title bounds for `title_animation_`.
  gfx::Rect GetCurrentTitleBounds() const;

  gfx::LinearAnimation title_animation_;
  gfx::Rect start_title_bounds_;
  gfx::Rect target_title_bounds_;
  bool showing_icon_ = false;

  // When a horizontal tab starts closing, preserve the initial center_icon_
  // state so that child views' relative positions within the tab stay constant
  // while the tab bounds animate.
  std::optional<bool> center_icon_override_ = std::nullopt;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_VIEW_HORIZONTAL_LAYOUT_H_
