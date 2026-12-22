// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_GROUP_HEADER_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_GROUP_HEADER_VIEW_H_

#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_focus_animation_state.h"
#include "chrome/browser/ui/views/tabs/groups/tab_group_editor_bubble_tracker.h"
#include "chrome/browser/ui/views/tabs/hovercard/hover_card_anchor_target.h"
#include "chrome/browser/ui/views/tabs/hovercard/hover_card_update_type.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/view_targeter_delegate.h"

class HorizontalTabClosingHelper;
class TabGroup;

namespace tabs {
struct TabGroupData;
class VerticalTabStripStateController;
}  // namespace tabs

namespace views {
class LabelButton;
class ImageView;
class Label;
}  // namespace views

// The view for the tab group header. It displays the tab group
// title, editor icon and the collapsed/expand icon.
class TabGroupHeaderView : public views::FlexLayoutView,
                           public views::ContextMenuController,
                           public views::FocusChangeListener,
                           public views::ViewTargeterDelegate,
                           public HoverCardAnchorTarget {
  METADATA_HEADER(TabGroupHeaderView, views::FlexLayoutView)

 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;
    virtual void ToggleCollapsedState(
        ToggleTabGroupCollapsedStateOrigin origin) = 0;
    virtual std::unique_ptr<views::Widget> ShowGroupEditorBubble(
        bool stop_context_menu_propagation) = 0;

    virtual bool IsValid() const = 0;
    virtual void InitHeaderDrag(const ui::LocatedEvent& event) = 0;
    virtual bool ContinueHeaderDrag(const ui::LocatedEvent& event) = 0;
    virtual void CancelHeaderDrag() = 0;
    virtual const TabGroup& GetTabGroup() const = 0;
    virtual const tabs::TabGroupData& GetTabGroupData() const = 0;
    virtual void UpdateHoverCard(HoverCardUpdateType update_type) const = 0;
    virtual void HideHoverCard(HoverCardUpdateType update_type) const = 0;
    virtual bool IsFocusInTabStrip() = 0;
    virtual std::unique_ptr<ExpandOnHoverLock> AcquireExpandOnHoverLock() = 0;
    virtual std::unique_ptr<TabHoverCardController::ScopedHideHoverCardLock>
    AcquireHoverCardHideLock() = 0;

    virtual void ShiftGroupPrevious() = 0;
    virtual void ShiftGroupNext() = 0;

    // Whether the group is focused in the model.
    virtual bool IsGroupFocused() const = 0;
    // Whether the header should use the focused chip style (taller chip,
    // focused insets, always-visible editor button, no collapse icon). True
    // for focused groups and for ephemeral groups, which keep the focused
    // style while they animate out of focus.
    virtual bool ShouldUseFocusedHeaderStyle() const = 0;
    virtual bool IsUnfocusButtonFocused() const = 0;
    virtual bool CanShowEditorBubbleButton() const = 0;
    // Returns whether the containing browser frame is condensed (e.g.,
    // maximized or fullscreen); see `BrowserFrameView::IsFrameCondensed()`.
    virtual bool IsFrameCondensed() const = 0;
    // Returns the horizontal hit-test margin on the leading side of this header
    // (in DIPs), matching `TabGroupStyle::GetHeaderHorizontalHitMargin()` when
    // no Unfocus button is laid out ahead of it, or the laid-out gap between
    // the Unfocus button and this header when one is.
    virtual int GetLeadingHitMargin() const = 0;
    virtual HorizontalTabClosingHelper* GetTabClosingHelper() const = 0;
  };

  TabGroupHeaderView(
      Delegate& delegate,
      TabStripOrientation orientation,
      tabs::VerticalTabStripStateController* state_controller,
      const tab_groups::TabGroupVisualData* tab_group_visual_data);
  TabGroupHeaderView(const TabGroupHeaderView&) = delete;
  TabGroupHeaderView& operator=(const TabGroupHeaderView&) = delete;
  ~TabGroupHeaderView() override;

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  gfx::Rect GetAnchorBoundsInScreen() const override;
  bool OnKeyPressed(const ui::KeyEvent& event) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  bool OnMouseDragged(const ui::MouseEvent& event) override;
  void OnMouseReleased(const ui::MouseEvent& event) override;
  void OnGestureEvent(ui::GestureEvent* event) override;
  void OnMouseMoved(const ui::MouseEvent& event) override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;
  void OnFocus() override;
  void OnBlur() override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;

  // views::FocusChangeListener:
  void OnWillChangeFocus(views::View* focused_before,
                         views::View* focused_now) override;
  void OnDidChangeFocus(views::View* focused_before,
                        views::View* focused_now) override;

  // views::ContextMenuController:
  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override;

  // views::ViewTargeterDelegate:
  bool DoesIntersectRect(const views::View* target,
                         const gfx::Rect& rect) const override;

  // HoverCardAnchorTarget:
  bool NeedsToShowThumbnail() const override;
  bool IsValidHoverCardTarget() const override;
  views::BubbleAnchor GetAnchor() override;
  views::BubbleBorder::Arrow GetAnchorPosition() const override;

  void OnDataChanged(const tabs::TabGroupData& tab_group_data);
  void OnTabCountChanged();

  void SetFocusAnimationState(const TabGroupFocusAnimationState& state);

  tab_groups::TabGroupId group() const;
  bool IsGroupFocused() const;
  bool HasAgentIcon() const;

  bool is_collapsed_for_testing() const {
    return tab_group_visual_data_.is_collapsed();
  }

  views::LabelButton* editor_bubble_button() { return editor_bubble_button_; }
  views::ImageView* collapse_icon_for_testing() { return collapse_icon_; }
  views::ImageView* sync_icon_for_testing() { return sync_icon_; }
  views::Label* title_label_for_testing() { return group_header_label_; }
  TabGroupEditorBubbleTracker* editor_bubble_tracker_for_testing() {
    return &editor_bubble_tracker_;
  }

 private:
  class HeaderHighlightPathGenerator;

  void UpdateEditorBubbleButtonVisibility(
      std::optional<bool> hovered = std::nullopt);
  void OnBubbleOpened();
  void OnBubbleClosed();
  void ShowEditorBubble();
  void UpdateAccessibleName();
  void UpdateIsCollapsed();
  void UpdateLeadingIconLayout();

  gfx::Insets ApplyTitleVisualCenteringOffset(gfx::Insets insets) const;
  gfx::Insets GetTargetHeaderInsets() const;
  gfx::Insets GetHeaderInsets() const;
  gfx::RoundedCornersF GetCornerRadii() const;
  // Whether the delegate's group is an ephemeral (non-group focus) group.
  bool IsEphemeralGroup() const;
  void UpdateBackground();
  void UpdateFocusRing();

  SkColor GetBackgroundColor() const;
  SkColor GetForegroundColor() const;
  SkColor GetContentForegroundColor() const;
  void UpdateColors();

  const raw_ref<Delegate> delegate_;
  const TabStripOrientation orientation_;
  tab_groups::TabGroupVisualData tab_group_visual_data_;
  ui::ImageModel agent_icon_;
  TabGroupFocusAnimationState focus_animation_state_;
  gfx::RoundedCornersF focus_ring_corner_radii_;

  // The leading icon displayed in the tab group header for agent-owned groups.
  const raw_ptr<views::ImageView> sync_icon_ = nullptr;
  const raw_ptr<views::Label> group_header_label_ = nullptr;
  const raw_ptr<views::LabelButton> editor_bubble_button_ = nullptr;
  const raw_ptr<views::ImageView> collapse_icon_ = nullptr;

  std::unique_ptr<ExpandOnHoverLock> expand_on_hover_lock_;
  std::unique_ptr<TabHoverCardController::ScopedHideHoverCardLock>
      hover_card_hide_lock_;
  TabGroupEditorBubbleTracker editor_bubble_tracker_;
  base::CallbackListSubscription editor_bubble_opened_subscription_;
  base::CallbackListSubscription editor_bubble_closed_subscription_;
  base::CallbackListSubscription tab_group_data_changed_subscription_;

  base::WeakPtrFactory<TabGroupHeaderView> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_GROUP_HEADER_VIEW_H_
