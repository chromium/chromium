// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/browser_view_tab_scrubber_target.h"

#include <algorithm>
#include <optional>

#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_drag_handler.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/tab.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"

namespace {

struct UnifiedStripLayout {
  raw_ptr<views::View> pinned_contents = nullptr;
  raw_ptr<views::View> unpinned_contents = nullptr;
  int pinned_x_offset = 0;
  int unpinned_x_offset = 0;
};

// Computes an unscrolled virtual horizontal coordinate space across the pinned
// and unpinned scroll containers so scrub coordinates remain stable when the
// tab strip overflows and scrolls.
UnifiedStripLayout GetUnifiedStripLayout(views::View* tab_strip_view) {
  UnifiedStripLayout layout;
  auto* unified_strip = views::AsViewClass<TabStripView>(tab_strip_view);
  if (!unified_strip) {
    return layout;
  }
  if (views::ScrollView* pinned_scroll =
          unified_strip->pinned_tabs_scroll_view()) {
    layout.pinned_contents = pinned_scroll->contents();
  }
  if (views::ScrollView* unpinned_scroll =
          unified_strip->unpinned_tabs_scroll_view()) {
    layout.unpinned_contents = unpinned_scroll->contents();
  }
  const bool has_pinned =
      layout.pinned_contents && !layout.pinned_contents->children().empty();
  const bool has_unpinned =
      layout.unpinned_contents && !layout.unpinned_contents->children().empty();
  const int pinned_width = has_pinned ? layout.pinned_contents->width() : 0;
  const int unpinned_width =
      has_unpinned ? layout.unpinned_contents->width() : 0;
  const int overlap =
      (has_pinned && has_unpinned) ? TabStyle::Get()->GetTabOverlap() : 0;
  layout.pinned_x_offset =
      base::i18n::IsRTL() ? std::max(0, unpinned_width - overlap) : 0;
  layout.unpinned_x_offset =
      base::i18n::IsRTL() ? 0 : std::max(0, pinned_width - overlap);
  return layout;
}

TabView* FindTabViewInContainer(views::View* container,
                                const gfx::Point& local_point) {
  if (!container || container->children().empty() ||
      !container->GetLocalBounds().Contains(local_point)) {
    return nullptr;
  }
  views::View* view = container->GetEventHandlerForPoint(local_point);
  while (view && view != container && !views::IsViewClass<TabView>(view)) {
    view = view->parent();
  }
  return views::AsViewClass<TabView>(view);
}

TabView* FindUnifiedTabViewAtPoint(views::View* tab_strip_view,
                                   const gfx::Point& point) {
  if (!tab_strip_view) {
    return nullptr;
  }
  const UnifiedStripLayout layout = GetUnifiedStripLayout(tab_strip_view);
  if (TabView* tab_view = FindTabViewInContainer(
          layout.pinned_contents,
          gfx::Point(point.x() - layout.pinned_x_offset, point.y()))) {
    return tab_view;
  }
  if (TabView* tab_view = FindTabViewInContainer(
          layout.unpinned_contents,
          gfx::Point(point.x() - layout.unpinned_x_offset, point.y()))) {
    return tab_view;
  }
  return nullptr;
}

}  // namespace

BrowserViewTabScrubberTarget::BrowserViewTabScrubberTarget(
    BrowserView& browser_view)
    : TabScrubberTarget(*browser_view.browser()), browser_view_(browser_view) {}

BrowserViewTabScrubberTarget::~BrowserViewTabScrubberTarget() = default;

bool BrowserViewTabScrubberTarget::CanScrub() const {
  return browser_view_->ShouldDrawTabStrip() &&
         !browser_view_->ShouldDrawVerticalTabStrip() &&
         GetTabStripView() != nullptr;
}

bool BrowserViewTabScrubberTarget::IsAnimating() const {
  if (TabStrip* tab_strip = GetLegacyTabStrip()) {
    return tab_strip->IsAnimatingInTabStrip();
  }
  auto* region_view = views::AsViewClass<BaseTabStripRegionView>(
      browser_view_->tab_strip_view());
  if (!region_view) {
    return false;
  }
  const auto* controller = region_view->GetTabStripCollectionController();
  return controller && (controller->animation_coordinator().IsAnimating() ||
                        controller->GetDragHandler().IsDragging());
}

int BrowserViewTabScrubberTarget::GetTabCount() const {
  if (TabStrip* tab_strip = GetLegacyTabStrip()) {
    return tab_strip->GetTabCount();
  }
  return browser_view_->browser()
             ? browser_view_->browser()->GetTabStripModel()->count()
             : 0;
}

gfx::Rect BrowserViewTabScrubberTarget::GetTabBoundsInStrip(int index) const {
  views::View* tab_strip_view = GetTabStripView();
  if (!tab_strip_view || index < 0) {
    return gfx::Rect();
  }
  if (auto* tab_strip = views::AsViewClass<TabStrip>(tab_strip_view)) {
    return index < tab_strip->GetTabCount()
               ? tab_strip->tab_at(index)->GetMirroredBounds()
               : gfx::Rect();
  }
  TabView* tab_view = GetUnifiedTabViewAt(index);
  if (!tab_view) {
    return gfx::Rect();
  }
  const UnifiedStripLayout layout = GetUnifiedStripLayout(tab_strip_view);
  if (layout.pinned_contents && layout.pinned_contents->Contains(tab_view)) {
    gfx::Rect bounds = views::View::ConvertRectToTarget(
        tab_view, layout.pinned_contents, tab_view->GetLocalBounds());
    bounds.Offset(layout.pinned_x_offset, 0);
    return bounds;
  }
  if (layout.unpinned_contents &&
      layout.unpinned_contents->Contains(tab_view)) {
    gfx::Rect bounds = views::View::ConvertRectToTarget(
        tab_view, layout.unpinned_contents, tab_view->GetLocalBounds());
    bounds.Offset(layout.unpinned_x_offset, 0);
    return bounds;
  }
  return views::View::ConvertRectToTarget(tab_view, tab_strip_view,
                                          tab_view->GetLocalBounds());
}

gfx::Insets BrowserViewTabScrubberTarget::GetTabContentsInsets(
    int index) const {
  if (TabStrip* tab_strip = GetLegacyTabStrip()) {
    if (index >= 0 && index < tab_strip->GetTabCount()) {
      return tab_strip->tab_at(index)->tab_style_views()->GetContentsInsets();
    }
  } else if (TabView* tab_view = GetUnifiedTabViewAt(index)) {
    return tab_view->tab_styling()->GetContentsInsets();
  }
  return TabStyle::Get()->GetContentsInsets();
}

int BrowserViewTabScrubberTarget::GetTabOverlap(int index) const {
  if (TabStrip* tab_strip = GetLegacyTabStrip()) {
    if (index >= 0 && index < tab_strip->GetTabCount()) {
      return tab_strip->tab_at(index)->tab_style()->GetTabOverlap();
    }
  } else if (TabView* tab_view = GetUnifiedTabViewAt(index)) {
    return tab_view->tab_styling()->tab_style()->GetTabOverlap();
  }
  return TabStyle::Get()->GetTabOverlap();
}

std::optional<int> BrowserViewTabScrubberTarget::GetTabIndexAtPoint(
    const gfx::Point& point) const {
  views::View* tab_strip_view = GetTabStripView();
  if (!tab_strip_view) {
    return std::nullopt;
  }
  if (auto* tab_strip = views::AsViewClass<TabStrip>(tab_strip_view)) {
    if (Tab* tab = tab_strip->GetTabAt(point)) {
      return tab_strip->GetModelIndexOf(tab);
    }
    return std::nullopt;
  }
  if (TabView* tab_view = FindUnifiedTabViewAtPoint(tab_strip_view, point)) {
    if (const tabs::TabInterface* tab_interface = tab_view->GetTabInterface()) {
      const int model_index =
          browser_view_->browser()->GetTabStripModel()->GetIndexOfTab(
              tab_interface);
      if (model_index != TabStripModel::kNoTab) {
        return model_index;
      }
    }
  }
  return std::nullopt;
}

void BrowserViewTabScrubberTarget::ShowTabHover(int index) {
  if (TabStrip* tab_strip = GetLegacyTabStrip()) {
    if (index >= 0 && index < tab_strip->GetTabCount()) {
      tab_strip->tab_at(index)->ShowHover(
          TabStyle::ShowHoverStyle::kPronounced);
    }
    return;
  }
  if (TabView* tab_view = GetUnifiedTabViewAt(index)) {
    tab_view->ShowHover(TabStyle::ShowHoverStyle::kPronounced);
  }
}

void BrowserViewTabScrubberTarget::HideTabHover(int index) {
  if (TabStrip* tab_strip = GetLegacyTabStrip()) {
    if (index >= 0 && index < tab_strip->GetTabCount()) {
      tab_strip->tab_at(index)->HideHover(TabStyle::HideHoverStyle::kImmediate);
    }
    return;
  }
  if (TabView* tab_view = GetUnifiedTabViewAt(index)) {
    tab_view->HideHover(TabStyle::HideHoverStyle::kImmediate);
  }
}

void BrowserViewTabScrubberTarget::ScrollTabToVisible(int index) {
  if (GetLegacyTabStrip()) {
    return;
  }
  if (TabView* tab_view = GetUnifiedTabViewAt(index)) {
    views::View* scroll_target = (tab_view->split() && tab_view->parent())
                                     ? tab_view->parent()
                                     : tab_view;
    scroll_target->ScrollViewToVisible();
  }
}

views::View* BrowserViewTabScrubberTarget::GetTabStripView() const {
  return browser_view_->tab_strip_view()
             ? browser_view_->tab_strip_view()->GetTabStripView()
             : nullptr;
}

TabStrip* BrowserViewTabScrubberTarget::GetLegacyTabStrip() const {
  return views::AsViewClass<TabStrip>(GetTabStripView());
}

TabView* BrowserViewTabScrubberTarget::GetUnifiedTabViewAt(int index) const {
  if (!browser_view_->browser()) {
    return nullptr;
  }
  auto* region_view = views::AsViewClass<BaseTabStripRegionView>(
      browser_view_->tab_strip_view());
  if (!region_view) {
    return nullptr;
  }
  TabStripModel* model = browser_view_->browser()->GetTabStripModel();
  if (!model || !model->ContainsIndex(index)) {
    return nullptr;
  }
  tabs::TabInterface* tab = model->GetTabAtIndex(index);
  if (!tab) {
    return nullptr;
  }
  return views::AsViewClass<TabView>(
      region_view->GetTabAnchorView(tab->GetHandle()));
}
