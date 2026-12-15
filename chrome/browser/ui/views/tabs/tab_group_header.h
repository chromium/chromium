// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_TAB_GROUP_HEADER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_TAB_GROUP_HEADER_H_

#include <memory>
#include <string_view>

#include "base/callback_list.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/ui/tabs/tab_group_attention_indicator.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_unfocus_button.h"
#include "chrome/browser/ui/views/tabs/groups/tab_group_editor_bubble_tracker.h"
#include "chrome/browser/ui/views/tabs/hovercard/hover_card_anchor_target.h"
#include "chrome/browser/ui/views/tabs/tab_slot_view.h"
#include "components/tab_groups/tab_group_id.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_targeter_delegate.h"

class TabSlotController;
class TabGroupStyleViews;
struct TabSizeInfo;
class TabStyle;

namespace tabs {
struct TabGroupData;
class TabGroupDataObserver;
}  // namespace tabs

namespace gfx {
class RoundedCornersF;
}  // namespace gfx

namespace views {
class Background;
class ImageView;
class Label;
class View;
}  // namespace views

// View for tab group headers in the tab strip, which are markers of group
// boundaries. There is one header for each group, which is included in the tab
// strip flow and positioned left of the leftmost tab in the group.
class TabGroupHeader : public TabSlotView,
                       public TabGroupUnfocusButton::Delegate,
                       public views::ContextMenuController,
                       public views::ViewObserver,
                       public views::ViewTargeterDelegate,
                       public HoverCardAnchorTarget {
  METADATA_HEADER(TabGroupHeader, TabSlotView)

 public:
  TabGroupHeader(TabSlotController& tab_slot_controller,
                 const tab_groups::TabGroupId& group,
                 const TabGroupStyleViews& style);
  TabGroupHeader(const TabGroupHeader&) = delete;
  TabGroupHeader& operator=(const TabGroupHeader&) = delete;
  ~TabGroupHeader() override;

  void Init(const tab_groups::TabGroupId& group);

  // TabSlotView:
  void OnPaint(gfx::Canvas* canvas) override;
  bool OnKeyPressed(const ui::KeyEvent& event) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  bool OnMouseDragged(const ui::MouseEvent& event) override;
  void OnMouseReleased(const ui::MouseEvent& event) override;
  void OnMouseMoved(const ui::MouseEvent& event) override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;
  void OnGestureEvent(ui::GestureEvent* event) override;
  void OnThemeChanged() override;
  TabSlotView::ViewType GetTabSlotViewType() const override;
  TabSizeInfo GetTabSizeInfo() const override;
  gfx::Rect GetAnchorBoundsInScreen() const override;

  // TabGroupUnfocusButton::Delegate:
  void ExitFocusMode() override;
  bool IsValid() const override;
  const TabGroup& GetTabGroup() const override;

  // HoverCardAnchorTarget:
  bool NeedsToShowThumbnail() const override;
  bool IsValidHoverCardTarget() const override;
  views::BubbleAnchor GetAnchor() override;
  views::BubbleBorder::Arrow GetAnchorPosition() const override;

  void OnGroupContentsChanged();

  // views::ContextMenuController:
  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override;

  // views::ViewObserver:
  void OnViewFocused(views::View* observed_view) override;
  void OnViewBlurred(views::View* observed_view) override;

  // views::ViewTargeterDelegate:
  bool DoesIntersectRect(const views::View* target,
                         const gfx::Rect& rect) const override;

  // Updates our visual state according to the tab_groups::TabGroupVisualData
  // for our group.
  // TODO(crbug.com/372296676): Make TabGroupHeader observe the group for
  // changes to cut down on the number of times we recalculate the view.
  void VisualsChanged();

  int GetCollapsedHeaderWidth() const;

  // Returns whether the attention indicator should be shown.
  bool ShouldShowAttentionIndicator() const;

  bool IsGroupFocused() const;
  bool HasAgentIcon() const;

  // Returns the separator opacities for testing.
  TabStyle::SeparatorOpacities GetSeparatorOpacitiesForTesting() const;

  // Returns the title text for testing.
  std::u16string_view GetTitleTextForTesting() const;

  bool is_collapsed_for_testing() const { return is_collapsed_; }
  views::View* title_chip_for_testing() const { return title_chip_; }
  const views::ImageView* sync_icon_for_testing() const { return sync_icon_; }
  TabGroupUnfocusButton* unfocus_chip_for_testing() const {
    return unfocus_chip_;
  }
  void ApplyTabGroupDataForTesting(const tabs::TabGroupData& tab_group_data);

 private:
  friend class TabGroupEditorBubbleViewDialogBrowserTest;
  FRIEND_TEST_ALL_PREFIXES(TabStripSaveBrowsertest, AttentionIndicatorIsShown);

  // Returns the opacities of the separators painted by this header.
  TabStyle::SeparatorOpacities GetSeparatorOpacities() const;

  // Calculate the width for this View.
  int GetDesiredWidth() const;
  // Determines if the sync or agent icon should be shown in the header.
  bool ShouldShowHeaderIcon() const;

  // Returns the current animated height of the chip.
  int GetChipHeight() const;

  // Returns the current animated y-position of the chip.
  int GetChipY() const;

  // Updates the local is_collapsed_ state.
  void SetCollapsedState();

  SkColor GetForegroundColor() const;
  std::unique_ptr<views::Background> CreateHeaderChipBackground(
      bool is_titled,
      bool is_focused,
      const gfx::RoundedCornersF& radii) const;

  void UpdateTitleView();
  void UpdateSyncIconView();
  void UpdateAttentionIndicatorView();
  void UpdateIsCollapsed();

  // Creates a squircle (cross between a square and a circle).
  void CreateHeaderWithoutTitle();
  // Creates a round rect, similar to the shape of a tab when hovered but not
  // selected.
  void CreateHeaderWithTitle();

  void UpdateAccessibleName();

  void OnTabGroupDataChanged();
  void ApplyTabGroupData(const tabs::TabGroupData& tab_group_data);
  int GetUnfocusChipWidthWithGap() const;
  void MaybeUpdateHoverStatus(const ui::MouseEvent& event);

  const raw_ref<TabSlotController> tab_slot_controller_;

  // The button rendered before the title chip when a tab group is focused to
  // exit focus mode.
  const raw_ptr<TabGroupUnfocusButton> unfocus_chip_;

  // The title chip for the tab group header which comprises of title text if
  // there is any, and a background color. The size and color of the chip are
  // set in VisualsChanged().
  const raw_ptr<views::View> title_chip_;

  // The title of the tab group. Text and color of the title are set in
  // VisualsChanged().
  const raw_ptr<views::Label> title_;

  // The sync icon that is displayed in the tab group header of saved groups in
  // the tabstrip.
  const raw_ptr<views::ImageView> sync_icon_;

  // The circle indicator rendered after the title when a tab group has
  // needs_attention_ set to true.
  const raw_ptr<views::ImageView> attention_indicator_;

  const raw_ref<const TabGroupStyleViews> group_style_;
  const raw_ptr<const TabStyle> tab_style_;

  // The current title of the group.
  std::u16string group_title_;

  // The current color of the group.
  SkColor color_;

  // Determines if we should show the header icon in front of the title.
  bool should_show_header_icon_;

  // Local saved collapsed state. When this differs from
  // `TabSlotController::IsGroupCollapsed()`, then the collapsed state has
  // changed in the model and we need to react to that.
  bool is_collapsed_;

  // Determines whether the header UI should show the attention indicator needed
  // for collaboration messaging.
  bool needs_attention_ = false;
  bool is_ephemeral_ = false;
  bool is_title_chip_hovered_ = false;
  ui::ImageModel agent_icon_;

  TabGroupEditorBubbleTracker editor_bubble_tracker_;
  base::CallbackListSubscription editor_bubble_opened_subscription_;
  base::CallbackListSubscription editor_bubble_closed_subscription_;
  std::unique_ptr<tabs::TabGroupDataObserver> tab_group_data_observer_;
  base::CallbackListSubscription tab_group_data_observer_subscription_;
  base::ScopedObservation<views::View, views::ViewObserver>
      title_chip_observation_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_TAB_GROUP_HEADER_H_
