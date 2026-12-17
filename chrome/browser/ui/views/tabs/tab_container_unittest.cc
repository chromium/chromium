// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_container.h"

#include <algorithm>
#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_root_view.h"
#include "chrome/browser/ui/views/tabs/dragging/tab_drag_context.h"
#include "chrome/browser/ui/views/tabs/dragging/test/mock_tab_drag_context.h"
#include "chrome/browser/ui/views/tabs/fake_base_tab_strip_controller.h"
#include "chrome/browser/ui/views/tabs/fake_tab_slot_controller.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab/glow_hover_controller.h"
#include "chrome/browser/ui/views/tabs/tab/tab_close_button.h"
#include "chrome/browser/ui/views/tabs/tab_group_header.h"
#include "chrome/browser/ui/views/tabs/tab_group_views.h"
#include "chrome/browser/ui/views/tabs/tab_strip_layout_helper.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/tab_groups/tab_group_id.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/platform/browser_accessibility.h"
#include "ui/accessibility/platform/browser_accessibility_manager.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/screen_base.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/accessibility/tree/widget_ax_manager_test_api.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace {

// Walks up the views hierarchy until it finds a tab view. It returns the
// found tab view, or nullptr if none is found.
views::View* FindTabView(views::View* view) {
  views::View* current = view;
  while (current && !views::IsViewClass<Tab>(current)) {
    current = current->parent();
  }
  return current;
}

ui::AXNodeID AXNodeIDForView(views::View* view) {
  return static_cast<ui::AXNodeID>(view->GetViewAccessibility().GetUniqueId());
}

void ExpectBrowserTabIndices(ui::BrowserAccessibility* tab,
                             int expected_pos_in_set,
                             int expected_set_size) {
  ASSERT_NE(tab, nullptr);
  const std::optional<int> pos_in_set = tab->GetPosInSet();
  ASSERT_TRUE(pos_in_set.has_value());
  EXPECT_EQ(expected_pos_in_set, pos_in_set.value());

  const std::optional<int> set_size = tab->GetSetSize();
  ASSERT_TRUE(set_size.has_value());
  EXPECT_EQ(expected_set_size, set_size.value());
}

// An extension of both `TabDragContext` and `TabDragPositionDelegateBase`.
// The `TabDragContext` base class is needed for `TabContainer` to
// create `TabGroupViews`. The implementation of the methods is not needed
// for the test, which is why `MockTabDrabContext` is used here.
class FakeTabDragContext : public TabDragPositioningDelegateBase,
                           public MockTabDragContext {
  METADATA_HEADER(FakeTabDragContext, MockTabDragContext)
 public:
  FakeTabDragContext() = default;
  ~FakeTabDragContext() override = default;

  void UpdateAnimationTarget(views::View* tab_slot_view,
                             const gfx::Rect& target_bounds) override {}
  bool IsDragSessionActive() const override { return drag_session_active_; }
  bool IsAnimatingDragEnd() const override { return false; }
  void CompleteEndDragAnimations() override {}
  int GetTabDragAreaWidth() const override { return width(); }
  TabDragContext* GetContext() override { return this; }

  void set_drag_session_active(bool active) { drag_session_active_ = active; }

 private:
  bool drag_session_active_ = false;
};

BEGIN_METADATA(FakeTabDragContext)
END_METADATA

class FakeTabContainerController final : public TabContainerController {
 public:
  explicit FakeTabContainerController(TabStripController& tab_strip_controller)
      : tab_strip_controller_(tab_strip_controller) {}
  ~FakeTabContainerController() override = default;

  void set_tab_container(TabContainer* tab_container) {
    tab_container_ = tab_container;
  }

  void set_is_animating_outside_container(bool is_animating_outside_container) {
    is_animating_outside_container_ = is_animating_outside_container;
  }

  bool IsValidModelIndex(int index) const override {
    return tab_strip_controller_->IsValidIndex(index);
  }

  std::optional<int> GetActiveIndex() const override {
    return tab_strip_controller_->GetActiveIndex();
  }

  int NumPinnedTabsInModel() const override {
    for (size_t i = 0;
         i < static_cast<size_t>(tab_strip_controller_->GetCount()); ++i) {
      if (!tab_strip_controller_->IsTabPinned(static_cast<int>(i))) {
        return static_cast<int>(i);
      }
    }

    // All tabs are pinned.
    return tab_strip_controller_->GetCount();
  }

  void OnDropIndexUpdate(std::optional<int> index, bool drop_before) override {
    tab_strip_controller_->OnDropIndexUpdate(index, drop_before);
  }

  bool IsGroupCollapsed(const tab_groups::TabGroupId& group) const override {
    return tab_strip_controller_->IsGroupCollapsed(group);
  }

  std::optional<int> GetFirstTabInGroup(
      const tab_groups::TabGroupId& group) const override {
    return tab_strip_controller_->GetFirstTabInGroup(group);
  }

  gfx::Range ListTabsInGroup(
      const tab_groups::TabGroupId& group) const override {
    return tab_strip_controller_->ListTabsInGroup(group);
  }

  bool IsBrowserClosing() const override {
    return tab_strip_controller_->IsBrowserClosing();
  }

  bool CanExtendDragHandle() const override { return true; }

  const views::View* GetTabClosingModeMouseWatcherHostView() const override {
    return nullptr;
  }

  bool IsAnimatingInTabStrip() const override {
    return (tab_container_ && tab_container_->IsAnimating()) ||
           is_animating_outside_container_;
  }

  void UpdateAnimationTarget(TabSlotView* tab_slot_view,
                             gfx::Rect target_bounds) override {}

  std::optional<tab_groups::TabGroupId> GetFocusedGroup() const override {
    return tab_strip_controller_->GetFocusedGroup();
  }

 private:
  const raw_ref<TabStripController> tab_strip_controller_;
  raw_ptr<const TabContainer> tab_container_;

  // Set this to true to emulate a tab being animated outside `tab_container_`.
  bool is_animating_outside_container_ = false;
};

// Reports a deterministic cursor location so mouse-move synthesis does not
// depend on the host OS pointer position.
class ScopedCursorScreenPoint : public display::ScreenBase {
 public:
  explicit ScopedCursorScreenPoint(const gfx::Point& point)
      : point_(point),
        previous_screen_(display::Screen::SetScreenInstance(nullptr)) {
    ProcessDisplayChanged(previous_screen_->GetPrimaryDisplay(),
                          /*is_primary=*/true);
    display::Screen::SetScreenInstance(this);
  }
  ScopedCursorScreenPoint(const ScopedCursorScreenPoint&) = delete;
  ScopedCursorScreenPoint& operator=(const ScopedCursorScreenPoint&) = delete;
  ~ScopedCursorScreenPoint() override {
    display::Screen::SetScreenInstance(nullptr);
    display::Screen::SetScreenInstance(previous_screen_);
  }

  void set_point(const gfx::Point& point) { point_ = point; }

  // display::ScreenBase:
  gfx::Point GetCursorScreenPoint() override { return point_; }
  display::Display GetDisplayNearestWindow(
      gfx::NativeWindow window) const override {
    return GetPrimaryDisplay();
  }

 private:
  gfx::Point point_;
  const raw_ptr<display::Screen> previous_screen_;
};

class HoverForwardingTabSlotController : public FakeTabSlotController {
 public:
  using FakeTabSlotController::FakeTabSlotController;
  ~HoverForwardingTabSlotController() override = default;

  void ShowHover(Tab* tab, TabStyle::ShowHoverStyle style) override {
    tab->ShowHover(style);
  }

  void HideHover(Tab* tab, TabStyle::HideHoverStyle style) override {
    tab->HideHover(style);
  }
};
}  // namespace

class TabContainerTest : public ChromeViewsTestBase {
 public:
  TabContainerTest()
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED)) {
    scoped_feature_list_.InitAndDisableFeature(tabs::kTabStripUnification);
  }
  TabContainerTest(const TabContainerTest&) = delete;
  TabContainerTest& operator=(const TabContainerTest&) = delete;
  ~TabContainerTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    tab_strip_controller_ = std::make_unique<FakeBaseTabStripController>();
    tab_container_controller_ = std::make_unique<FakeTabContainerController>(
        *(tab_strip_controller_.get()));
    tab_slot_controller_ = CreateTabSlotController();

    std::unique_ptr<FakeTabDragContext> drag_context =
        std::make_unique<FakeTabDragContext>();
    std::unique_ptr<TabContainer> tab_container =
        std::make_unique<TabContainer>(*(tab_container_controller_.get()),
                                       drag_context.get(),
                                       *(tab_slot_controller_.get()));
    tab_container->SetAvailableWidthCallback(base::BindRepeating(
        [](TabContainerTest* test) { return test->tab_container_width_; },
        this));

    tab_container_controller_->set_tab_container(tab_container.get());
    tab_slot_controller_->set_tab_container(tab_container.get());

    widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    tab_container_ =
        widget_->GetRootView()->AddChildView(std::move(tab_container));
    drag_context_ =
        widget_->GetRootView()->AddChildView(std::move(drag_context));
    SetTabContainerWidth(1000);
  }

  void TearDown() override {
    drag_context_ = nullptr;
    tab_container_ = nullptr;
    tab_container_controller_->set_tab_container(nullptr);
    tab_slot_controller_->set_tab_container(nullptr);
    widget_.reset();
    tab_slot_controller_.reset();
    tab_container_controller_.reset();
    tab_strip_controller_.reset();

    ChromeViewsTestBase::TearDown();
  }

 protected:
  virtual std::unique_ptr<FakeTabSlotController> CreateTabSlotController() {
    return std::make_unique<FakeTabSlotController>(tab_strip_controller_.get());
  }

  Tab* AddTab(int model_index,
              std::optional<tab_groups::TabGroupId> group = std::nullopt,
              TabActive active = TabActive::kInactive,
              TabPinned pinned = TabPinned::kUnpinned) {
    std::vector<TabContainer::TabInsertionParams> tabs_params;
    tabs_params.emplace_back(std::make_unique<Tab>(tabs::TabHandle(model_index),
                                                   tab_slot_controller_.get()),
                             model_index, pinned);
    Tab* tab = tab_container_->AddTabs(std::move(tabs_params))[0];
    // The test widget is never shown, so AddTabs() only invalidated the
    // layout. Tests inspect tab bounds right after adding a tab, so lay out
    // now, as showing the widget would.
    tab_container_->CompleteAnimationAndLayout();

    tab_strip_controller_->AddTab(model_index, active, pinned);

    if (active == TabActive::kActive) {
      tab_slot_controller_->SetActiveTab(tab);
    }

    if (group) {
      AddTabToGroup(model_index, group.value());
    }

    return tab;
  }

  // Like AddTab(), but leaves whatever AddTabs() started in place instead of
  // completing it, for tests that look at the insert animation itself.
  Tab* AddTabWithoutCompletingAnimation(int model_index) {
    std::vector<TabContainer::TabInsertionParams> tabs_params;
    tabs_params.emplace_back(std::make_unique<Tab>(tabs::TabHandle(model_index),
                                                   tab_slot_controller_.get()),
                             model_index, TabPinned::kUnpinned);
    Tab* tab = tab_container_->AddTabs(std::move(tabs_params))[0];
    tab_strip_controller_->AddTab(model_index, TabActive::kInactive,
                                  TabPinned::kUnpinned);
    return tab;
  }

  void MoveTab(int from_model_index, int to_model_index) {
    tab_strip_controller_->MoveTab(from_model_index, to_model_index);
    tab_container_->MoveTab(from_model_index, to_model_index);
  }

  // Removes the tab from the viewmodel, but leaves the Tab view itself around
  // so it can animate closed.
  void RemoveTab(int model_index) {
    bool was_active =
        tab_container_->GetTabAtModelIndex(model_index)->IsActive();
    tab_strip_controller_->RemoveTab(model_index);
    tab_container_->RemoveTab(model_index, was_active);
  }

  void ToggleTabGroup(const tab_groups::TabGroupId& group) {
    bool is_collapsed = tab_strip_controller_->IsGroupCollapsed(group);
    tab_strip_controller_->ToggleTabGroupCollapsedState(
        group, ToggleTabGroupCollapsedStateOrigin::kMouse);
    tab_container_->ToggleTabGroup(group, !is_collapsed,
                                   ToggleTabGroupCollapsedStateOrigin::kMouse);
  }

  void AddTabToGroup(int model_index, tab_groups::TabGroupId group) {
    tab_container_->GetTabAtModelIndex(model_index)->SetGroup(group);
    tab_strip_controller_->AddTabToGroup(model_index, group);

    const auto& group_views = tab_container_->get_group_views_for_testing();
    if (group_views.find(group) == group_views.end()) {
      tab_container_->OnGroupCreated(group);
    }

    tab_container_->OnGroupMoved(group);
  }

  void RemoveTabFromGroup(int model_index) {
    Tab* tab = tab_container_->GetTabAtModelIndex(model_index);
    std::optional<tab_groups::TabGroupId> old_group = tab->group();
    DCHECK(old_group);

    tab->SetGroup(std::nullopt);
    tab_strip_controller_->RemoveTabFromGroup(model_index);

    bool group_is_empty = true;
    for (int i = 0; i < tab_container_->GetTabCount(); i++) {
      if (tab_container_->GetTabAtModelIndex(i)->group() == old_group) {
        group_is_empty = false;
      }
    }

    if (group_is_empty) {
      tab_container_->OnGroupClosed(old_group.value());
    } else {
      tab_container_->OnGroupMoved(old_group.value());
    }
  }

  void MoveTabIntoGroup(int index,
                        std::optional<tab_groups::TabGroupId> new_group) {
    std::optional<tab_groups::TabGroupId> old_group =
        tab_container_->GetTabAtModelIndex(index)->group();

    if (old_group.has_value()) {
      RemoveTabFromGroup(index);
    }
    if (new_group.has_value()) {
      AddTabToGroup(index, new_group.value());
    }
  }

  std::vector<TabGroupViews*> ListGroupViews() const {
    std::vector<TabGroupViews*> result;
    for (auto const& group_view_pair :
         tab_container_->get_group_views_for_testing()) {
      result.push_back(group_view_pair.second.get());
    }
    return result;
  }

  // Returns all TabSlotViews in the order that they have as ViewChildren of
  // TabContainer. This should match the actual order that they appear in
  // visually.
  views::View::Views GetTabSlotViewsInFocusOrder() {
    views::View::Views all_children = tab_container_->children();

    const int num_tab_slot_views =
        tab_container_->GetTabCount() +
        tab_container_->get_group_views_for_testing().size();

    return views::View::Views(all_children.begin(),
                              all_children.begin() + num_tab_slot_views);
  }

  // Returns all TabSlotViews in the order that they appear visually. This is
  // the expected order of the ViewChildren of TabContainer.
  views::View::Views GetTabSlotViewsInVisualOrder() {
    views::View::Views ordered_views;

    std::optional<tab_groups::TabGroupId> prev_group;

    for (int i = 0; i < tab_container_->GetTabCount(); ++i) {
      Tab* tab = tab_container_->GetTabAtModelIndex(i);

      // If the current Tab is the first one in a group, first add the
      // TabGroupHeader to the list of views.
      std::optional<tab_groups::TabGroupId> curr_group = tab->group();
      if (curr_group.has_value() && curr_group != prev_group) {
        ordered_views.push_back(
            tab_container_->GetGroupViews(curr_group.value())->header());
      }
      prev_group = curr_group;

      ordered_views.push_back(tab);
    }

    return ordered_views;
  }

  // Makes sure that all tabs have the correct AX indices.
  void VerifyTabIndices() {
    // The indices are refreshed by the next layout.
    views::test::RunScheduledLayout(tab_container_.get());
    for (int i = 0; i < tab_container_->GetTabCount(); ++i) {
      ui::AXNodeData ax_node_data;
      tab_container_->GetTabAtModelIndex(i)
          ->GetViewAccessibility()
          .GetAccessibleNodeData(&ax_node_data);
      EXPECT_EQ(i + 1, ax_node_data.GetIntAttribute(
                           ax::mojom::IntAttribute::kPosInSet));
      EXPECT_EQ(
          tab_container_->GetTabCount(),
          ax_node_data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
    }
  }

  // Checks whether `tab` contains `point_in_tab_container_coords`, where the
  // point is in `tab_container_` coordinates.
  bool IsPointInTab(Tab* tab, const gfx::Point& point_in_tab_container_coords) {
    gfx::Point point_in_tab_coords(point_in_tab_container_coords);
    views::View::ConvertPointToTarget(tab_container_.get(), tab,
                                      &point_in_tab_coords);
    return tab->HitTestPoint(point_in_tab_coords);
  }

  void SetTabContainerWidth(int width) {
    tab_container_width_ = width;
    gfx::Size size(tab_container_width_,
                   GetLayoutConstant(LayoutConstant::kTabStripHeight));
    drag_context_->SetSize(size);
    widget_->SetSize(size);
    tab_container_->SetSize(size);
  }

  // An abridged version of the above that avoids calls to TabContainer::Layout
  // from Widget::SetSize.
  void SetTabContainerWidthSingleLayout(int width) {
    tab_container_width_ = width;
    gfx::Size size(tab_container_width_,
                   GetLayoutConstant(LayoutConstant::kTabStripHeight));
    tab_container_->SetSize(size);
  }

  int GetWidthOfActiveTab() {
    return tab_container_
        ->GetTabAtModelIndex(tab_strip_controller_->GetActiveIndex().value())
        ->width();
  }

  std::unique_ptr<FakeBaseTabStripController> tab_strip_controller_;
  std::unique_ptr<FakeTabContainerController> tab_container_controller_;
  std::unique_ptr<FakeTabSlotController> tab_slot_controller_;
  raw_ptr<FakeTabDragContext> drag_context_;
  raw_ptr<TabContainer> tab_container_;
  std::unique_ptr<views::Widget> widget_;

  // Used to force animation on, so that any tests that rely on animation pass
  // on machines where animation is turned off.
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;

  int tab_container_width_ = 0;

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class TabContainerAccessibilityTreeTest : public TabContainerTest {
 public:
  TabContainerAccessibilityTreeTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures(
        {features::kAccessibilityTreeForViews}, {tabs::kTabStripUnification});
  }
};

TEST_F(TabContainerTest, ExitsClosingModeAtStandardWidth) {
  AddTab(0, std::nullopt, TabActive::kActive);

  // Create just enough tabs so tabs are not full size.
  const int standard_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false);
  while (tab_container_->GetTabAtModelIndex(0)->width() == standard_width) {
    AddTab(0);
    tab_container_->CompleteAnimationAndLayout();
  }

  // The test closes two tabs, we need at least one left over after that.
  ASSERT_GE(tab_container_->GetTabCount(), 3);

  // Enter tab closing mode manually; this would normally happen as the result
  // of a mouse/touch-based tab closure action.
  tab_container_->EnterTabClosingMode(std::nullopt, CloseTabSource::kFromMouse);

  // Close the second-to-last tab; tab closing mode should remain active,
  // constraining tab widths to below full size.
  RemoveTab(tab_container_->GetTabCount() - 2);
  tab_container_->CompleteAnimationAndLayout();
  ASSERT_LT(GetWidthOfActiveTab(), standard_width);

  // Close the last tab; tab closing mode should allow tabs to resize to full
  // size.
  RemoveTab(tab_container_->GetTabCount() - 1);
  tab_container_->CompleteAnimationAndLayout();
  EXPECT_EQ(GetWidthOfActiveTab(), standard_width);
}

TEST_F(TabContainerTest, StaysInClosingModeBelowStandardWidth) {
  AddTab(0, std::nullopt, TabActive::kActive);

  // Create just enough tabs so tabs are not full size.
  const int standard_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false);
  while (tab_container_->GetTabAtModelIndex(0)->width() == standard_width) {
    AddTab(0);
    tab_container_->CompleteAnimationAndLayout();
  }

  // Add one more so removing a tab leaves things below full size.
  AddTab(0);
  tab_container_->CompleteAnimationAndLayout();

  // The test closes two tabs, we need at least one left over after that.
  ASSERT_GE(tab_container_->GetTabCount(), 3);

  // Enter tab closing mode manually; this would normally happen as the result
  // of a mouse/touch-based tab closure action.
  tab_container_->EnterTabClosingMode(std::nullopt, CloseTabSource::kFromMouse);

  // Close the second-to-last tab; tab closing mode should remain active,
  // constraining tab widths to below full size.
  RemoveTab(tab_container_->GetTabCount() - 2);
  tab_container_->CompleteAnimationAndLayout();
  ASSERT_LT(GetWidthOfActiveTab(), standard_width);

  // Close the last tab; tab closing mode should remain active, as there isn't
  // enough room for tabs to be standard width.
  RemoveTab(tab_container_->GetTabCount() - 1);
  tab_container_->CompleteAnimationAndLayout();
  EXPECT_LT(GetWidthOfActiveTab(), standard_width);
}

TEST_F(TabContainerTest, ClosingModeAffectsMinWidth) {
  AddTab(0, std::nullopt, TabActive::kActive);

  // Create just enough tabs so tabs are not full size.
  const int standard_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false);
  while (tab_container_->GetTabAtModelIndex(0)->width() == standard_width) {
    AddTab(0);
    tab_container_->CompleteAnimationAndLayout();
  }

  // Add one more so removing a tab leaves things below full size.
  AddTab(0);
  tab_container_->CompleteAnimationAndLayout();

  // Enter tab closing mode manually; this would normally happen as the result
  // of a mouse/touch-based tab closure action.
  tab_container_->EnterTabClosingMode(std::nullopt, CloseTabSource::kFromMouse);

  RemoveTab(tab_container_->GetTabCount() - 1);
  tab_container_->CompleteAnimationAndLayout();

  // In closing mode, minimum width and preferred width should be equal.
  EXPECT_EQ(tab_container_->GetMinimumSize().width(),
            tab_container_->GetIdealBounds(tab_container_->GetTabCount() - 1)
                .right());
}

// After removing a tab followed by removing a tab in a tabgroup
// Should bring the subsequent tab to its place as expected in
// tab closing mode.
TEST_F(TabContainerTest, RemoveTabInGroupWithTabClosingMode) {
  SetTabContainerWidth(1600);
  AddTab(0, std::nullopt, TabActive::kActive);

  // Create enough tabs so tabs are not full size.
  const int standard_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false);

  // Set a tab_counter to avoid infinite loop
  int tab_counter = 0;
  while ((tab_counter < 100) &&
         (tab_container_->GetTabAtModelIndex(0)->width() == standard_width ||
          tab_container_->GetTabCount() < 10)) {
    AddTab(0);
    tab_container_->CompleteAnimationAndLayout();
    tab_counter += 1;
  }

  // add the first two tabs to a group
  tab_groups::TabGroupId group1 = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(1, group1);
  AddTabToGroup(2, group1);
  AddTabToGroup(3, group1);

  // Remove the second from last tab
  tab_container_->EnterTabClosingMode(std::nullopt, CloseTabSource::kFromMouse);
  RemoveTab(tab_container_->GetTabCount() - 2);
  tab_container_->CompleteAnimationAndLayout();

  // Get the group tab's close button center point
  Tab* tab = tab_container_->GetTabAtModelIndex(1);
  TabCloseButton* tab_close_button = tab->close_button();
  gfx::Point tab_center = tab_close_button->GetBoundsInScreen().CenterPoint();

  // Remove the tab
  tab_container_->EnterTabClosingMode(std::nullopt, CloseTabSource::kFromMouse);
  tab_container_->OnGroupContentsChanged(group1);
  RemoveTab(1);
  tab_container_->CompleteAnimationAndLayout();

  // Check if the next tab moves to its place
  Tab* tab_next = tab_container_->GetTabAtModelIndex(1);
  raw_ptr<TabCloseButton> tab_next_close_button = tab_next->close_button();
  EXPECT_TRUE(tab_next_close_button->GetBoundsInScreen().Contains(tab_center));
}

TEST_F(TabContainerTest, StaysInClosingModeWithFocusedGroupBelowStandardWidth) {
  base::test::ScopedFeatureList feature_list(features::kTabGroupsFocusing);

  // Add initial ungrouped tabs.
  AddTab(0);
  AddTab(1);

  // Add grouped tabs.
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();

  // Calculate the number of tabs needed to overflow the container width so
  // tabs are shrunk below standard width.
  const int standard_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false);
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  const int tab_effective_width = standard_width - tab_overlap;
  const int num_grouped_tabs = (tab_container_width_ / tab_effective_width) + 2;

  for (int i = 0; i < num_grouped_tabs; ++i) {
    AddTab(2 + i, group);
  }

  // Add an ungrouped tab after the group.
  AddTab(tab_container_->GetTabCount());

  // Focus the group.
  tab_strip_controller_->SetFocusedGroupForTesting(group);
  tab_container_->CompleteAnimationAndLayout();

  const int initial_grouped_tab_width =
      tab_container_->GetTabAtModelIndex(2)->width();
  ASSERT_LT(initial_grouped_tab_width, standard_width);

  // Enter tab closing mode manually (as happens on mouse click).
  tab_container_->EnterTabClosingMode(std::nullopt, CloseTabSource::kFromMouse);

  // Close a tab in the middle of the focused group.
  int close_index = tab_strip_controller_->ListTabsInGroup(group).start() + 1;
  RemoveTab(close_index);
  tab_container_->CompleteAnimationAndLayout();

  // Tab closing mode should remain active, keeping tab widths below standard
  // width.
  EXPECT_TRUE(tab_container_->InTabClose());
  EXPECT_EQ(tab_container_->GetTabAtModelIndex(2)->width(),
            initial_grouped_tab_width);
}

TEST_F(TabContainerTest, ClosingLastVisibleTabInFocusedGroupExitsClosingMode) {
  base::test::ScopedFeatureList feature_list(features::kTabGroupsFocusing);

  // Add initial ungrouped tabs.
  AddTab(0);
  AddTab(1);

  // Add one grouped tab.
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTab(2, group);

  // Add an ungrouped tab after the group.
  AddTab(3);

  // Focus the group so only tab 2 is visible.
  tab_strip_controller_->SetFocusedGroupForTesting(group);
  tab_container_->CompleteAnimationAndLayout();

  // Enter tab closing mode manually.
  tab_container_->EnterTabClosingMode(std::nullopt, CloseTabSource::kFromMouse);

  // Close the only visible tab (index 2).
  RemoveTab(2);
  tab_container_->CompleteAnimationAndLayout();

  // Closing the last visible tab should exit tab closing mode.
  EXPECT_FALSE(tab_container_->InTabClose());
}

TEST_F(TabContainerTest, ClosingTrailingmostVisibleTabInFocusedGroup) {
  base::test::ScopedFeatureList feature_list(features::kTabGroupsFocusing);

  // Add initial ungrouped tabs.
  AddTab(0);
  AddTab(1);

  // Add grouped tabs.
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  const int standard_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false);
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  const int tab_effective_width = standard_width - tab_overlap;

  // Add enough tabs so that tabs are shrunk below standard width, and removing
  // one trailing tab still leaves the remaining tabs shrunk below standard
  // width.
  const int num_grouped_tabs = (tab_container_width_ / tab_effective_width) + 3;
  for (int i = 0; i < num_grouped_tabs; ++i) {
    AddTab(2 + i, group);
  }

  // Add an ungrouped tab after the group.
  AddTab(tab_container_->GetTabCount());

  // Focus the group.
  tab_strip_controller_->SetFocusedGroupForTesting(group);
  tab_container_->CompleteAnimationAndLayout();

  const int initial_grouped_tab_width =
      tab_container_->GetTabAtModelIndex(2)->width();
  ASSERT_LT(initial_grouped_tab_width, standard_width);

  // Enter tab closing mode manually.
  tab_container_->EnterTabClosingMode(std::nullopt, CloseTabSource::kFromMouse);

  // Close the trailingmost tab in the focused group.
  const int last_group_tab_index =
      tab_strip_controller_->ListTabsInGroup(group).end() - 1;
  RemoveTab(last_group_tab_index);
  tab_container_->CompleteAnimationAndLayout();

  // Closing the trailingmost visible tab should keep tab closing mode active
  // while allowing remaining tabs to strictly expand within the available
  // width.
  EXPECT_TRUE(tab_container_->InTabClose());
  EXPECT_GT(tab_container_->GetTabAtModelIndex(2)->width(),
            initial_grouped_tab_width);
  EXPECT_LT(tab_container_->GetTabAtModelIndex(2)->width(), standard_width);
}

// Verifies target bounds during removal animation for an ungrouped tab preceded
// by another tab.
TEST_F(TabContainerTest, UngroupedTabClosingTargetBounds) {
  AddTab(0);
  AddTab(1);
  tab_container_->CompleteAnimationAndLayout();

  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  Tab* closing_tab = tab_container_->GetTabAtModelIndex(1);
  gfx::Rect prev_tab_bounds = tab_container_->GetIdealBounds(0);

  RemoveTab(1);
  gfx::Rect target_bounds =
      tab_container_->GetBoundsAnimatorForTesting().GetTargetBounds(
          closing_tab);
  EXPECT_EQ(target_bounds.x(), prev_tab_bounds.right() - tab_overlap);
  EXPECT_EQ(target_bounds.width(), tab_overlap);
}

// Verifies target bounds during removal animation for the first tab in a group
// at model index > 0.
TEST_F(TabContainerTest, FirstTabInGroupClosingTargetBounds) {
  AddTab(0);
  AddTab(1);
  AddTab(2);
  tab_groups::TabGroupId group1 = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(1, group1);
  AddTabToGroup(2, group1);
  tab_container_->CompleteAnimationAndLayout();

  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  Tab* closing_tab = tab_container_->GetTabAtModelIndex(1);
  gfx::Rect header_bounds = tab_container_->GetIdealBounds(group1);

  RemoveTab(1);
  gfx::Rect target_bounds =
      tab_container_->GetBoundsAnimatorForTesting().GetTargetBounds(
          closing_tab);
  EXPECT_EQ(target_bounds.x(), header_bounds.right() - tab_overlap);
  EXPECT_EQ(target_bounds.width(), tab_overlap);
}

// Verifies target bounds during removal animation for the first tab in a group
// at the start of the tabstrip (model index 0).
TEST_F(TabContainerTest, FirstTabInGroupAtStartClosingTargetBounds) {
  AddTab(0);
  AddTab(1);
  tab_groups::TabGroupId group0 = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group0);
  AddTabToGroup(1, group0);
  tab_container_->CompleteAnimationAndLayout();

  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  Tab* closing_tab = tab_container_->GetTabAtModelIndex(0);
  gfx::Rect header_bounds = tab_container_->GetIdealBounds(group0);

  RemoveTab(0);
  gfx::Rect target_bounds =
      tab_container_->GetBoundsAnimatorForTesting().GetTargetBounds(
          closing_tab);
  EXPECT_EQ(target_bounds.x(), header_bounds.right() - tab_overlap);
  EXPECT_EQ(target_bounds.width(), tab_overlap);

  tab_container_->CompleteAnimationAndLayout();
}

// Verifies target bounds during removal animation for an ungrouped tab at index
// 0 followed by a tab group at index 1.
TEST_F(TabContainerTest, UngroupedTabBeforeGroupClosingTargetBounds) {
  AddTab(0);
  AddTab(1);
  AddTab(2);
  tab_groups::TabGroupId group1 = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(1, group1);
  AddTabToGroup(2, group1);
  tab_container_->CompleteAnimationAndLayout();

  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  Tab* closing_tab = tab_container_->GetTabAtModelIndex(0);

  RemoveTab(0);
  gfx::Rect target_bounds =
      tab_container_->GetBoundsAnimatorForTesting().GetTargetBounds(
          closing_tab);
  EXPECT_EQ(target_bounds.x(), 0);
  EXPECT_EQ(target_bounds.width(), tab_overlap);
}

// Tabs inserted into a visible strip within one task share a single animation
// to the ideal bounds, started from a posted task. Until it runs, the container
// reports that it is animating although no view is being animated yet.
TEST_F(TabContainerTest, InsertAnimationsStartOncePerTask) {
  widget_->Show();
  AddTab(0, std::nullopt, TabActive::kActive);
  const views::BoundsAnimator& bounds_animator =
      tab_container_->GetBoundsAnimatorForTesting();
  ASSERT_FALSE(tab_container_->IsAnimating());

  for (int model_index = 1; model_index <= 2; ++model_index) {
    Tab* const tab = AddTabWithoutCompletingAnimation(model_index);
    EXPECT_TRUE(tab_container_->IsAnimating());
    EXPECT_FALSE(bounds_animator.IsAnimating());
    // The tab waits at its starting bounds for the posted pass.
    EXPECT_NE(tab->bounds(), tab_container_->GetIdealBounds(model_index));
  }

  // The posted pass starts every tab's animation to its ideal bounds. The
  // animation may already have ended, in which case GetTargetBounds() returns
  // the tab's bounds, so the check below holds either way.
  task_environment()->RunUntilIdle();
  for (int model_index = 0; model_index < 3; ++model_index) {
    EXPECT_EQ(bounds_animator.GetTargetBounds(
                  tab_container_->GetTabAtModelIndex(model_index)),
              tab_container_->GetIdealBounds(model_index));
  }
}

// Completing the animation before the posted pass runs drops the pass, so the
// strip stays in the laid-out steady state.
TEST_F(TabContainerTest, CompletingAnimationDropsPendingInsertAnimation) {
  widget_->Show();
  AddTab(0, std::nullopt, TabActive::kActive);
  const views::BoundsAnimator& bounds_animator =
      tab_container_->GetBoundsAnimatorForTesting();

  Tab* const tab = AddTabWithoutCompletingAnimation(1);
  ASSERT_TRUE(tab_container_->IsAnimating());

  tab_container_->CompleteAnimationAndLayout();
  EXPECT_FALSE(tab_container_->IsAnimating());

  task_environment()->RunUntilIdle();
  EXPECT_FALSE(tab_container_->IsAnimating());
  EXPECT_FALSE(bounds_animator.IsAnimating());
  EXPECT_EQ(tab->bounds(), tab_container_->GetIdealBounds(1));
}

// Without rich animations a pass finishes as soon as it starts, so it is not
// deferred: the strip is at rest again when AddTabs() returns, as it was
// before passes were coalesced.
TEST_F(TabContainerTest, InsertAnimationIsNotDeferredWithoutRichAnimations) {
  // The fixture forces rich animations on, and the test API ignores a second
  // forced mode, so release the fixture's first.
  animation_mode_reset_.reset();
  animation_mode_reset_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  widget_->Show();
  AddTab(0, std::nullopt, TabActive::kActive);

  Tab* const tab = AddTabWithoutCompletingAnimation(1);
  EXPECT_FALSE(tab_container_->IsAnimating());
  EXPECT_EQ(tab->bounds(), tab_container_->GetIdealBounds(1));
}

// A layout that runs before the posted pass (the parent laying the strip out
// in the same task, or a frame whose task was queued first) runs the pass
// first, so that it decides about snapping and slot visibility from the same
// state it saw when the pass ran at insertion time.
TEST_F(TabContainerTest, LayoutRunsPendingInsertAnimationFirst) {
  widget_->Show();
  AddTab(0, std::nullopt, TabActive::kActive);
  const views::BoundsAnimator& bounds_animator =
      tab_container_->GetBoundsAnimatorForTesting();

  Tab* const tab = AddTabWithoutCompletingAnimation(1);
  ASSERT_TRUE(tab_container_->IsAnimating());
  ASSERT_FALSE(bounds_animator.IsAnimating());

  views::test::RunScheduledLayout(tab_container_.get());
  EXPECT_TRUE(bounds_animator.IsAnimating());
  EXPECT_EQ(bounds_animator.GetTargetBounds(tab),
            tab_container_->GetIdealBounds(1));
  // The layout left the tab where its animation starts, as it does during a
  // running animation, and kept it visible.
  EXPECT_NE(tab->bounds(), tab_container_->GetIdealBounds(1));
  EXPECT_TRUE(tab->GetVisible());

  // The posted task was cancelled, so nothing changes when it comes up.
  task_environment()->RunUntilIdle();
  EXPECT_EQ(bounds_animator.GetTargetBounds(tab),
            tab_container_->GetIdealBounds(1));
  EXPECT_TRUE(tab->GetVisible());
}

// Verifies child view order matches model order.
TEST_F(TabContainerTest, TabViewOrder) {
  AddTab(0);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());
  AddTab(1);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());
  AddTab(2);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());

  MoveTab(0, 1);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());
  MoveTab(1, 2);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());
  MoveTab(1, 0);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());
  MoveTab(0, 2);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());
}

// Verifies child view order matches slot order with group headers.
TEST_F(TabContainerTest, TabViewOrderWithGroups) {
  AddTab(0);
  AddTab(1);
  AddTab(2);
  AddTab(3);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());

  tab_groups::TabGroupId group1 = tab_groups::TabGroupId::GenerateNew();
  tab_groups::TabGroupId group2 = tab_groups::TabGroupId::GenerateNew();

  // Add multiple tabs to a group and verify view order.
  AddTabToGroup(0, group1);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());
  AddTabToGroup(1, group1);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());

  // Move tabs within a group and verify view order.
  MoveTab(1, 0);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());

  // Add a single tab to a group and verify view order.
  AddTabToGroup(2, group2);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());

  // Move and add tabs near a group and verify view order.
  AddTab(2);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());
  MoveTab(4, 3);
  EXPECT_EQ(GetTabSlotViewsInFocusOrder(), GetTabSlotViewsInVisualOrder());
}

// Verifies GetChildIndexForSlotView() computes the children() index matching
// the layout model's slot order, and stays consistent through inserts and
// moves.
TEST_F(TabContainerTest, GetChildIndexForSlotView) {
  const auto expect_indices_match_children = [&]() {
    for (int i = 0; i < tab_container_->GetTabCount(); ++i) {
      Tab* const tab = tab_container_->GetTabAtModelIndex(i);
      EXPECT_EQ(tab_container_
                    ->children()[tab_container_->GetChildIndexForSlotView(tab)],
                tab);
    }
  };

  Tab* tab0 = AddTab(0);
  EXPECT_EQ(0u, tab_container_->GetChildIndexForSlotView(tab0));

  // Appending places the new tab after existing ones.
  Tab* tab1 = AddTab(1);
  EXPECT_EQ(1u, tab_container_->GetChildIndexForSlotView(tab1));

  // Inserting in the middle shifts successors.
  Tab* middle = AddTab(1);
  EXPECT_EQ(1u, tab_container_->GetChildIndexForSlotView(middle));
  EXPECT_EQ(2u, tab_container_->GetChildIndexForSlotView(tab1));
  expect_indices_match_children();

  // Moves keep the mapping consistent.
  MoveTab(0, 2);
  expect_indices_match_children();
  MoveTab(2, 1);
  expect_indices_match_children();
}

// Verifies GetChildIndexForSlotView() accounts for group headers, which
// occupy their own slot in children().
TEST_F(TabContainerTest, GetChildIndexForSlotViewWithGroups) {
  AddTab(0);
  AddTab(1);
  AddTab(2);

  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(1, group);

  // The header slots immediately before the group's first tab.
  TabGroupHeader* const header = tab_container_->GetGroupViews(group)->header();
  EXPECT_EQ(1u, tab_container_->GetChildIndexForSlotView(header));
  EXPECT_EQ(2u, tab_container_->GetChildIndexForSlotView(
                    tab_container_->GetTabAtModelIndex(1)));
  EXPECT_EQ(3u, tab_container_->GetChildIndexForSlotView(
                    tab_container_->GetTabAtModelIndex(2)));

  // Every slot view is found at its computed index in children().
  for (views::View* view : GetTabSlotViewsInVisualOrder()) {
    TabSlotView* const slot_view = static_cast<TabSlotView*>(view);
    EXPECT_EQ(
        tab_container_
            ->children()[tab_container_->GetChildIndexForSlotView(slot_view)],
        slot_view);
  }
}

namespace {
ui::DropTargetEvent MakeEventForDragLocation(const gfx::Point& p) {
  return ui::DropTargetEvent({}, gfx::PointF(p), {},
                             ui::DragDropTypes::DRAG_LINK);
}
}  // namespace

TEST_F(TabContainerTest, DropIndexForDragLocationIsCorrect) {
  auto group = tab_groups::TabGroupId::GenerateNew();
  Tab* tab1 = AddTab(0, std::nullopt, TabActive::kActive);
  Tab* tab2 = AddTab(1, group);
  Tab* tab3 = AddTab(2, group);
  tab_container_->CompleteAnimationAndLayout();

  TabGroupHeader* const group_header =
      tab_container_->GetGroupViews(group)->header();

  using DropIndex = BrowserRootView::DropIndex;
  using BrowserRootView::DropIndex::GroupInclusion::kDontIncludeInGroup;
  using BrowserRootView::DropIndex::GroupInclusion::kIncludeInGroup;
  using BrowserRootView::DropIndex::RelativeToIndex::kInsertBeforeIndex;
  using BrowserRootView::DropIndex::RelativeToIndex::kReplaceIndex;

  // Check dragging near the edge of each tab.
  EXPECT_EQ((DropIndex{.index = 0,
                       .relative_to_index = kInsertBeforeIndex,
                       .group_inclusion = kDontIncludeInGroup}),
            tab_container_->GetDropIndex(MakeEventForDragLocation(
                tab1->bounds().left_center() + gfx::Vector2d(1, 0))));
  EXPECT_EQ((DropIndex{.index = 1,
                       .relative_to_index = kInsertBeforeIndex,
                       .group_inclusion = kDontIncludeInGroup}),
            tab_container_->GetDropIndex(MakeEventForDragLocation(
                tab1->bounds().right_center() + gfx::Vector2d(-1, 0))));
  EXPECT_EQ((DropIndex{.index = 1,
                       .relative_to_index = kInsertBeforeIndex,
                       .group_inclusion = kIncludeInGroup}),
            tab_container_->GetDropIndex(MakeEventForDragLocation(
                tab2->bounds().left_center() + gfx::Vector2d(1, 0))));
  EXPECT_EQ((DropIndex{.index = 2,
                       .relative_to_index = kInsertBeforeIndex,
                       .group_inclusion = kDontIncludeInGroup}),
            tab_container_->GetDropIndex(MakeEventForDragLocation(
                tab2->bounds().right_center() + gfx::Vector2d(-1, 0))));
  EXPECT_EQ((DropIndex{.index = 2,
                       .relative_to_index = kInsertBeforeIndex,
                       .group_inclusion = kDontIncludeInGroup}),
            tab_container_->GetDropIndex(MakeEventForDragLocation(
                tab3->bounds().left_center() + gfx::Vector2d(1, 0))));
  EXPECT_EQ((DropIndex{.index = 3,
                       .relative_to_index = kInsertBeforeIndex,
                       .group_inclusion = kDontIncludeInGroup}),
            tab_container_->GetDropIndex(MakeEventForDragLocation(
                tab3->bounds().right_center() + gfx::Vector2d(-1, 0))));

  // Check dragging in the center of each tab.
  EXPECT_EQ((DropIndex{.index = 0,
                       .relative_to_index = kReplaceIndex,
                       .group_inclusion = kDontIncludeInGroup}),
            tab_container_->GetDropIndex(
                MakeEventForDragLocation(tab1->bounds().CenterPoint())));
  EXPECT_EQ((DropIndex{.index = 1,
                       .relative_to_index = kReplaceIndex,
                       .group_inclusion = kDontIncludeInGroup}),
            tab_container_->GetDropIndex(
                MakeEventForDragLocation(tab2->bounds().CenterPoint())));
  EXPECT_EQ((DropIndex{.index = 2,
                       .relative_to_index = kReplaceIndex,
                       .group_inclusion = kDontIncludeInGroup}),
            tab_container_->GetDropIndex(
                MakeEventForDragLocation(tab3->bounds().CenterPoint())));

  // Check dragging over group header.
  // The left half of the header should drop outside the group.
  EXPECT_EQ((DropIndex{.index = 1,
                       .relative_to_index = kInsertBeforeIndex,
                       .group_inclusion = kDontIncludeInGroup}),
            tab_container_->GetDropIndex(MakeEventForDragLocation(
                group_header->bounds().CenterPoint() + gfx::Vector2d(-1, 0))));
  // The right half of the header should drop inside the group.
  EXPECT_EQ((DropIndex{.index = 1,
                       .relative_to_index = kInsertBeforeIndex,
                       .group_inclusion = kIncludeInGroup}),
            tab_container_->GetDropIndex(MakeEventForDragLocation(
                group_header->bounds().CenterPoint() + gfx::Vector2d(1, 0))));
}

TEST_F(TabContainerTest, AccessibilityData) {
  ui::AXNodeData tab_container_data;
  tab_container_->GetViewAccessibility().GetAccessibleNodeData(
      &tab_container_data);
  EXPECT_EQ(ax::mojom::Role::kTabList, tab_container_data.role);
  EXPECT_TRUE(tab_container_data.HasState(ax::mojom::State::kMultiselectable));

  // When adding tabs, indices should be set.
  AddTab(0);
  AddTab(1, std::nullopt, TabActive::kActive);
  VerifyTabIndices();

  AddTab(0);
  VerifyTabIndices();

  RemoveTab(1);
  VerifyTabIndices();

  MoveTab(1, 0);
  VerifyTabIndices();
}

TEST_F(TabContainerAccessibilityTreeTest,
       BrowserAccessibilityExposesTabIndices) {
  if (!views::ViewAccessibility::IsViewsAccessibilityTreeEnabled()) {
    GTEST_SKIP() << "ViewsAX not supported on this platform";
  }

  ASSERT_NE(widget_->ax_manager(), nullptr);
  views::WidgetAXManagerTestApi api(widget_->ax_manager());
  api.Enable();

  Tab* const first_tab = AddTab(0);
  Tab* const second_tab = AddTab(1, std::nullopt, TabActive::kActive);
  Tab* const third_tab = AddTab(2);

  api.WaitForNextSerialization();

  ui::BrowserAccessibilityManager* const browser_manager =
      api.ax_tree_manager();
  ASSERT_NE(browser_manager, nullptr);

  ui::BrowserAccessibility* const browser_tab_container =
      browser_manager->GetFromID(AXNodeIDForView(tab_container_));
  ASSERT_NE(browser_tab_container, nullptr);
  EXPECT_EQ(ax::mojom::Role::kTabList, browser_tab_container->GetRole());

  ExpectBrowserTabIndices(
      browser_manager->GetFromID(AXNodeIDForView(first_tab)), 1, 3);
  ExpectBrowserTabIndices(
      browser_manager->GetFromID(AXNodeIDForView(second_tab)), 2, 3);
  ExpectBrowserTabIndices(
      browser_manager->GetFromID(AXNodeIDForView(third_tab)), 3, 3);
}

TEST_F(TabContainerTest, GetEventHandlerForOverlappingArea) {
  Tab* left_tab = AddTab(0);
  Tab* active_tab = AddTab(1, std::nullopt, TabActive::kActive);
  Tab* right_tab = AddTab(2);
  Tab* most_right_tab = AddTab(3);
  tab_container_->CompleteAnimationAndLayout();

  left_tab->SetBoundsRect(gfx::Rect(gfx::Point(0, 0), gfx::Size(200, 20)));
  active_tab->SetBoundsRect(gfx::Rect(gfx::Point(150, 0), gfx::Size(200, 20)));
  ASSERT_TRUE(active_tab->IsActive());

  right_tab->SetBoundsRect(gfx::Rect(gfx::Point(300, 0), gfx::Size(200, 20)));
  most_right_tab->SetBoundsRect(
      gfx::Rect(gfx::Point(450, 0), gfx::Size(200, 20)));

  // Test that active tabs gets events from area in which it overlaps with its
  // left neighbour.
  gfx::Point left_overlap(
      (active_tab->x() + left_tab->bounds().right() + 1) / 2,
      active_tab->bounds().bottom() - 1);

  // Sanity check that the point is in both active and left tab.
  ASSERT_TRUE(IsPointInTab(active_tab, left_overlap));
  ASSERT_TRUE(IsPointInTab(left_tab, left_overlap));

  EXPECT_EQ(active_tab,
            FindTabView(tab_container_->GetEventHandlerForPoint(left_overlap)));

  // Test that active tabs gets events from area in which it overlaps with its
  // right neighbour.
  gfx::Point right_overlap((active_tab->bounds().right() + right_tab->x()) / 2,
                           active_tab->bounds().bottom() - 1);

  // Sanity check that the point is in both active and right tab.
  ASSERT_TRUE(IsPointInTab(active_tab, right_overlap));
  ASSERT_TRUE(IsPointInTab(right_tab, right_overlap));

  EXPECT_EQ(
      active_tab,
      FindTabView(tab_container_->GetEventHandlerForPoint(right_overlap)));

  // Test that if neither of tabs is active, the left one is selected.
  gfx::Point unactive_overlap(
      (right_tab->x() + most_right_tab->bounds().right() + 1) / 2,
      right_tab->bounds().bottom() - 1);

  // Sanity check that the point is in both active and left tab.
  ASSERT_TRUE(IsPointInTab(right_tab, unactive_overlap));
  ASSERT_TRUE(IsPointInTab(most_right_tab, unactive_overlap));

  EXPECT_EQ(
      right_tab,
      FindTabView(tab_container_->GetEventHandlerForPoint(unactive_overlap)));
}

TEST_F(TabContainerTest, GetTooltipHandler) {
  Tab* left_tab = AddTab(0);
  Tab* active_tab = AddTab(1, std::nullopt, TabActive::kActive);
  Tab* right_tab = AddTab(2);
  Tab* most_right_tab = AddTab(3);
  tab_container_->CompleteAnimationAndLayout();

  // Verify that the active tab will be a tooltip handler for points that hit
  // it.
  left_tab->SetBoundsRect(gfx::Rect(gfx::Point(0, 0), gfx::Size(200, 20)));
  active_tab->SetBoundsRect(gfx::Rect(gfx::Point(150, 0), gfx::Size(200, 20)));
  ASSERT_TRUE(active_tab->IsActive());

  right_tab->SetBoundsRect(gfx::Rect(gfx::Point(300, 0), gfx::Size(200, 20)));
  most_right_tab->SetBoundsRect(
      gfx::Rect(gfx::Point(450, 0), gfx::Size(200, 20)));

  // Test that active_tab handles tooltips from area in which it overlaps with
  // its left neighbour.
  gfx::Point left_overlap(
      (active_tab->x() + left_tab->bounds().right() + 1) / 2,
      active_tab->bounds().bottom() - 1);

  // Sanity check that the point is in both active and left tab.
  ASSERT_TRUE(IsPointInTab(active_tab, left_overlap));
  ASSERT_TRUE(IsPointInTab(left_tab, left_overlap));

  EXPECT_EQ(
      active_tab,
      FindTabView(tab_container_->GetTooltipHandlerForPoint(left_overlap)));

  // Test that active_tab handles tooltips from area in which it overlaps with
  // its right neighbour.
  gfx::Point right_overlap((active_tab->bounds().right() + right_tab->x()) / 2,
                           active_tab->bounds().bottom() - 1);

  // Sanity check that the point is in both active and right tab.
  ASSERT_TRUE(IsPointInTab(active_tab, right_overlap));
  ASSERT_TRUE(IsPointInTab(right_tab, right_overlap));

  EXPECT_EQ(
      active_tab,
      FindTabView(tab_container_->GetTooltipHandlerForPoint(right_overlap)));

  // Test that if neither of tabs is active, the left one is selected.
  gfx::Point unactive_overlap(
      (right_tab->x() + most_right_tab->bounds().right() + 1) / 2,
      right_tab->bounds().bottom() - 1);

  // Sanity check that the point is in both tabs.
  ASSERT_TRUE(IsPointInTab(right_tab, unactive_overlap));
  ASSERT_TRUE(IsPointInTab(most_right_tab, unactive_overlap));

  EXPECT_EQ(
      right_tab,
      FindTabView(tab_container_->GetTooltipHandlerForPoint(unactive_overlap)));

  // Confirm that tab strip doe not return tooltip handler for points that
  // don't hit it.
  EXPECT_FALSE(tab_container_->GetTooltipHandlerForPoint(gfx::Point(-1, 2)));
}

TEST_F(TabContainerTest, GroupHeaderBasics) {
  AddTab(0);

  Tab* tab = tab_container_->GetTabAtModelIndex(0);
  const int first_slot_x = tab->x();

  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group);
  tab_container_->CompleteAnimationAndLayout();

  std::vector<TabGroupViews*> views = ListGroupViews();
  EXPECT_EQ(1u, views.size());
  TabGroupHeader* header = views[0]->header();
  EXPECT_EQ(first_slot_x, header->x());
  EXPECT_GT(header->width(), 0);
  EXPECT_EQ(header->bounds().right() - TabStyle::Get()->GetTabOverlap(),
            tab->x());
  EXPECT_EQ(tab->height(), header->height());
}

TEST_F(TabContainerTest, GroupHeaderBetweenTabs) {
  AddTab(0);
  AddTab(1);
  tab_container_->CompleteAnimationAndLayout();

  const int second_slot_x = tab_container_->GetTabAtModelIndex(1)->x();

  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(1, group);
  tab_container_->CompleteAnimationAndLayout();

  TabGroupHeader* header = ListGroupViews()[0]->header();
  EXPECT_EQ(header->x(), second_slot_x);
}

TEST_F(TabContainerTest, GroupHeaderMovesRightWithTab) {
  for (int i = 0; i < 4; i++) {
    AddTab(i);
  }
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(1, group);
  tab_container_->CompleteAnimationAndLayout();

  MoveTab(1, 2);
  tab_container_->CompleteAnimationAndLayout();

  TabGroupHeader* header = ListGroupViews()[0]->header();
  // Header is now left of tab 2.
  EXPECT_LT(tab_container_->GetTabAtModelIndex(1)->x(), header->x());
  EXPECT_LT(header->x(), tab_container_->GetTabAtModelIndex(2)->x());
}

TEST_F(TabContainerTest, GroupHeaderMovesLeftWithTab) {
  for (int i = 0; i < 4; i++) {
    AddTab(i);
  }
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(2, group);
  tab_container_->CompleteAnimationAndLayout();

  MoveTab(2, 1);
  tab_container_->CompleteAnimationAndLayout();

  TabGroupHeader* header = ListGroupViews()[0]->header();
  // Header is now left of tab 1.
  EXPECT_LT(tab_container_->GetTabAtModelIndex(0)->x(), header->x());
  EXPECT_LT(header->x(), tab_container_->GetTabAtModelIndex(1)->x());
}

TEST_F(TabContainerTest, GroupHeaderDoesntMoveReorderingTabsInGroup) {
  for (int i = 0; i < 4; i++) {
    AddTab(i);
  }
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(1, group);
  AddTabToGroup(2, group);
  tab_container_->CompleteAnimationAndLayout();

  TabGroupHeader* header = ListGroupViews()[0]->header();
  const int initial_header_x = header->x();
  Tab* tab1 = tab_container_->GetTabAtModelIndex(1);
  const int initial_tab_1_x = tab1->x();
  Tab* tab2 = tab_container_->GetTabAtModelIndex(2);
  const int initial_tab_2_x = tab2->x();

  MoveTab(1, 2);
  tab_container_->CompleteAnimationAndLayout();

  // Header has not moved.
  EXPECT_EQ(initial_header_x, header->x());
  EXPECT_EQ(initial_tab_1_x, tab2->x());
  EXPECT_EQ(initial_tab_2_x, tab1->x());
}

TEST_F(TabContainerTest, GroupHeaderMovesOnRegrouping) {
  for (int i = 0; i < 3; i++) {
    AddTab(i);
  }
  tab_groups::TabGroupId group0 = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group0);
  tab_groups::TabGroupId group1 = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(1, group1);
  AddTabToGroup(2, group1);
  tab_container_->CompleteAnimationAndLayout();

  std::vector<TabGroupViews*> views = ListGroupViews();
  auto views_it = std::ranges::find(views, group1, [](TabGroupViews* view) {
    return view->header()->group();
  });
  ASSERT_TRUE(views_it != views.end());
  TabGroupViews* group1_views = *views_it;

  // Change groups in a way so that the header should swap with the tab, without
  // an explicit MoveTab call.
  MoveTabIntoGroup(1, group0);
  tab_container_->CompleteAnimationAndLayout();

  // Header is now right of tab 1.
  EXPECT_LT(tab_container_->GetTabAtModelIndex(1)->x(),
            group1_views->header()->x());
  EXPECT_LT(group1_views->header()->x(),
            tab_container_->GetTabAtModelIndex(2)->x());
}

TEST_F(TabContainerTest, UngroupedTabMovesLeftOfHeader) {
  for (int i = 0; i < 2; i++) {
    AddTab(i);
  }
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group);
  tab_container_->CompleteAnimationAndLayout();

  MoveTab(1, 0);
  tab_container_->CompleteAnimationAndLayout();

  // Header is right of tab 0.
  TabGroupHeader* header = ListGroupViews()[0]->header();
  EXPECT_LT(tab_container_->GetTabAtModelIndex(0)->x(), header->x());
  EXPECT_LT(header->x(), tab_container_->GetTabAtModelIndex(1)->x());
}

TEST_F(TabContainerTest, DeleteTabGroupViewsWhenEmpty) {
  AddTab(0);
  AddTab(1);
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group);
  AddTabToGroup(1, group);
  RemoveTabFromGroup(0);

  EXPECT_EQ(1u, ListGroupViews().size());
  RemoveTabFromGroup(1);
  EXPECT_EQ(0u, ListGroupViews().size());
}

TEST_F(TabContainerTest, GroupUnderlineBasics) {
  AddTab(0);
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group);
  tab_container_->CompleteAnimationAndLayout();

  std::vector<TabGroupViews*> views = ListGroupViews();
  EXPECT_EQ(1u, views.size());
  // Update underline manually in the absence of a real Paint cycle.
  views[0]->UpdateBounds();

  const TabGroupUnderline* underline = views[0]->underline();
  EXPECT_EQ(underline->x(), TabGroupUnderline::GetStrokeInset());
  EXPECT_GT(underline->width(), 0);
  EXPECT_EQ(underline->bounds().right(),
            tab_container_->GetTabAtModelIndex(0)->bounds().right() -
                TabGroupUnderline::GetStrokeInset());
  EXPECT_EQ(underline->height(), TabGroupUnderline::kStrokeThickness);

  // Endpoints are different if the last grouped tab is active.
  AddTab(1, std::nullopt, TabActive::kActive);
  MoveTabIntoGroup(1, group);
  tab_container_->CompleteAnimationAndLayout();
  views[0]->UpdateBounds();

  EXPECT_EQ(underline->x(), TabGroupUnderline::GetStrokeInset());
  EXPECT_EQ(underline->bounds().right(),
            tab_container_->GetTabAtModelIndex(1)->bounds().right() +
                TabGroupUnderline::kStrokeThickness);
}

TEST_F(TabContainerTest, GroupUnderlineHiddenInFocusMode) {
  AddTab(0);
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group);
  tab_container_->CompleteAnimationAndLayout();

  std::vector<TabGroupViews*> views = ListGroupViews();
  EXPECT_EQ(1u, views.size());
  views[0]->UpdateBounds();

  const TabGroupUnderline* underline = views[0]->underline();
  EXPECT_TRUE(underline->GetVisible());

  // Focus the group and verify underline becomes hidden.
  tab_strip_controller_->SetFocusedGroupForTesting(group);
  views[0]->UpdateBounds();
  EXPECT_FALSE(underline->GetVisible());

  // Unfocus the group and verify underline becomes visible again.
  tab_strip_controller_->ExitFocusMode();
  views[0]->UpdateBounds();
  EXPECT_TRUE(underline->GetVisible());
}

TEST_F(TabContainerTest, MultipleGroupsUnderlineHiddenInFocusMode) {
  AddTab(0);
  AddTab(1);
  AddTab(2);

  tab_groups::TabGroupId group1 = tab_groups::TabGroupId::GenerateNew();
  tab_groups::TabGroupId group2 = tab_groups::TabGroupId::GenerateNew();
  tab_groups::TabGroupId group3 = tab_groups::TabGroupId::GenerateNew();

  AddTabToGroup(0, group1);
  AddTabToGroup(1, group2);
  AddTabToGroup(2, group3);

  tab_container_->CompleteAnimationAndLayout();

  TabGroupViews* group1_views = tab_container_->GetGroupViews(group1);
  TabGroupViews* group2_views = tab_container_->GetGroupViews(group2);
  TabGroupViews* group3_views = tab_container_->GetGroupViews(group3);

  EXPECT_TRUE(group1_views->underline()->GetVisible());
  EXPECT_TRUE(group2_views->underline()->GetVisible());
  EXPECT_TRUE(group3_views->underline()->GetVisible());

  // Focus group 2 and verify all group underlines are hidden.
  tab_strip_controller_->SetFocusedGroupForTesting(group2);
  tab_container_->CompleteAnimationAndLayout();
  EXPECT_FALSE(group1_views->underline()->GetVisible());
  EXPECT_FALSE(group2_views->underline()->GetVisible());
  EXPECT_FALSE(group3_views->underline()->GetVisible());

  // Unfocus and verify underlines become visible again.
  tab_strip_controller_->ExitFocusMode();
  tab_container_->CompleteAnimationAndLayout();
  EXPECT_TRUE(group1_views->underline()->GetVisible());
  EXPECT_TRUE(group2_views->underline()->GetVisible());
  EXPECT_TRUE(group3_views->underline()->GetVisible());
}

TEST_F(TabContainerTest, UnderlineBoundsTabVisibilityChange) {
  // Validates that group underlines are updated correctly in a single Layout
  // call when the visibility of tabs in the group change. See
  // crbug.com/40860257

  SetTabContainerWidth(200);
  // Add tabs to a single group until the last one is not visible.
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  do {
    AddTab(0, group);
    tab_container_->CompleteAnimationAndLayout();
  } while (tab_container_->GetTabAtModelIndex(tab_container_->GetTabCount() - 1)
               ->GetVisible());

  const TabGroupUnderline* underline = ListGroupViews()[0]->underline();
  const gfx::Rect initial_bounds = underline->bounds();

  // Shrink the TabContainer and verify that the underline bounds changed. Use
  // the abridged version of the method to ensure TabContainer::Layout is called
  // exactly once.
  SetTabContainerWidthSingleLayout(100);
  const gfx::Rect shrunk_bounds = underline->bounds();
  EXPECT_NE(shrunk_bounds, initial_bounds);

  // Re-expand the TabContainer and verify that the underline bounds changed.
  // Use the abridged version of the method to ensure TabContainer::Layout is
  // called exactly once.
  SetTabContainerWidthSingleLayout(300);
  EXPECT_NE(underline->bounds(), initial_bounds);
  EXPECT_NE(underline->bounds(), shrunk_bounds);
}

TEST_F(TabContainerTest, UnderlineBoundsCollapsedGroupHeaderVisibilityChange) {
  // Validates that group underlines are updated correctly in a single Layout
  // call when the visibility of the group header changes, even if the group is
  // collapsed. See crbug.com/40872448

  SetTabContainerWidth(200);
  // Create a tab group with one tab and collapse it.
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTab(0, std::nullopt, TabActive::kActive);
  AddTab(1, group);
  tab_strip_controller_->ToggleTabGroupCollapsedState(
      group, ToggleTabGroupCollapsedStateOrigin::kMouse);
  // Add tabs until the group header is not visible.
  do {
    AddTab(0);
    tab_container_->CompleteAnimationAndLayout();
  } while (ListGroupViews()[0]->header()->GetVisible());

  const TabGroupUnderline* underline = ListGroupViews()[0]->underline();
  const gfx::Rect initial_bounds = underline->bounds();

  // Expand the TabContainer and verify that the underline bounds changed.
  // Use the abridged version of the method to ensure TabContainer::Layout is
  // called exactly once.
  SetTabContainerWidthSingleLayout(300);
  EXPECT_NE(underline->bounds(), initial_bounds);
}

TEST_F(TabContainerTest, GroupHighlightBasics) {
  AddTab(0);

  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group);
  tab_container_->CompleteAnimationAndLayout();

  std::vector<TabGroupViews*> views = ListGroupViews();
  EXPECT_EQ(1u, views.size());

  // The highlight bounds match the group view bounds. Grab this manually
  // here, since there isn't a real paint cycle to trigger OnPaint().
  gfx::Rect bounds = views[0]->GetBounds();
  EXPECT_EQ(bounds.x(), 0);
  EXPECT_GT(bounds.width(), 0);
  EXPECT_EQ(bounds.right(),
            tab_container_->GetTabAtModelIndex(0)->bounds().right());
  EXPECT_EQ(bounds.height(),
            tab_container_->GetTabAtModelIndex(0)->bounds().height());
}

TEST_F(TabContainerTest, PreferredWidthDuringAnimation) {
  AddTab(0);
  AddTab(0);
  const int initial_pref_width = tab_container_->GetPreferredSize().width();

  // Trigger an animation.
  RemoveTab(0);
  ASSERT_TRUE(tab_container_->IsAnimating());

  // During animations, container preferred size should animate smoothly.
  EXPECT_EQ(initial_pref_width, tab_container_->GetPreferredSize().width());

  // Minimum size should match preferred width during animations.
  EXPECT_EQ(tab_container_->GetPreferredSize().width(),
            tab_container_->GetMinimumSize().width());

  // Complete the animation and the preferred width should match ideal bounds of
  // the trailingmost tab.
  tab_container_->CompleteAnimationAndLayout();
  ASSERT_NE(initial_pref_width, tab_container_->GetPreferredSize().width());
  EXPECT_EQ(tab_container_->GetPreferredSize().width(),
            tab_container_->GetIdealBounds(tab_container_->GetTabCount() - 1)
                .right());
}

TEST_F(TabContainerTest, PreferredWidthNotAffectedByTransferTabTo) {
  // Start with two tabs.
  AddTab(0);
  AddTab(1);
  const int initial_pref_width = tab_container_->GetPreferredSize().width();

  // Transfer one out, then pretend to animate it.
  std::unique_ptr<views::View> hold_my_tab = std::make_unique<views::View>();
  hold_my_tab->AddChildViewRaw(tab_container_->RemoveTabFromViewModel(1));
  tab_container_controller_->set_is_animating_outside_container(true);
  // Preferred width should be unchanged, even though `owned_tab` is no longer
  // part of `tab_container_`.
  EXPECT_EQ(initial_pref_width, tab_container_->GetPreferredSize().width());
  // Minimum size should match preferred width during animations.
  EXPECT_EQ(tab_container_->GetPreferredSize().width(),
            tab_container_->GetMinimumSize().width());

  // Complete the animation and stop pretending.
  tab_container_->CompleteAnimationAndLayout();
  tab_container_controller_->set_is_animating_outside_container(false);
  // Preferred width should now be changed.
  EXPECT_NE(initial_pref_width, tab_container_->GetPreferredSize().width());
}

TEST_F(TabContainerTest, PreferredWidthAddTabToViewModel) {
  // Start with one tab, and one more that is not in the container.
  AddTab(0);
  auto owned_tab =
      std::make_unique<Tab>(tabs::TabHandle(1), tab_slot_controller_.get());
  const int initial_pref_width = tab_container_->GetPreferredSize().width();

  // Add `owned_tab` to `tab_container_`'s viewmodel without giving it the
  // actual view, and pretend to animate it.
  tab_container_->AddTabToViewModel(owned_tab.get(), 1, TabPinned::kUnpinned);
  tab_container_controller_->set_is_animating_outside_container(true);
  // Preferred width should be unchanged.
  EXPECT_EQ(initial_pref_width, tab_container_->GetPreferredSize().width());
  // Minimum size should match preferred width during animations.
  EXPECT_EQ(tab_container_->GetPreferredSize().width(),
            tab_container_->GetMinimumSize().width());

  // Complete animation and stop pretending.
  tab_container_->CompleteAnimationAndLayout();
  tab_container_controller_->set_is_animating_outside_container(false);
  // Preferred width should be changed, even though we still haven't handed the
  // actual view over.
  EXPECT_NE(initial_pref_width, tab_container_->GetPreferredSize().width());

  // Hand ownership of `owned_tab` to `tab_container_` so it outlives
  // `tab_container_`'s layout helper during `TearDown()`.
  tab_container_->AddChildView(std::move(owned_tab));
}

TEST_F(TabContainerTest, TabDestroyedWhileOutOfContainerDoesNotActuallyReturn) {
  // Add a tab, but take the view to simulate an outside-container animation.
  std::unique_ptr<views::View> tab_parent = std::make_unique<views::View>();
  Tab* tab_ptr =
      tab_parent->AddChildView(tab_container_->RemoveChildViewT(AddTab(0)));

  // Simulate destroying the tabstrip during this animation:
  // 1. Close the tab.
  RemoveTab(0);
  // 2. Remove it from the view hierarchy (this would happen as part of the
  // tab's destructor).
  std::unique_ptr<Tab> tab = tab_parent->RemoveChildViewT(tab_ptr);
  // 3. BoundsAnimator completes the animation, which returns the TabSlotView.
  tab_container_->ReturnTabSlotView(tab_ptr);

  // Validate that `tab_container_` did not actually take the tab view back.
  EXPECT_EQ(tab->parent(), nullptr);
}

TEST_F(TabContainerTest, GetLeadingTrailingElementsForZOrdering) {
  // An empty TabContainer has no leading/trailing views.
  EXPECT_EQ(tab_container_->GetLeadingElementForZOrdering(), std::nullopt);
  EXPECT_EQ(tab_container_->GetTrailingElementForZOrdering(), std::nullopt);

  // Leading/trailing views could be tabs.
  Tab* const first_tab = AddTab(0);
  Tab* const last_tab = AddTab(1);
  EXPECT_EQ(tab_container_->GetLeadingElementForZOrdering()->view(), first_tab);
  EXPECT_EQ(tab_container_->GetTrailingElementForZOrdering()->view(), last_tab);

  // Leading view could be a group header.
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group);
  AddTabToGroup(1, group);
  TabGroupHeader* const group_header =
      tab_container_->GetGroupViews(group)->header();
  EXPECT_EQ(tab_container_->GetLeadingElementForZOrdering()->view(),
            group_header);
}

TEST_F(TabContainerTest, TabGroupHeaderAccessibleProperties) {
  auto group = tab_groups::TabGroupId::GenerateNew();
  AddTab(0, std::nullopt, TabActive::kActive);
  AddTab(1, group);

  TabGroupHeader* const group_header =
      tab_container_->GetGroupViews(group)->header();
  ui::AXNodeData data;

  group_header->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kTabList);
}

// Regression test for crbug.com/430509117.
TEST_F(TabContainerTest, GroupHeader) {
  auto group = tab_groups::TabGroupId::GenerateNew();
  AddTab(0, std::nullopt);
  AddTab(1, group, TabActive::kActive);

  tab_container_->CompleteAnimationAndLayout();
  TabGroupHeader* const group_header =
      tab_container_->GetGroupViews(group)->header();
  EXPECT_TRUE(group_header->GetVisible());

  // Simulate entering tablet mode (ChromeOS).
  SetTabContainerWidthSingleLayout(0);
  tab_container_->CompleteAnimationAndLayout();
  EXPECT_FALSE(group_header->GetVisible());

  RemoveTab(0);
  tab_container_->CompleteAnimationAndLayout();
  EXPECT_FALSE(group_header->GetVisible());

  // Simulate exiting tablet mode (ChromeOS).
  SetTabContainerWidthSingleLayout(1000);
  tab_container_->CompleteAnimationAndLayout();
  ASSERT_TRUE(group_header->GetVisible());
}

// Test for crbug.com/378223017.
TEST_F(TabContainerTest,
       CollapseGroupWhileExpandingProducesCorrectOverrideWidth) {
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();

  AddTab(0, std::nullopt, TabActive::kActive);
  AddTab(1, group);
  AddTab(2, group);
  tab_container_->CompleteAnimationAndLayout();
  ASSERT_EQ(tab_strip_controller_->IsGroupCollapsed(group), false);

  // Collapse the group.
  ToggleTabGroup(group);
  tab_container_->CompleteAnimationAndLayout();

  const int correct_collapsed_pref_width =
      tab_container_->GetPreferredSize().width();

  // Expanding the group without CompleteAnimationAndLayout()
  // During animations, should get correct preferred width.
  ToggleTabGroup(group);
  tab_container_->AnimateToIdealBounds();

  // Immediately collapse again while expansion is in progress.
  ToggleTabGroup(group);
  tab_container_->CompleteAnimationAndLayout();

  EXPECT_EQ(tab_container_->GetPreferredSize().width(),
            correct_collapsed_pref_width);
}

TEST_F(TabContainerTest, ZOrder_MixedScenario) {
  Tab* pinned_tab =
      AddTab(0, std::nullopt, TabActive::kActive, TabPinned::kPinned);
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  Tab* grouped_tab = AddTab(1, group);
  Tab* regular_tab = AddTab(2);
  tab_slot_controller_->SetActiveTab(pinned_tab);
  tab_container_->CompleteAnimationAndLayout();

  // Hover over the grouped tab.
  grouped_tab->ShowHover(TabStyle::ShowHoverStyle::kSubtle);
  grouped_tab->tab_style_views()
      ->GetHoverControllerForTesting()
      ->animation_for_testing()
      ->End();
  tab_container_->CompleteAnimationAndLayout();

  TabGroupHeader* group_header = tab_container_->GetGroupViews(group)->header();
  TabGroupUnderline* group_underline =
      tab_container_->GetGroupViews(group)->underline();

  tab_container_->UpdateZOrderCacheForTesting();
  const auto& z_order_cache = tab_container_->GetZOrderCacheForTesting();
  auto it_pinned =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == pinned_tab; });
  auto it_grouped =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == grouped_tab; });
  auto it_regular =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == regular_tab; });
  auto it_header =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == group_header; });
  auto it_underline =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == group_underline; });

  // The pinned tab is active, so it should be last.
  EXPECT_EQ(it_pinned, std::prev(z_order_cache.end()));

  // The group header and underline should be after the grouped tab and the
  // regular tab.
  EXPECT_LT(it_grouped, it_header);
  EXPECT_LT(it_regular, it_header);
  EXPECT_LT(it_grouped, it_underline);
  EXPECT_LT(it_regular, it_underline);

  // The grouped tab is hovered, so it should be after the regular tab.
  EXPECT_LT(it_regular, it_grouped);
}

TEST_F(TabContainerTest, ZOrder_TabGroup) {
  Tab* regular_tab = AddTab(0);
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  Tab* grouped_tab = AddTab(1, group);
  tab_container_->CompleteAnimationAndLayout();

  TabGroupHeader* group_header = tab_container_->GetGroupViews(group)->header();
  TabGroupUnderline* group_underline =
      tab_container_->GetGroupViews(group)->underline();

  tab_container_->UpdateZOrderCacheForTesting();
  const auto& z_order_cache = tab_container_->GetZOrderCacheForTesting();
  auto it_regular =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == regular_tab; });
  auto it_grouped =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == grouped_tab; });
  auto it_header =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == group_header; });
  auto it_underline =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == group_underline; });

  EXPECT_LT(it_regular, it_header);
  EXPECT_LT(it_grouped, it_header);
  EXPECT_LT(it_regular, it_underline);
  EXPECT_LT(it_grouped, it_underline);
}

TEST_F(TabContainerTest, ZOrder_PinnedTab) {
  Tab* pinned_tab =
      AddTab(0, std::nullopt, TabActive::kInactive, TabPinned::kPinned);
  Tab* regular_tab = AddTab(1);
  tab_container_->CompleteAnimationAndLayout();

  tab_container_->UpdateZOrderCacheForTesting();
  const auto& z_order_cache = tab_container_->GetZOrderCacheForTesting();
  auto it_pinned =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == pinned_tab; });
  auto it_regular =
      std::find_if(z_order_cache.begin(), z_order_cache.end(),
                   [&](const auto& e) { return e.view() == regular_tab; });

  EXPECT_LT(it_pinned, it_regular);

  // Make the pinned tab active.
  tab_slot_controller_->SetActiveTab(pinned_tab);
  tab_container_->SetActiveTab(std::nullopt, 0);
  tab_container_->CompleteAnimationAndLayout();

  tab_container_->UpdateZOrderCacheForTesting();
  const auto& z_order_cache2 = tab_container_->GetZOrderCacheForTesting();
  auto it_pinned2 =
      std::find_if(z_order_cache2.begin(), z_order_cache2.end(),
                   [&](const auto& e) { return e.view() == pinned_tab; });
  auto it_regular2 =
      std::find_if(z_order_cache2.begin(), z_order_cache2.end(),
                   [&](const auto& e) { return e.view() == regular_tab; });

  EXPECT_LT(it_regular2, it_pinned2);
}

TEST_F(TabContainerTest, ZOrder_HoveredTabIsAfterNormalTab) {
  Tab* tab1 = AddTab(0);
  Tab* tab2 = AddTab(1);
  tab_container_->CompleteAnimationAndLayout();

  // Hover over the first tab.
  tab1->ShowHover(TabStyle::ShowHoverStyle::kSubtle);
  tab1->tab_style_views()
      ->GetHoverControllerForTesting()
      ->animation_for_testing()
      ->End();
  tab_container_->CompleteAnimationAndLayout();

  tab_container_->UpdateZOrderCacheForTesting();
  const auto& z_order_cache = tab_container_->GetZOrderCacheForTesting();
  auto it1 = std::find_if(z_order_cache.begin(), z_order_cache.end(),
                          [&](const auto& e) { return e.view() == tab1; });
  auto it2 = std::find_if(z_order_cache.begin(), z_order_cache.end(),
                          [&](const auto& e) { return e.view() == tab2; });

  EXPECT_LT(it2, it1);
}

TEST_F(TabContainerTest, ZOrder_ActiveTabIsLast) {
  AddTab(0);
  AddTab(1, std::nullopt, TabActive::kActive);
  AddTab(2);
  tab_container_->CompleteAnimationAndLayout();

  tab_container_->UpdateZOrderCacheForTesting();
  const auto& z_order_cache = tab_container_->GetZOrderCacheForTesting();
  EXPECT_EQ(z_order_cache.back().view(), tab_container_->GetTabAtModelIndex(1));
}

TEST_F(TabContainerTest, ZOrderCacheUpdatesAfterCRUDOperations) {
  tab_container_->CompleteAnimationAndLayout();
  tab_container_->UpdateZOrderCacheForTesting();
  EXPECT_EQ(tab_container_->GetZOrderCacheForTesting().size(), 0u);

  AddTab(0);
  tab_container_->CompleteAnimationAndLayout();
  tab_container_->UpdateZOrderCacheForTesting();
  EXPECT_EQ(tab_container_->GetZOrderCacheForTesting().size(), 1u);

  AddTab(1);
  tab_container_->CompleteAnimationAndLayout();
  tab_container_->UpdateZOrderCacheForTesting();
  EXPECT_EQ(tab_container_->GetZOrderCacheForTesting().size(), 2u);

  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group);
  tab_container_->CompleteAnimationAndLayout();
  tab_container_->UpdateZOrderCacheForTesting();
  EXPECT_EQ(tab_container_->GetZOrderCacheForTesting().size(), 4u);

  RemoveTab(1);
  tab_container_->CompleteAnimationAndLayout();
  tab_container_->UpdateZOrderCacheForTesting();
  EXPECT_EQ(tab_container_->GetZOrderCacheForTesting().size(), 3u);

  AddTab(1);
  tab_container_->CompleteAnimationAndLayout();
  tab_container_->UpdateZOrderCacheForTesting();
  EXPECT_EQ(tab_container_->GetZOrderCacheForTesting().size(), 4u);

  RemoveTabFromGroup(0);
  tab_container_->CompleteAnimationAndLayout();
  tab_container_->UpdateZOrderCacheForTesting();
  EXPECT_EQ(tab_container_->GetZOrderCacheForTesting().size(), 2u);

  MoveTab(0, 1);
  tab_container_->CompleteAnimationAndLayout();
  tab_container_->UpdateZOrderCacheForTesting();
  EXPECT_EQ(tab_container_->GetZOrderCacheForTesting().size(), 2u);
}

TEST_F(TabContainerTest, TabAccessibleNameUpdatesOnGroupTitleChange) {
  Tab* tab_0 = AddTab(0, std::nullopt, TabActive::kInactive);
  AddTab(1, std::nullopt, TabActive::kActive);
  tab_container_->CompleteAnimationAndLayout();

  // Create a tab group and add a tab to it.
  tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  AddTabToGroup(0, group);
  tab_container_->CompleteAnimationAndLayout();

  // Inject a temporary accessibility name. The visual update of the tab group
  // should trigger an a11y recalculation, clearing this stale value.
  tab_0->GetViewAccessibility().SetName(u"Tab Name");

  // Get AX Name Before Title Change.
  ui::AXNodeData initial_ax_data;
  tab_0->GetViewAccessibility().GetAccessibleNodeData(&initial_ax_data);
  std::u16string initial_accessible_name =
      initial_ax_data.GetString16Attribute(ax::mojom::StringAttribute::kName);

  // Update tab group title.
  tab_groups::TabGroupVisualData old_visuals(
      u"Untitled Tab Group", tab_groups::TabGroupColorId::kRed, false);

  std::u16string new_group_title = u"Work";
  tab_groups::TabGroupVisualData new_visuals(
      new_group_title, tab_groups::TabGroupColorId::kBlue, false);

  // Force OnGroupVisualsChanged notification.
  tab_container_->OnGroupVisualsChanged(group, &old_visuals, &new_visuals);

  // Validate tab name after change.
  ui::AXNodeData updated_ax_data;
  tab_0->GetViewAccessibility().GetAccessibleNodeData(&updated_ax_data);
  std::u16string updated_accessible_name =
      updated_ax_data.GetString16Attribute(ax::mojom::StringAttribute::kName);

  EXPECT_NE(initial_accessible_name, updated_accessible_name);
}

class TabContainerDeclutterHoverTest : public TabContainerTest {
 public:
  TabContainerDeclutterHoverTest() {
    declutter_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kTabStripDeclutter,
                              features::kTabStripDeclutterFollowUp},
        /*disabled_features=*/{});
  }

 protected:
  std::unique_ptr<FakeTabSlotController> CreateTabSlotController() override {
    return std::make_unique<HoverForwardingTabSlotController>(
        tab_strip_controller_.get());
  }

 private:
  ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper_{false};
  base::test::ScopedFeatureList declutter_feature_list_;
};

// Regression test for crbug.com/596355492: when rich animations are disabled,
// closing a tab in closing mode finishes synchronously without invoking
// OnBoundsAnimatorDone(). Hover must still refresh after layout so
// TabStripDeclutter reveals the close button on the next tab under the cursor.
TEST_F(TabContainerDeclutterHoverTest,
       ClosingTabWithoutRichAnimationsRefreshesDeclutteredHoverState) {
  animation_mode_reset_.reset();
  animation_mode_reset_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  const gfx::Point widget_origin = widget_->GetWindowBoundsInScreen().origin();
  ScopedCursorScreenPoint cursor(
      gfx::Point(widget_origin.x() - 10, widget_origin.y() - 10));
  // Real TabDragContextImpl does not target mouse events when idle; prevent the
  // sibling FakeTabDragContext from intercepting hit-tests above
  // tab_container_.
  drag_context_->SetCanProcessEventsWithinSubtree(false);
  widget_->Show();

  Tab* tab0 = AddTab(0);
  Tab* tab1 = AddTab(1);
  AddTab(2);
  AddTab(3, std::nullopt, TabActive::kActive);

  // Size 4 tabs within TabStripDeclutter's inactive close-hide width while
  // keeping them wide enough to show the close button on hover.
  const int insets_width = tab0->tab_style_views()->GetContentsInsets().width();
  const int target_tab_width = insets_width + gfx::kFaviconSize + 75;
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  SetTabContainerWidth(4 * target_tab_width - 3 * tab_overlap);
  tab_container_->CompleteAnimationAndLayout();

  ASSERT_FALSE(tab0->close_button()->GetVisible());
  ASSERT_FALSE(tab1->close_button()->GetVisible());

  cursor.set_point(tab0->GetBoundsInScreen().CenterPoint());
  widget_->SynthesizeMouseMoveEvent();
  ASSERT_TRUE(tab0->IsHovering());
  ASSERT_TRUE(tab0->close_button()->GetVisible());

  cursor.set_point(tab0->close_button()->GetBoundsInScreen().CenterPoint());
  widget_->SynthesizeMouseMoveEvent();

  tab_container_->EnterTabClosingMode(std::nullopt, CloseTabSource::kFromMouse);
  RemoveTab(0);
  EXPECT_FALSE(tab_container_->IsAnimating());
  EXPECT_TRUE(tab_container_->needs_layout());

  views::test::RunScheduledLayout(tab_container_.get());
  EXPECT_TRUE(tab1->IsHovering());
  EXPECT_TRUE(tab1->close_button()->GetVisible());
}
