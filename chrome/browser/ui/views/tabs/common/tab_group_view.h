// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_GROUP_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_GROUP_VIEW_H_

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/frame/browser_root_view.h"
#include "chrome/browser/ui/views/tabs/common/dragged_tabs_container.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_z_order_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_unfocus_button.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/layout/layout_manager_base.h"
#include "ui/views/view.h"

class BrowserAnimationController;
class TabCollectionNode;
class TabGroupHeaderView;
class TabGroupHighlightView;
class TabGroupLineView;

namespace tabs {
class TabGroupDataObserver;
}

// The view class for the tab group container. It hosts the group header,
// underline and all the tabs within the group, and serves as the drag target
// for tab dragging.
class TabGroupView : public TabCollectionZOrderManager,
                     public TabGroupHeaderView::Delegate,
                     public TabGroupUnfocusButton::Delegate,
                     public DraggedTabsContainer,
                     public TabCollectionAnimatingLayoutManager::Delegate {
  METADATA_HEADER(TabGroupView, TabCollectionZOrderManager)

 public:
  static constexpr int kTabLeadingPadding = 10;
  static constexpr int kFocusSwitchSlideOffset = 12;
  static constexpr float kFocusSwitchHandoffProgress = 0.75f;

  // Progress of one group's half of a direct switch between focused groups.
  // The outgoing group plays over [0, kFocusSwitchHandoffProgress] of the
  // motion and the incoming group over [kFocusSwitchHandoffProgress, 1].
  static float GetFocusSwitchPhaseProgress(float progress, bool is_incoming);

  explicit TabGroupView(TabCollectionNode* collection_node);
  TabGroupView(const TabGroupView&) = delete;
  TabGroupView& operator=(const TabGroupView&) = delete;
  ~TabGroupView() override;

  class LayoutManager : public views::LayoutManagerBase {
   public:
    virtual int GetCrossoverWidth() const;

   protected:
    // views::LayoutManagerBase:
    void OnInstalled(views::View* host) override;

    // Casts host_view() to a TabGroupView const ref, using static_cast. Avoids
    // views::AsViewClass as it incurs overhead when checking metadata.
    const class TabGroupView& TabGroupView() const;
  };

  // views::View:
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void ViewHierarchyChanged(
      const views::ViewHierarchyChangedDetails& details) override;
  void OnThemeChanged() override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;
  void OnGestureEvent(ui::GestureEvent* event) override;

  // TabGroupHeaderView::Delegate:
  void ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin origin) override;
  std::unique_ptr<views::Widget> ShowGroupEditorBubble(
      bool stop_context_menu_propagation) override;
  bool IsValid() const override;
  void InitHeaderDrag(const ui::LocatedEvent& event) override;
  bool ContinueHeaderDrag(const ui::LocatedEvent& event) override;
  void CancelHeaderDrag() override;
  const TabGroup& GetTabGroup() const override;
  const tabs::TabGroupData& GetTabGroupData() const override;
  void UpdateHoverCard(HoverCardUpdateType update_type) const override;
  void HideHoverCard(HoverCardUpdateType update_type) const override;
  bool IsFocusInTabStrip() override;
  std::unique_ptr<ExpandOnHoverLock> AcquireExpandOnHoverLock() override;
  std::unique_ptr<TabHoverCardController::ScopedHideHoverCardLock>
  AcquireHoverCardHideLock() override;
  void ShiftGroupPrevious() override;
  void ShiftGroupNext() override;
  bool IsGroupFocused() const override;
  bool ShouldUseFocusedHeaderStyle() const override;
  bool IsUnfocusButtonFocused() const override;
  bool CanShowEditorBubbleButton() const override;
  bool IsFrameCondensed() const override;
  int GetLeadingHitMargin() const override;
  HorizontalTabClosingHelper* GetTabClosingHelper() const override;

  // TabCollectionAnimatingLayoutManager::Delegate:
  bool ShouldAnimateOpacityForAddAndRemove(
      const views::View& child_view) const override;
  void OnAnimationEnded() override;

  bool IsCollapsed() const;

  // Progress of this group's focus mode layout, from 0.0 (unfocused) to 1.0
  // (focused).
  float GetFocusProgress() const;
  void SetIsGroupDragging(bool is_dragging);
  bool ShouldShowGroupHighlight() const;
  bool ShouldShowGroupLine() const;
  bool ShouldShowUnfocusButton() const;

  // Horizontal offset applied to the Unfocus label, header content, and
  // grouped tabs during a direct switch between two focused groups.
  int GetFocusSwitchSlideOffset() const;

  std::optional<BrowserRootView::DropIndex> GetLinkDropIndex(
      const gfx::Point& point_in_local_coords);

  const TabCollectionNode* collection_node() const { return collection_node_; }
  TabStripOrientation orientation() const { return orientation_; }
  const tab_groups::TabGroupVisualData& tab_group_visual_data() const {
    return tab_group_visual_data_;
  }
  bool is_ephemeral() const { return is_ephemeral_; }

  TabGroupUnfocusButton* unfocus_header_for_testing() {
    return unfocus_header_;
  }
  const TabGroupUnfocusButton* unfocus_header() const {
    return unfocus_header_;
  }

  TabGroupHeaderView* group_header() { return group_header_; }
  const TabGroupHeaderView* group_header() const { return group_header_; }

  TabGroupHighlightView* group_highlight() { return group_highlight_; }
  const TabGroupHighlightView* group_highlight() const {
    return group_highlight_;
  }

  TabGroupLineView* group_line() { return group_line_; }
  const TabGroupLineView* group_line() const { return group_line_; }

  // Returns the minimum width for the group in horizontal orientation where all
  // child tabs have the same size. Below this width, an active tab has a larger
  // size than inactive tabs before the container scrolls.
  int GetCrossoverWidth() const;

  // Returns the opacities, in physical order, of the separators painted around
  // the group header in horizontal orientation. The separators are painted by
  // the parent container.
  TabStyle::SeparatorOpacities GetSeparatorOpacities() const;

  // Returns the bounds, in this view's coordinates, of the tab slot that the
  // header's separators are placed in: the header plus the tab overlap on each
  // side. They can extend past this view's bounds.
  gfx::Rect GetSeparatorReferenceBounds() const;

  // Schedules a repaint of the header's separators in the parent container.
  void SchedulePaintSeparators();

 private:
  friend class TabGroupViewVerticalLayout;
  friend class TabGroupViewHorizontalLayout;

  // DraggedTabsContainer:
  views::ScrollView* GetScrollViewForContainer() const override;
  void SnapViewsToTargetLayout(
      const std::vector<const views::View*>& views_to_snap) override;
  const views::ProposedLayout& GetLayoutForDrag() const override;
  const TabCollectionNode* GetCollectionNodeFromView(
      const views::View& view) const override;

  void AttachChildView(std::unique_ptr<views::View> child_view,
                       const gfx::Rect& previous_bounds_in_screen);
  std::unique_ptr<views::View> DetachChildView(views::View* child_view);

  bool is_collapsed() const { return is_collapsed_; }

  void SetIsCollapsed(bool is_collapsed);

  void ResetCollectionNode();
  void OnDataChanged();

  enum class FocusTransitionRole {
    kNone,
    kDirectFocus,
    kSwitchingFocus,
  };
  FocusTransitionRole GetFocusTransitionRole() const;

  void OnFocusAnimationUpdated(const BrowserAnimationController* controller,
                               BrowserAnimationUpdate status);
  void FinishFocusAnimation();
  void OnCollapseStateChanged(tabs::VerticalTabStripCollapseState state);
  void UpdateChildVisibilityForCollapseState(bool collapsed);
  void UpdateGroupDragChildLayers();
  void ExitFocusMode() override;
  void OnTabCountChanged();

  const TabStripOrientation orientation_;
  raw_ptr<TabCollectionNode> collection_node_ = nullptr;
  tab_groups::TabGroupVisualData tab_group_visual_data_;
  bool is_ephemeral_ = false;
  // Tracked separately for layout purposes so child/underline visibility
  // updates occur only when collapse/expand animations complete, rather than
  // reacting immediately to visual data updates during animation.
  bool is_collapsed_ = false;
  bool is_group_dragging_ = false;
  bool was_focused_ = false;
  bool is_focus_animating_ = false;

  const raw_ptr<TabGroupUnfocusButton> unfocus_header_ = nullptr;
  const raw_ptr<TabGroupHeaderView> group_header_ = nullptr;
  const raw_ptr<TabGroupHighlightView> group_highlight_ = nullptr;
  const raw_ptr<TabGroupLineView> group_line_ = nullptr;
  const raw_ref<TabCollectionAnimatingLayoutManager> layout_manager_;

  std::unique_ptr<tabs::TabGroupDataObserver> tab_group_data_observer_;
  base::CallbackListSubscription tab_group_data_changed_subscription_;
  base::CallbackListSubscription node_destroyed_subscription_;
  base::CallbackListSubscription collapsed_state_changed_subscription_;
  base::CallbackListSubscription paint_as_active_subscription_;
  base::CallbackListSubscription focus_animation_subscription_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_GROUP_VIEW_H_
