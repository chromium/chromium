// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_STRIP_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_STRIP_VIEW_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget_observer.h"

class HorizontalTabStripOverflowIndicatorView;
class PrefService;
class RootTabCollectionNode;
class TabCollectionNode;
class PinnedTabContainerView;
class UnpinnedTabContainerView;
class TabScrollButtonContainer;

namespace gfx {
class Insets;
}  // namespace gfx

namespace tabs {
class UnpinnedTabScrollTypeRecorder;
class UnpinnedTabScrollableStateRecorder;
}  // namespace tabs

namespace views {
class ScrollView;
class Separator;
}  // namespace views

// The view class for tab strip which holds the pinned and unpinned
// regions and associates them to their scroll views. It also is responsible for
// scrolling to the active tab view when the active tab changes.
// Layout is managed by `TabStripViewLayout`.
class TabStripView final : public views::View,
                           public views::WidgetObserver,
                           public views::FocusChangeListener {
  METADATA_HEADER(TabStripView, views::View)

 public:
  explicit TabStripView(RootTabCollectionNode* collection_node);
  TabStripView(const TabStripView&) = delete;
  TabStripView& operator=(const TabStripView&) = delete;
  ~TabStripView() override;

  views::Separator* GetTabsSeparator() const { return tabs_separator_; }

  PinnedTabContainerView* GetPinnedTabsContainer() const;
  UnpinnedTabContainerView* GetUnpinnedTabsContainer() const;
  TabScrollButtonContainer* GetScrollButtonContainer() const;
  bool IsTabScrollButtonsPinned() const;

  int leading_overlap() const { return leading_overlap_; }
  void SetLeadingOverlap(int leading_overlap);

  int trailing_overlap() const { return trailing_overlap_; }
  void SetTrailingOverlap(int trailing_overlap);

  views::ScrollView* pinned_tabs_scroll_view() const {
    return pinned_tabs_scroll_view_;
  }
  views::ScrollView* unpinned_tabs_scroll_view() const {
    return unpinned_tabs_scroll_view_;
  }

  // Returns `scroll_view`'s local bounds (mirrored for RTL) inset by any
  // active horizontal overflow indicator overlaps.
  gfx::Rect GetScrollViewUnmaskedBounds(
      const views::ScrollView* scroll_view) const;

  void SetCollapsedState(bool is_collapsed);
  void SetIsAnimatingSize(bool is_animating);
  void InvalidateZOrder();

  bool IsPositionInWindowCaption(const gfx::Point& point);

  // views::View:
  void Layout(PassKey) override;
  views::View::Views GetChildrenInZOrder() override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;

  // views::WidgetObserver:
  void OnWidgetActivationChanged(views::Widget* widget, bool active) override;
  void OnWidgetVisibilityChanged(views::Widget* widget, bool visible) override;
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override;

  // views::FocusChangeListener:
  void OnDidChangeFocus(views::View* focused_before,
                        views::View* focused_now) override;

  void OnChildrenAdded(const tabs::TabCollectionNodes& handles);
  void OnChildrenRemoved();
  void OnChildMoved(TabCollectionNode* moved_node);
  void OnActiveTabChanged(const tabs::TabInterface* active_tab);
  void OnTabDragEnded();

  void RecordMousePressedInTab();
  bool IsFocusInTabStrip();

  views::ScrollView* GetUnpinnedTabsScrollViewForTesting() {
    return unpinned_tabs_scroll_view_;
  }
  views::ScrollView* GetPinnedTabsScrollViewForTesting() {
    return pinned_tabs_scroll_view_;
  }
  HorizontalTabStripOverflowIndicatorView*
  GetPinnedLeftOverflowIndicatorForTesting() {
    return pinned_left_overflow_indicator_;
  }
  HorizontalTabStripOverflowIndicatorView*
  GetPinnedRightOverflowIndicatorForTesting() {
    return pinned_right_overflow_indicator_;
  }
  HorizontalTabStripOverflowIndicatorView*
  GetUnpinnedLeftOverflowIndicatorForTesting() {
    return unpinned_left_overflow_indicator_;
  }
  views::View* GetPrimaryScrollTargetForTesting() const;
  views::View* GetSecondaryScrollTargetForTesting() const;
  tabs::UnpinnedTabScrollableStateRecorder*
  unpinned_tab_scrollable_state_recorder_for_testing() {
    return unpinned_tab_scrollable_state_recorder_.get();
  }
  base::OneShotTimer& scroll_hover_refresh_timer_for_testing() {
    return scroll_hover_refresh_timer_;
  }

 private:
  class ScrollViewTargeter;
  class TargetViewsTracker;

  views::View* AddScrollViewContents(std::unique_ptr<views::View> view);
  void RemoveScrollViewContents(views::View* view);
  void SetScrollViewProperties(views::ScrollView* scroll_view);

  // Scrolls the scroll view(s) to ensure that the specified target tabs/views
  // are visible within the viewport.
  //
  // - `active_tab` (or `view1`) is treated as the primary view, and `new_tab`
  // (or
  //   `view2`) is treated as the secondary view.
  // - Attempts to scroll so that the combined bounds of both views are visible
  //   simultaneously within the viewport.
  // - If the combined bounds exceed the height of the scroll viewport, it falls
  //   back to prioritizing the primary view (the active tab).
  // - If the views belong to separate scroll containers (e.g., pinned vs.
  //   unpinned), each container independently scrolls to reveal its target
  //   view.
  void ScrollToFitTabs(const tabs::TabInterface* active_tab,
                       const tabs::TabInterface* new_tab);
  void ScrollToFitViews(views::View* view1, views::View* view2);

  // Invoked after layout has been invoked for target views' associated
  // ScrollView. Performs a best-effort attempt to ensure target views are
  // visible in the viewport (prioritizing the active tab view if not all fit).
  void EnsureViewsVisibleInViewportPostLayout(views::ScrollView* scroll_view);

  // Enables and disables overflow visuals on `scroll_view` respectively. Used
  // in combination to avoid visual artifacts caused by repeatedly scrolling-in
  // animating views.
  void EnableOverflowVisuals(views::ScrollView* scroll_view);
  void DisableOverflowVisuals(views::ScrollView* scroll_view);

  gfx::Rect GetBoundsInScrollViewContents(views::View* view,
                                          views::ScrollView* scroll_view);
  gfx::Rect GetUnmirroredScrollViewUnmaskedBounds(
      const views::ScrollView* scroll_view) const;
  const HorizontalTabStripOverflowIndicatorView* GetLeftIndicator(
      const views::ScrollView* scroll_view) const;
  const HorizontalTabStripOverflowIndicatorView* GetRightIndicator(
      const views::ScrollView* scroll_view) const;
  gfx::Insets GetHorizontalOverflowIndicatorInsets(
      const views::ScrollView* scroll_view) const;
  void UpdateScrollViewViewportClip(views::ScrollView* scroll_view);
  gfx::Rect GetOpaqueVisibleRectForScrollTarget(
      views::ScrollView* scroll_view,
      const gfx::Rect& target_bounds) const;

  bool ShouldDrawPinnedAboveUnpinned() const;

  // Updates overflow indicator overlaps, viewport layer clips, and layer
  // z-order for the pinned and unpinned scroll views.
  void UpdateScrollViewLayers();
  void OnContentsScrolled();
  void ScheduleHoverStateRefreshAfterScroll();
  void RefreshHoverStateAfterScroll();
  void HideHoverCard(HoverCardUpdateType update_type);
  void OnLayoutAnimationStateChanged(bool is_animating);
  void OnScrollButtonsVisibilityChanged();
  bool ShouldHideSeparators() const;
  void UpdateSeparatorVisibility();
  void SchedulePaintPinnedTrailingSeparator();

  PrefService* GetPrefs() const;

  friend class TabStripViewLayout;

  PrefChangeRegistrar pref_change_registrar_;
  const TabStripOrientation orientation_;
  const raw_ref<RootTabCollectionNode> collection_node_;
  raw_ptr<views::ScrollView> pinned_tabs_scroll_view_ = nullptr;
  raw_ptr<PinnedTabContainerView> pinned_tabs_container_view_ = nullptr;
  raw_ptr<HorizontalTabStripOverflowIndicatorView>
      pinned_left_overflow_indicator_ = nullptr;
  raw_ptr<HorizontalTabStripOverflowIndicatorView>
      pinned_right_overflow_indicator_ = nullptr;
  raw_ptr<views::Separator> tabs_separator_ = nullptr;
  raw_ptr<views::ScrollView> unpinned_tabs_scroll_view_ = nullptr;
  raw_ptr<UnpinnedTabContainerView> unpinned_tabs_container_view_ = nullptr;
  raw_ptr<HorizontalTabStripOverflowIndicatorView>
      unpinned_left_overflow_indicator_ = nullptr;
  raw_ptr<HorizontalTabStripOverflowIndicatorView>
      unpinned_right_overflow_indicator_ = nullptr;
  raw_ptr<TabScrollButtonContainer> tab_scroll_button_container_ = nullptr;

  bool is_first_window_presentation_ = true;
  bool is_collapsed_ = false;
  bool are_separators_hidden_ = false;
  bool is_drawing_pinned_above_unpinned_ = false;
  // Prevents overflow indicator visibility and scroll callbacks triggered
  // mid-layout from running UpdateScrollViewLayers() with stale bounds before
  // TabStripView::Layout() runs its final post-layout update.
  bool is_in_layout_ = false;
  int leading_overlap_ = 0;
  int trailing_overlap_ = 0;
  // Horizontal overlap between `pinned_tabs_scroll_view_` and
  // `unpinned_tabs_scroll_view_`, updated in
  // `TabStripViewLayout::BeforeApplyLayout()` so mid-layout scroll-to-fit
  // callbacks see the proposed seam overlap before both scroll views update
  // bounds.
  int seam_container_overlap_ = 0;

  // Used for seek time metrics from the time the mouse enters the tabstrip.
  std::optional<base::TimeTicks> mouse_entered_tabstrip_time_;
  // Used to track if the time from mouse entered to tab switch been reported.
  bool has_reported_time_mouse_entered_to_switch_ = false;

  std::unique_ptr<TargetViewsTracker> target_views_tracker_;
  // Records the type of scroll that the user does on the unpinned tabs.
  std::unique_ptr<tabs::UnpinnedTabScrollTypeRecorder>
      unpinned_tab_scroll_type_recorder_;
  // Records, every five minutes, whether the unpinned tabs are scrollable
  // or not.
  std::unique_ptr<tabs::UnpinnedTabScrollableStateRecorder>
      unpinned_tab_scrollable_state_recorder_;

  // Declared before `callback_subscriptions_` so the animation state callback
  // unsubscribes before releasing the hide lock during destruction.
  std::unique_ptr<TabHoverCardController::ScopedHideHoverCardLock>
      layout_animation_hover_card_lock_;

  base::CallbackListSubscription node_destroyed_subscription_;
  base::CallbackListSubscription
      unpinned_leading_edge_paint_scheduled_subscription_;
  std::vector<base::CallbackListSubscription> callback_subscriptions_;

  base::OneShotTimer scroll_hover_refresh_timer_;

  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_STRIP_VIEW_H_
