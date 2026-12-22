// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_STRIP_COLLECTION_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_STRIP_COLLECTION_CONTROLLER_H_

#include <optional>
#include <string_view>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_z_order_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_drag_handler.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab/tab_context_menu_controller.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "ui/base/models/list_selection_model.h"

class BrowserAnimationController;
class BrowserFrameView;
class BrowserView;
class BrowserWindowInterface;
class ExpandOnHoverLock;
class HorizontalTabClosingHelper;
class RootTabCollectionNode;
class TabCollectionNode;
class TabGroup;
class TabHoverCardController;

namespace tabs {
class TabInterface;
class VerticalTabStripStateController;
}  // namespace tabs

namespace tab_groups {
class TabGroupSyncService;
}

namespace views {
class View;
}

// TabStripCollectionController provides APIs for the views to integrate with
// rest of the browser.
class TabStripCollectionController
    : public TabContextMenuController::Delegate,
      public TabCollectionAnimatingLayoutManager::Controller,
      public TabCollectionZOrderManager::Delegate {
 public:
  TabStripCollectionController(TabStripModel* model,
                               BrowserView* browser_view,
                               RootTabCollectionNode& root_node,
                               TabDragHandler& drag_handler,
                               TabHoverCardController* hover_card_controller,
                               TabStripOrientation orientation);
  TabStripCollectionController(const TabStripCollectionController&) = delete;
  TabStripCollectionController& operator=(const TabStripCollectionController&) =
      delete;
  ~TabStripCollectionController() override;

  int GetTabCount() const;
  const tabs::TabInterface* GetActiveTab() const;
  const TabCollectionNode* GetAdjacentTab(
      const tabs::TabInterface* tab_interface,
      bool leading) const;
  std::optional<tab_groups::TabGroupId> GetFocusedGroup() const;

  struct FocusTransition {
    tab_groups::TabGroupId target_group;
    std::optional<tab_groups::TabGroupId> previous_group;
    std::optional<tab_groups::TabGroupColorId> previous_group_color;
    bool previous_group_is_agent = false;
    std::optional<tab_groups::TabGroupColorId> target_group_color;
    bool target_group_is_agent = false;
    bool target_follows_previous = false;
    bool is_starting_focus_motion = false;
  };
  std::optional<FocusTransition> GetFocusTransition() const;
  bool IsGroupCollapsed(const tab_groups::TabGroupId& group_id) const;
  // Returns the painted group color for `tab_interface`, or `std::nullopt` when
  // the tab is ungrouped, in an ephemeral group, or in the currently focused
  // group.
  std::optional<SkColor> GetGroupColor(
      const tabs::TabInterface* tab_interface) const;

  void ShiftTabNext(const tabs::TabInterface* tab_interface);
  void ShiftTabPrevious(const tabs::TabInterface* tab_interface);
  void ExtendSelectionNext(const tabs::TabInterface* tab_interface,
                           const TabStripUserGestureDetails& gesture_detail);
  void ExtendSelectionPrevious(
      const tabs::TabInterface* tab_interface,
      const TabStripUserGestureDetails& gesture_detail);
  void ShiftGroupPrevious(const tab_groups::TabGroupId& group);
  void ShiftGroupNext(const tab_groups::TabGroupId& group);
  void MoveTabFirst(const tabs::TabInterface* tab_interface);
  void MoveTabLast(const tabs::TabInterface* tab_interface);
  void SelectTab(const tabs::TabInterface* tab_interface,
                 const TabStripUserGestureDetails& event);
  void CloseTab(const tabs::TabInterface* tab_interface, CloseTabSource source);
  void ToggleSelected(const tabs::TabInterface* tab_interface);
  void AddSelectionFromAnchorTo(const tabs::TabInterface* tab_interface);
  void ExtendSelectionTo(const tabs::TabInterface* tab_interface);
  const ui::ListSelectionModel& GetSelectionModel() const;
  void ToggleTabGroupCollapsedState(const TabGroup* group,
                                    ToggleTabGroupCollapsedStateOrigin origin);

  void ShowTabContextMenu(TabCollectionNode* collection_node,
                          const gfx::Point& point,
                          ui::mojom::MenuSourceType source_type);
  void ShowGroupEditorBubble(const TabCollectionNode* group_node);
  std::unique_ptr<views::Widget> ShowGroupEditorBubble(
      const tab_groups::TabGroupId& group_id,
      views::View* anchor_view,
      bool stop_context_menu_propagation);

  tab_groups::TabGroupSyncService* GetTabGroupSyncService();

  tabs::VerticalTabStripStateController* GetStateController();
  const tabs::VerticalTabStripStateController* GetStateController() const;

  TabContextMenuController* GetTabContextMenuController() {
    return context_menu_controller_.get();
  }

  BrowserView* GetBrowserView() const { return browser_view_; }
  BrowserWindowInterface* GetBrowserWindowInterface() const;
  BrowserFrameView* GetBrowserFrameView() const;
  BrowserAnimationController* GetBrowserAnimationController() const;
  bool IsGlassFrame() const { return is_glass_frame_; }
  void OnGlassFrameEligibilityChanged(bool is_eligible);
  int GetStrokeThickness() const;

  TabDragHandler& GetDragHandler() { return drag_handler_.get(); }
  const TabDragHandler& GetDragHandler() const { return drag_handler_.get(); }

  TabHoverCardController* GetHoverCardController() {
    return hover_card_controller_.get();
  }

  HorizontalTabClosingHelper* tab_closing_helper() const {
    return tab_closing_helper_.get();
  }

  TabCollectionAnimatingLayoutManager::AnimationCoordinator&
  animation_coordinator() {
    return animation_coordinator_;
  }
  const TabCollectionAnimatingLayoutManager::AnimationCoordinator&
  animation_coordinator() const {
    return animation_coordinator_;
  }

  bool CanPaintThrobberToLayer() const;

  // Notifies BrowserCommandController that the tab with keyboard focus has
  // changed.
  void TabKeyboardFocusChangedTo(const tabs::TabInterface* tab);

  void TabGroupFocusChanged(
      std::optional<tab_groups::TabGroupId> new_focused_group_id,
      std::optional<tab_groups::TabGroupId> old_focused_group_id);

  // Updates the browser theme when focus mode is active for a tab group.
  // Only updates themes for permanent tab groups; non-group focus mode does not
  // theme the browser. Triggered when tab group focus changes, when the color
  // of the currently focused tab group changes, or when the focused ephemeral
  // group is promoted to a permanent one.
  void UpdateFocusModeTheme(std::optional<tab_groups::TabGroupId> group_id);

#if BUILDFLAG(IS_CHROMEOS)
  // Returns true if the tab should be locked for the task and false otherwise.
  bool IsLockedForOnTask() const;
#endif  // BUILDFLAG(IS_CHROMEOS)

  [[nodiscard]] base::AutoReset<bool> ScopedAnimateLayout();

  // Enters/exits fast removal for an in-progress close-all attempt (unlike
  // TabStripModel::closing_all(), which stays true if close-all is canceled).
  void OnWillCloseAllTabs();
  void OnCloseAllTabsStopped();
  bool IsClosingAllTabs() const { return is_closing_all_tabs_; }

  // Cancels animations and suppresses layout while `RootTabCollectionNode` is
  // tearing down or switching tab strip orientations.
  void OnWillReset();
  void OnResetComplete();

  void OnHoverStateRefreshed();
  bool hover_state_needs_refresh() const { return hover_state_needs_refresh_; }

  // TabCollectionAnimatingLayoutManager::Controller:
  bool IsDragging() const override;
  bool IsViewDragging(const views::View& child_view) const override;
  bool ShouldAnimateLayout() const override;
  bool ShouldSuppressLayout() const override;
  void InvalidateHoverState() override;

  // TabCollectionZOrderManager::Delegate:
  bool ShouldSuppressZOrderUpdates() const override;

 private:
  // TabContextMenuController::Delegate:
  bool IsContextMenuCommandChecked(
      TabStripModel::ContextMenuCommand command_id) override;
  bool IsContextMenuCommandEnabled(
      tabs::TabInterface* tab,
      TabStripModel::ContextMenuCommand command_id) override;
  bool IsContextMenuCommandAlerted(
      TabStripModel::ContextMenuCommand command_id) override;
  void ExecuteContextMenuCommand(tabs::TabInterface* tab,
                                 TabStripModel::ContextMenuCommand command_id,
                                 int event_flags) override;
  bool GetContextMenuAccelerator(int command_id,
                                 ui::Accelerator* accelerator) override;

  void OnTabContextMenuClosed();

  void RecordMetricsOnTabSelectionChange(
      std::optional<tab_groups::TabGroupId> group);

  void ExpandCollapsedGroupsInSelectionRange(int target_index);

  void ShiftTabRelative(const tabs::TabInterface* tab_interface, int offset);
  void ExtendSelectionRelative(
      const tabs::TabInterface* tab_interface,
      bool leading,
      const TabStripUserGestureDetails& gesture_detail);
  void ShiftGroupRelative(const tab_groups::TabGroupId& group, int offset);

  void AnnounceTabAddedToGroup(tab_groups::TabGroupId group_id);
  void AnnounceTabRemovedFromGroup(tab_groups::TabGroupId group_id);

  void OnFocusAnimationUpdated(const BrowserAnimationController* controller,
                               BrowserAnimationUpdate status);
  void EndFocusTransition();
  bool IsAgentGroup(const TabGroup* group) const;

  std::string_view GetFocusAnimationHistogramGroupPrefix() const;

  std::unique_ptr<TabContextMenuController> context_menu_controller_;
  std::unique_ptr<ExpandOnHoverLock> expand_on_hover_lock_;

  raw_ptr<TabStripModel> model_;
  raw_ptr<BrowserView> browser_view_;
  const raw_ref<RootTabCollectionNode> root_node_;
  const raw_ref<TabDragHandler> drag_handler_;
  raw_ptr<TabHoverCardController> hover_card_controller_;

  TabCollectionAnimatingLayoutManager::AnimationCoordinator
      animation_coordinator_;

  std::optional<FocusTransition> focus_transition_;
  base::CallbackListSubscription focus_animation_subscription_;
  base::ScopedClosureRunner ephemeral_group_removal_lock_;

  bool is_animating_layout_change_ = false;
  bool is_closing_all_tabs_ = false;
  bool is_resetting_ = false;
  bool hover_state_needs_refresh_ = false;

  std::unique_ptr<HorizontalTabClosingHelper> tab_closing_helper_;

  bool is_glass_frame_ = false;
  base::CallbackListSubscription glass_frame_service_subscription_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_STRIP_COLLECTION_CONTROLLER_H_
