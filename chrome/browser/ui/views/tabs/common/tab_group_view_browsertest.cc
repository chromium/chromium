// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"

#include <algorithm>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/run_until.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/animations/focus_mode_animations.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/tabs/common/horizontal_tab_style_views.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_highlight_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_line_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_unfocus_button.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/horizontal/horizontal_tab_closing_helper.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "chrome/browser/ui/views/test/tab_strip_browser_test_mixin.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/skia/include/core/SkPath.h"
#include "ui/base/hit_test.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event_constants.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/animation/animation_container.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/focus/focus_search.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_utils.h"
#include "ui/views/window/non_client_view.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace {

// A collapsed group's header doesn't paint its trailing separator next to a
// hovered tab, and fades it in with the tab's hover animation. Tab views take
// their hover state from the real mouse cursor, which can be anywhere on
// screen, e.g. over the tab strip on Windows bots, so tests reset the hover
// state of the tab following the group before checking the separator.
void ResetTabHoverState(views::View* view) {
  auto* const tab_view = views::AsViewClass<TabView>(view);
  ASSERT_NE(tab_view, nullptr);
  tab_view->HideHover(TabStyle::HideHoverStyle::kImmediate);
}

}  // namespace

class TabGroupViewTestBase
    : public TabStripBrowserTestMixin<InProcessBrowserTest> {
 public:
  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled =
        TabStripBrowserTestMixin<InProcessBrowserTest>::GetEnabledFeatures();
    enabled.push_back({features::kTabGroupsFocusing, {}});
    enabled.push_back({features::kNonGroupFocus, {}});
    return enabled;
  }

  RootTabCollectionNode* root_node() {
    auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
    return base_region_view ? base_region_view->root_node_for_testing()
                            : nullptr;
  }

  TabStripCollectionController* collection_controller() {
    auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
    return base_region_view
               ? base_region_view->GetTabStripCollectionController()
               : nullptr;
  }

  void ActivateTab(const tabs::TabInterface* tab) {
    int index = browser()->GetTabStripModel()->GetIndexOfTab(tab);
    CHECK(index != TabStripModel::kNoTab);
    browser()->GetTabStripModel()->ActivateTabAt(
        index, TabStripUserGestureDetails(
                   TabStripUserGestureDetails::GestureType::kOther));
    RunScheduledLayouts();
  }

  tab_groups::TabGroupId CreateActiveTabGroup() {
    AppendTab();
    AppendTab();

    browser()->GetTabStripModel()->ActivateTabAt(
        1, TabStripUserGestureDetails(
               TabStripUserGestureDetails::GestureType::kOther));

    tab_groups::TabGroupId group_id =
        browser()->GetTabStripModel()->AddToNewGroup({1});
    RunScheduledLayouts();
    return group_id;
  }

  tab_groups::TabGroupId CreateInactiveTabGroup() {
    AppendTab();
    AppendTab();

    tab_groups::TabGroupId group_id =
        browser()->GetTabStripModel()->AddToNewGroup({1});

    browser()->GetTabStripModel()->ActivateTabAt(
        2, TabStripUserGestureDetails(
               TabStripUserGestureDetails::GestureType::kOther));
    RunScheduledLayouts();
    return group_id;
  }

  void UngroupTabGroup(tab_groups::TabGroupId group_id) {
    const gfx::Range tab_range = browser()
                                     ->GetTabStripModel()
                                     ->group_model()
                                     ->GetTabGroup(group_id)
                                     ->ListTabs();

    std::vector<int> tab_indices;
    tab_indices.reserve(tab_range.length());
    for (auto i = tab_range.start(); i < tab_range.end(); ++i) {
      tab_indices.push_back(i);
    }

    browser()->GetTabStripModel()->RemoveFromGroup(tab_indices);
    RunScheduledLayouts();
  }

  void ClickTabGroupHeaderToToggleCollapse() {
    views::View* const tab_group_header =
        BrowserElementsViews::From(browser())->GetView(
            kTabGroupHeaderElementId);
    ui::MouseEvent mouse_release_event(
        ui::EventType::kMouseReleased, gfx::Point(), gfx::Point(),
        ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
        ui::EF_LEFT_MOUSE_BUTTON);
    tab_group_header->OnMouseReleased(mouse_release_event);
  }

  void ClickTabGroupHeaderToOpenEditorBubble() {
    views::View* const tab_group_header =
        BrowserElementsViews::From(browser())->GetView(
            kTabGroupHeaderElementId);
    ui::MouseEvent mouse_release_event(
        ui::EventType::kMouseReleased, gfx::Point(), gfx::Point(),
        ui::EventTimeForNow(), ui::EF_RIGHT_MOUSE_BUTTON,
        ui::EF_RIGHT_MOUSE_BUTTON);
    tab_group_header->OnMouseReleased(mouse_release_event);
  }

  const tabs::TabInterface* GetTabInterfaceForNode(
      const TabCollectionNode* node) {
    return node->GetTabInterface();
  }

  TabGroupView* GetTabGroupView(tab_groups::TabGroupId group_id) {
    TabCollectionNode* group_node =
        root_node()->GetNodeForHandle(browser()
                                          ->GetTabStripModel()
                                          ->group_model()
                                          ->GetTabGroup(group_id)
                                          ->GetCollectionHandle());
    return group_node ? views::AsViewClass<TabGroupView>(group_node->view())
                      : nullptr;
  }

  // Enables rich animations and drives `kFocusMode` from a container whose
  // clock only advances through `AdvanceFocusMotion()`.
  void EnableFocusAnimations() {
    disable_rich_animations_.reset();
    enable_rich_animations_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
    normal_duration_mode_ =
        std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
            gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
    animation_container_ = base::MakeRefCounted<gfx::AnimationContainer>();
    BrowserAnimationController::From(browser())
        ->SetAnimationContainerForTesting(FocusModeAnimations::kFocusMode,
                                          animation_container_.get());
    animation_container_test_api_ =
        std::make_unique<gfx::AnimationContainerTestApi>(
            animation_container_.get());
  }

  // Disables rich animations so that setup happens synchronously.
  void DisableFocusAnimations() {
    disable_rich_animations_ =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  }

  bool IsAnyTabLayoutAnimating() {
    views::View* const unpinned_view = unpinned_collection_node()->view();
    if (static_cast<TabCollectionAnimatingLayoutManager*>(
            unpinned_view->GetLayoutManager())
            ->is_animating()) {
      return true;
    }
    for (views::View* child : unpinned_view->children()) {
      if (auto* group_view = views::AsViewClass<TabGroupView>(child);
          group_view && static_cast<TabCollectionAnimatingLayoutManager*>(
                            group_view->GetLayoutManager())
                            ->is_animating()) {
        return true;
      }
    }
    return false;
  }

  void AdvanceFocusMotion(base::TimeDelta delta) {
    animation_container_test_api_->IncrementTime(delta);
    RunScheduledLayouts();
  }

  // Runs the focus motion to its end, then drains any tab layout animation
  // that is still in flight.
  void FinishFocusMotion() {
    const BrowserAnimationController* const controller =
        BrowserAnimationController::From(browser());
    if (controller->IsAnimating(FocusModeAnimations::kFocusMode)) {
      AdvanceFocusMotion(
          controller->GetMotionDuration(FocusModeAnimations::kFocusMode));
    }
    EXPECT_FALSE(controller->IsAnimating(FocusModeAnimations::kFocusMode));
    EXPECT_TRUE(base::test::RunUntil([&]() {
      RunScheduledLayouts();
      return !IsAnyTabLayoutAnimating();
    }));
    RunScheduledLayouts();
  }

 private:
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      disable_rich_animations_;
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      enable_rich_animations_;
  std::unique_ptr<gfx::ScopedAnimationDurationScaleMode> normal_duration_mode_;
  scoped_refptr<gfx::AnimationContainer> animation_container_;
  std::unique_ptr<gfx::AnimationContainerTestApi> animation_container_test_api_;
};

class TabGroupViewTest
    : public TabGroupViewTestBase,
      public testing::WithParamInterface<TabStripOrientation> {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return GetParam();
  }
  TabStripOrientation orientation() const { return GetParam(); }
  bool is_horizontal() const {
    return orientation() == TabStripOrientation::kHorizontal;
  }
};

IN_PROC_BROWSER_TEST_P(TabGroupViewTest,
                       ClickingTabGroupHeaderTogglesCollapse) {
  CreateInactiveTabGroup();

  // The grouped tab is the first child of the group collection, which is the
  // second child of the unpinned collection which is the second child of the
  // root node.
  TabCollectionNode* tab_node =
      unpinned_collection_node()
          ->GetChildNodeOfType(TabCollectionNode::Type::GROUP)
          ->children()[0]
          .get();
  TabView* tab = views::AsViewClass<TabView>(tab_node->view());
  // Verify the tab in the group is visible.
  EXPECT_TRUE(tab->GetVisible());

  // Collapse the tab group and verify the bounds of the group and the
  // visibility of the tab in the group.
  ClickTabGroupHeaderToToggleCollapse();
  EXPECT_TRUE(base::test::RunUntil([&]() { return !tab->GetVisible(); }));

  // Uncollapse the tab group and verify the tab in the group is visible.
  ClickTabGroupHeaderToToggleCollapse();
  EXPECT_TRUE(base::test::RunUntil([&]() { return tab->GetVisible(); }));
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest,
                       CollapsingGroupWithActiveTabActivatesNextTab) {
  CreateActiveTabGroup();

  TabCollectionNode* tab_node =
      unpinned_collection_node()
          ->GetChildNodeOfType(TabCollectionNode::Type::GROUP)
          ->children()[0]
          .get();
  TabView* tab = views::AsViewClass<TabView>(tab_node->view());
  const tabs::TabInterface* tab_interface = GetTabInterfaceForNode(tab_node);
  // Verify the tab in the group is visible and active.
  EXPECT_TRUE(tab->GetVisible());
  EXPECT_TRUE(tab_interface->IsActivated());

  // Collapse the tab group and verify the tab in the group is not visible.
  ClickTabGroupHeaderToToggleCollapse();
  EXPECT_TRUE(base::test::RunUntil([&]() { return !tab->GetVisible(); }));
  EXPECT_FALSE(tab_interface->IsActivated());

  // The tab after the group will be the third child of the unpinned collection.
  TabCollectionNode* next_tab_node =
      unpinned_collection_node()->children()[2].get();
  EXPECT_TRUE(GetTabInterfaceForNode(next_tab_node)->IsActivated());
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest,
                       CollapsingGroupWithOnlyTabInStripAddsNewTab) {
  browser()->GetTabStripModel()->AddToNewGroup({0});

  // The unpinned collection should only have one child, the tab group.
  EXPECT_EQ(unpinned_collection_node()->children().size(), 1u);

  // Collapse the tab group and verify there are now two children and the
  // ungrouped tab is active.
  ClickTabGroupHeaderToToggleCollapse();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return unpinned_collection_node()->children().size() == 2u; }));
  // The tab after the group will be the second child of the unpinned
  // collection.
  TabCollectionNode* next_tab_node =
      unpinned_collection_node()->children()[1].get();
  EXPECT_TRUE(GetTabInterfaceForNode(next_tab_node)->IsActivated());
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, UngroupingTabsFromCollapsedGroup) {
  tab_groups::TabGroupId group_id = CreateActiveTabGroup();

  TabCollectionNode* tab_node =
      unpinned_collection_node()
          ->GetChildNodeOfType(TabCollectionNode::Type::GROUP)
          ->children()[0]
          .get();
  TabView* tab = static_cast<TabView*>(tab_node->view());

  // Collapse the tab group and verify the tab is not visible.
  ClickTabGroupHeaderToToggleCollapse();
  EXPECT_TRUE(base::test::RunUntil([&]() { return !tab->GetVisible(); }));

  // Ungroup the tab group and verify that the tab is now visible.
  UngroupTabGroup(group_id);
  EXPECT_TRUE(base::test::RunUntil([&]() { return tab->GetVisible(); }));
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, ActiveTabFromCollapsedGroup) {
  CreateActiveTabGroup();

  TabCollectionNode* tab_node =
      unpinned_collection_node()
          ->GetChildNodeOfType(TabCollectionNode::Type::GROUP)
          ->children()[0]
          .get();
  TabView* tab = static_cast<TabView*>(tab_node->view());

  // Collapse the tab group and verify the tab is not visible.
  ClickTabGroupHeaderToToggleCollapse();
  EXPECT_TRUE(base::test::RunUntil([&]() { return !tab->GetVisible(); }));

  // Activate the tab within the group and verify that the tab is now visible.
  ActivateTab(GetTabInterfaceForNode(tab->collection_node()));
  EXPECT_TRUE(base::test::RunUntil([&]() { return tab->GetVisible(); }));
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, OpenEditorBubble) {
  CreateInactiveTabGroup();

  // The editor dialog should not be visible.
  auto* editor_dialog =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTabGroupEditorBubbleId);
  EXPECT_FALSE(editor_dialog);

  // The editor dialog should be visible after activating it via the tab group
  // header.
  ClickTabGroupHeaderToOpenEditorBubble();
  editor_dialog =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTabGroupEditorBubbleId);
  EXPECT_TRUE(editor_dialog);
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, MousePressFalseWhileEditorBubbleOpen) {
  CreateInactiveTabGroup();

  views::View* const tab_group_header =
      BrowserElementsViews::From(browser())->GetView(kTabGroupHeaderElementId);
  ui::MouseEvent mouse_press_event(ui::EventType::kMousePressed, gfx::Point(),
                                   gfx::Point(), ui::EventTimeForNow(),
                                   ui::EF_LEFT_MOUSE_BUTTON,
                                   ui::EF_LEFT_MOUSE_BUTTON);

  // Verify press events return true when the editor dialog does not exist.
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTabGroupEditorBubbleId));
  EXPECT_TRUE(tab_group_header->OnMousePressed(mouse_press_event));

  // The editor dialog should be visible after activating it via the tab group
  // header.
  ClickTabGroupHeaderToOpenEditorBubble();
  EXPECT_TRUE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTabGroupEditorBubbleId));

  // Verify mouse press events return false while the editor dialog is visible.
  EXPECT_FALSE(tab_group_header->OnMousePressed(mouse_press_event));
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, ShiftGroupPrevious_PastSingleTab) {
  TabStripModel* model = browser()->GetTabStripModel();

  AppendTab();
  AppendTab();
  ASSERT_EQ(3, model->count());

  // Create a group with the second and third tabs (indices 1 and 2).
  tab_groups::TabGroupId group = model->AddToNewGroup({1, 2});

  // Verify initial state: [Ungrouped Tab 0], [Grouped Tab 1, Grouped Tab 2]
  EXPECT_FALSE(model->GetTabGroupForTab(0).has_value());
  EXPECT_EQ(group, model->GetTabGroupForTab(1));
  EXPECT_EQ(group, model->GetTabGroupForTab(2));

  // Shift the group previous past the first un-grouped tab.
  tab_strip_collection_controller()->ShiftGroupPrevious(group);

  // Verify the group is now at the beginning.
  EXPECT_EQ(group, model->GetTabGroupForTab(0));
  EXPECT_EQ(group, model->GetTabGroupForTab(1));
  EXPECT_FALSE(model->GetTabGroupForTab(2).has_value());
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, ShiftGroupNext_PastTabGroup) {
  TabStripModel* model = browser()->GetTabStripModel();

  AppendTab();
  AppendTab();
  AppendTab();
  ASSERT_EQ(4, model->count());

  // Create Group A (indices 0 and 1) and Group B (indices 2 and 3).
  tab_groups::TabGroupId group_a = model->AddToNewGroup({0, 1});
  tab_groups::TabGroupId group_b = model->AddToNewGroup({2, 3});

  // Verify initial state: [Group A (0, 1)], [Group B (2, 3)]
  EXPECT_EQ(group_a, model->GetTabGroupForTab(0));
  EXPECT_EQ(group_a, model->GetTabGroupForTab(1));
  EXPECT_EQ(group_b, model->GetTabGroupForTab(2));
  EXPECT_EQ(group_b, model->GetTabGroupForTab(3));

  // Shift Group A next, skipping group_b.
  tab_strip_collection_controller()->ShiftGroupNext(group_a);

  // Verify the groups swapped positions: [Group B (0, 1)], [Group A (2, 3)]
  EXPECT_EQ(group_b, model->GetTabGroupForTab(0));
  EXPECT_EQ(group_b, model->GetTabGroupForTab(1));
  EXPECT_EQ(group_a, model->GetTabGroupForTab(2));
  EXPECT_EQ(group_a, model->GetTabGroupForTab(3));
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, ShiftGroupPrevious_AlreadyAtFirst) {
  TabStripModel* model = browser()->GetTabStripModel();

  AppendTab();
  AppendTab();
  ASSERT_EQ(3, model->count());

  // Create a group with the first and second tabs (indices 0 and 1).
  tab_groups::TabGroupId group = model->AddToNewGroup({0, 1});

  // Verify initial state: [Grouped Tab 0, Grouped Tab 1], [Ungrouped Tab 2]
  EXPECT_EQ(group, model->GetTabGroupForTab(0));
  EXPECT_EQ(group, model->GetTabGroupForTab(1));
  EXPECT_FALSE(model->GetTabGroupForTab(2).has_value());

  // Attempt to shift the group previous when it is already at the first index.
  tab_strip_collection_controller()->ShiftGroupPrevious(group);

  // Verify the group has not moved ([Grouped Tab 0, Grouped Tab 1], [Ungrouped
  // Tab 2]).
  EXPECT_EQ(group, model->GetTabGroupForTab(0));
  EXPECT_EQ(group, model->GetTabGroupForTab(1));
  EXPECT_FALSE(model->GetTabGroupForTab(2).has_value());
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, ShiftGroupNext_AlreadyAtLast) {
  TabStripModel* model = browser()->GetTabStripModel();

  AppendTab();
  AppendTab();
  ASSERT_EQ(3, model->count());

  // Create a group with the second and third tabs (indices 1 and 2).
  tab_groups::TabGroupId group = model->AddToNewGroup({1, 2});

  // Verify initial state: [Ungrouped Tab 0], [Grouped Tab 1, Grouped Tab 2]
  EXPECT_FALSE(model->GetTabGroupForTab(0).has_value());
  EXPECT_EQ(group, model->GetTabGroupForTab(1));
  EXPECT_EQ(group, model->GetTabGroupForTab(2));

  // Attempt to shift the group next when it is already at the last index.
  tab_strip_collection_controller()->ShiftGroupNext(group);

  // Verify the group has not moved ([Ungrouped Tab 0], [Grouped Tab 1, Grouped
  // Tab 2]).
  EXPECT_FALSE(model->GetTabGroupForTab(0).has_value());
  EXPECT_EQ(group, model->GetTabGroupForTab(1));
  EXPECT_EQ(group, model->GetTabGroupForTab(2));
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, FocusTraversalBetweenHeaderAndTabs) {
  TabStripModel* model = browser()->GetTabStripModel();
  AppendTab();
  AppendTab();
  tab_groups::TabGroupId group_id = model->AddToNewGroup({0, 1});

  auto* group_node = root_node()->GetNodeForHandle(
      model->group_model()->GetTabGroup(group_id)->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);

  auto* header_view = group_view->group_header();
  ASSERT_NE(header_view, nullptr);

  auto* first_tab_node = group_node->children()[0].get();
  auto* first_tab_view = views::AsViewClass<TabView>(first_tab_node->view());
  ASSERT_NE(first_tab_view, nullptr);

  views::FocusSearch focus_search(group_view, /*cycle=*/false,
                                  /*accessibility_mode=*/true);
  views::FocusTraversable* dummy_focus_traversable = nullptr;
  views::View* dummy_focus_traversable_view = nullptr;

  views::View* next_from_header = focus_search.FindNextFocusableView(
      header_view, views::FocusSearch::SearchDirection::kForwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(first_tab_view, next_from_header);

  views::View* prev_from_tab = focus_search.FindNextFocusableView(
      first_tab_view, views::FocusSearch::SearchDirection::kBackwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(header_view, prev_from_tab);
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest, FocusTraversalInFocusMode) {
  DisableFocusAnimations();
  TabStripModel* model = browser()->GetTabStripModel();
  AppendTab();
  AppendTab();
  tab_groups::TabGroupId group_id = model->AddToNewGroup({0, 1});

  auto* group_node = root_node()->GetNodeForHandle(
      model->group_model()->GetTabGroup(group_id)->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);

  auto* header_view = group_view->group_header();
  ASSERT_NE(header_view, nullptr);

  auto* first_tab_node = group_node->children()[0].get();
  auto* first_tab_view = views::AsViewClass<TabView>(first_tab_node->view());
  ASSERT_NE(first_tab_view, nullptr);

  model->EnterFocusMode(group_id);
  RunScheduledLayouts();

  auto* unfocus_button = group_view->unfocus_header_for_testing();
  ASSERT_NE(unfocus_button, nullptr);
  EXPECT_TRUE(unfocus_button->GetVisible());

  views::FocusSearch focus_search(group_view, /*cycle=*/false,
                                  /*accessibility_mode=*/true);
  views::FocusTraversable* dummy_focus_traversable = nullptr;
  views::View* dummy_focus_traversable_view = nullptr;

  views::View* next_from_unfocus = focus_search.FindNextFocusableView(
      unfocus_button, views::FocusSearch::SearchDirection::kForwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(header_view, next_from_unfocus);

  views::View* next_from_header = focus_search.FindNextFocusableView(
      header_view, views::FocusSearch::SearchDirection::kForwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);

  if (GetParam() == TabStripOrientation::kVertical) {
    ASSERT_NE(header_view->editor_bubble_button(), nullptr);
    EXPECT_TRUE(header_view->editor_bubble_button()->GetVisible());
    EXPECT_EQ(header_view->editor_bubble_button(), next_from_header);

    views::View* next_from_editor = focus_search.FindNextFocusableView(
        header_view->editor_bubble_button(),
        views::FocusSearch::SearchDirection::kForwards,
        views::FocusSearch::TraversalDirection::kDown,
        views::FocusSearch::StartingViewPolicy::kSkipStartingView,
        views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
        &dummy_focus_traversable, &dummy_focus_traversable_view);
    EXPECT_EQ(first_tab_view, next_from_editor);

    views::View* prev_from_tab = focus_search.FindNextFocusableView(
        first_tab_view, views::FocusSearch::SearchDirection::kBackwards,
        views::FocusSearch::TraversalDirection::kDown,
        views::FocusSearch::StartingViewPolicy::kSkipStartingView,
        views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
        &dummy_focus_traversable, &dummy_focus_traversable_view);
    EXPECT_EQ(header_view->editor_bubble_button(), prev_from_tab);

    views::View* prev_from_editor = focus_search.FindNextFocusableView(
        header_view->editor_bubble_button(),
        views::FocusSearch::SearchDirection::kBackwards,
        views::FocusSearch::TraversalDirection::kDown,
        views::FocusSearch::StartingViewPolicy::kSkipStartingView,
        views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
        &dummy_focus_traversable, &dummy_focus_traversable_view);
    EXPECT_EQ(header_view, prev_from_editor);
  } else {
    EXPECT_EQ(first_tab_view, next_from_header);

    views::View* prev_from_tab = focus_search.FindNextFocusableView(
        first_tab_view, views::FocusSearch::SearchDirection::kBackwards,
        views::FocusSearch::TraversalDirection::kDown,
        views::FocusSearch::StartingViewPolicy::kSkipStartingView,
        views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
        &dummy_focus_traversable, &dummy_focus_traversable_view);
    EXPECT_EQ(header_view, prev_from_tab);
  }

  views::View* prev_from_header = focus_search.FindNextFocusableView(
      header_view, views::FocusSearch::SearchDirection::kBackwards,
      views::FocusSearch::TraversalDirection::kDown,
      views::FocusSearch::StartingViewPolicy::kSkipStartingView,
      views::FocusSearch::AnchoredDialogPolicy::kCanGoIntoAnchoredDialog,
      &dummy_focus_traversable, &dummy_focus_traversable_view);
  EXPECT_EQ(unfocus_button, prev_from_header);

  model->ExitFocusMode();
}

// Closing the focused group while its enter transition is still running tears
// the group view down cleanly and animates the remaining tabs back in across
// both orientations.
IN_PROC_BROWSER_TEST_P(TabGroupViewTest,
                       SeparatorHiddenUntilCollapseAnimationEnds) {
  if (!is_horizontal()) {
    GTEST_SKIP() << "Separators are only painted in the horizontal tab strip.";
  }
  // Tabs layout:
  // Tab 0: ungrouped (active)
  // Tab 1: Group
  // Tab 2: ungrouped
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->AddToNewGroup({1});
  model->ActivateTabAt(0);
  RunScheduledLayouts();
  TabGroupView* const group_view = GetTabGroupView(group_id);
  ASSERT_NE(group_view, nullptr);
  views::View* const grouped_tab =
      root_node()
          ->GetNodeForHandle(model->GetTabAtIndex(1)->GetHandle())
          ->view();

  // While the collapse animation runs, the grouped tab is still visible, so the
  // header doesn't paint a separator over it.
  EnableFocusAnimations();
  group_view->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  ASSERT_TRUE(group_view->IsCollapsed());
  ASSERT_TRUE(grouped_tab->GetVisible());
  EXPECT_EQ(group_view->GetSeparatorOpacities().right, 0.0f);

  // Once the animation ends and the grouped tab is hidden, the separator is
  // shown.
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !grouped_tab->GetVisible(); }));
  ResetTabHoverState(
      root_node()
          ->GetNodeForHandle(model->GetTabAtIndex(2)->GetHandle())
          ->view());
  EXPECT_EQ(group_view->GetSeparatorOpacities().right, 1.0f);
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest,
                       SeparatorHiddenDuringFocusModeTransitions) {
  if (!is_horizontal()) {
    GTEST_SKIP() << "Separators are only painted in the horizontal tab strip.";
  }
  DisableFocusAnimations();
  // Tabs layout:
  // Tab 0: ungrouped (active)
  // Tab 1: Group A (collapsed)
  // Tab 2: ungrouped
  // Tab 3: Group B
  AppendTab();
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_a = model->AddToNewGroup({1});
  const tab_groups::TabGroupId group_b = model->AddToNewGroup({3});
  model->ActivateTabAt(0);
  RunScheduledLayouts();
  TabGroupView* const group_view_a = GetTabGroupView(group_a);
  ASSERT_NE(group_view_a, nullptr);
  group_view_a->ToggleCollapsedState(
      ToggleTabGroupCollapsedStateOrigin::kMenuAction);
  RunScheduledLayouts();
  views::View* const adjacent_tab =
      root_node()
          ->GetNodeForHandle(model->GetTabAtIndex(2)->GetHandle())
          ->view();
  ResetTabHoverState(adjacent_tab);
  ASSERT_EQ(group_view_a->GetSeparatorOpacities().right, 1.0f);

  // Group A is shrunk away while Group B is focused, so it doesn't paint a
  // separator while focus mode is entered, active, or exited.
  EnableFocusAnimations();
  model->EnterFocusMode(group_b);
  AdvanceFocusMotion(base::Milliseconds(100));
  ASSERT_TRUE(BrowserAnimationController::From(browser())->IsAnimating(
      FocusModeAnimations::kFocusMode));
  EXPECT_EQ(group_view_a->GetSeparatorOpacities().right, 0.0f);

  FinishFocusMotion();
  ASSERT_EQ(model->GetFocusedGroup(), group_b);
  EXPECT_EQ(group_view_a->GetSeparatorOpacities().right, 0.0f);

  model->ExitFocusMode();
  AdvanceFocusMotion(base::Milliseconds(100));
  ASSERT_TRUE(BrowserAnimationController::From(browser())->IsAnimating(
      FocusModeAnimations::kFocusMode));
  EXPECT_EQ(group_view_a->GetSeparatorOpacities().right, 0.0f);

  // Once focus mode is fully exited, the separator is shown again.
  FinishFocusMotion();
  ASSERT_FALSE(model->GetFocusedGroup().has_value());
  ResetTabHoverState(adjacent_tab);
  EXPECT_EQ(group_view_a->GetSeparatorOpacities().right, 1.0f);
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest,
                       FocusModeGroupClosedMidEnterAnimation) {
  DisableFocusAnimations();
  tab_groups::TabGroupId group_id = CreateInactiveTabGroup();
  ASSERT_NE(GetTabGroupView(group_id), nullptr);
  EnableFocusAnimations();

  TabStripModel* const model = browser()->GetTabStripModel();
  model->EnterFocusMode(group_id);
  AdvanceFocusMotion(base::Milliseconds(150));
  ASSERT_TRUE(BrowserAnimationController::From(browser())->IsAnimating(
      FocusModeAnimations::kFocusMode));

  model->CloseAllTabsInGroup(group_id);
  RunScheduledLayouts();
  AdvanceFocusMotion(base::Milliseconds(125));
  for (views::View* child : unpinned_collection_node()->view()->children()) {
    EXPECT_TRUE(child->GetVisible());
    EXPECT_GT(is_horizontal() ? child->width() : child->height(), 0);
  }
  FinishFocusMotion();

  EXPECT_FALSE(model->group_model()->ContainsTabGroup(group_id));
  EXPECT_FALSE(model->GetFocusedGroup().has_value());
  EXPECT_EQ(unpinned_collection_node()->GetChildNodeOfType(
                TabCollectionNode::Type::GROUP),
            nullptr);
  for (views::View* child : unpinned_collection_node()->view()->children()) {
    EXPECT_TRUE(child->GetVisible());
    EXPECT_EQ(child->layer(), nullptr);
  }
}

IN_PROC_BROWSER_TEST_P(
    TabGroupViewTest,
    FocusingCollapsedGroupDoesNotStartCompetingLayoutAnimation) {
  DisableFocusAnimations();
  const tab_groups::TabGroupId group_id = CreateInactiveTabGroup();
  TabGroupView* const group_view = GetTabGroupView(group_id);
  ASSERT_NE(group_view, nullptr);

  group_view->ToggleCollapsedState(
      ToggleTabGroupCollapsedStateOrigin::kMenuAction);
  RunScheduledLayouts();
  ASSERT_TRUE(group_view->IsCollapsed());

  EnableFocusAnimations();
  const BrowserAnimationController* const anim_controller =
      BrowserAnimationController::From(browser());
  browser()->GetTabStripModel()->EnterFocusMode(group_id);
  RunScheduledLayouts();

  // Auto-expanding a collapsed group as part of entering focus mode must snap
  // into the focus motion rather than running a competing layout animation.
  EXPECT_FALSE(group_view->IsCollapsed());
  EXPECT_TRUE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  EXPECT_FALSE(IsAnyTabLayoutAnimating());

  FinishFocusMotion();
  EXPECT_TRUE(group_view->unfocus_header()->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabGroupViewTest,
                       NonAnimatedFocusChangeInvalidatesCachedGroupSizes) {
  DisableFocusAnimations();
  AppendTab();
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_a = model->AddToNewGroup({0, 1});
  const tab_groups::TabGroupId group_b = model->AddToNewGroup({2, 3});
  const tab_groups::TabGroupVisualData visual_data(
      u"", tab_groups::TabGroupColorId::kBlue);
  model->ChangeTabGroupVisuals(group_a, visual_data, /*is_customized=*/false);
  model->ChangeTabGroupVisuals(group_b, visual_data, /*is_customized=*/false);

  model->EnterFocusMode(group_a);
  RunScheduledLayouts();

  TabGroupView* const group_view_a = GetTabGroupView(group_a);
  TabGroupView* const group_view_b = GetTabGroupView(group_b);
  ASSERT_NE(group_view_a, nullptr);
  ASSERT_NE(group_view_b, nullptr);
  ASSERT_TRUE(group_view_a->unfocus_header()->GetVisible());
  ASSERT_FALSE(group_view_b->unfocus_header()->GetVisible());

  const gfx::Size a_focused_min = group_view_a->GetMinimumSize();
  const int a_focused_crossover = group_view_a->GetCrossoverWidth();
  const gfx::Size a_focused_pref =
      group_view_a->GetPreferredSize(views::SizeBounds());
  const gfx::Size b_unfocused_min = group_view_b->GetMinimumSize();
  const int b_unfocused_crossover = group_view_b->GetCrossoverWidth();
  const gfx::Size b_unfocused_pref =
      group_view_b->GetPreferredSize(views::SizeBounds());

  // Switch focus to `group_b` via the non-animated `Reset()` path
  // (`!ShouldAnimateLayout()`), with identical group colors so
  // `Widget::ThemeChanged()` does not mask missing layout invalidation.
  model->RemoveObserver(root_node());
  model->EnterFocusMode(group_b);
  model->AddObserver(root_node());

  TabStripCollectionController* const controller = collection_controller();
  ASSERT_NE(controller, nullptr);
  ASSERT_FALSE(controller->ShouldAnimateLayout());
  controller->TabGroupFocusChanged(group_b, group_a);
  RunScheduledLayouts();

  EXPECT_FALSE(group_view_a->unfocus_header()->GetVisible());
  EXPECT_TRUE(group_view_b->unfocus_header()->GetVisible());
  if (GetParam() == TabStripOrientation::kHorizontal) {
    EXPECT_LT(group_view_a->GetMinimumSize().width(), a_focused_min.width());
    EXPECT_LT(group_view_a->GetCrossoverWidth(), a_focused_crossover);
    EXPECT_LT(group_view_a->GetPreferredSize(views::SizeBounds()).width(),
              a_focused_pref.width());
    EXPECT_GT(group_view_b->GetMinimumSize().width(), b_unfocused_min.width());
    EXPECT_GT(group_view_b->GetCrossoverWidth(), b_unfocused_crossover);
    EXPECT_GT(group_view_b->GetPreferredSize(views::SizeBounds()).width(),
              b_unfocused_pref.width());
  } else {
    EXPECT_LT(group_view_a->GetMinimumSize().height(), a_focused_min.height());
    EXPECT_LT(group_view_a->GetPreferredSize(views::SizeBounds()).height(),
              a_focused_pref.height());
    EXPECT_GT(group_view_b->GetMinimumSize().height(),
              b_unfocused_min.height());
    EXPECT_GT(group_view_b->GetPreferredSize(views::SizeBounds()).height(),
              b_unfocused_pref.height());
  }
}

// Promoting a focused ephemeral (non-group focus) group turns it into a regular
// focused group without changing which group is focused. The Unfocus button
// must switch from the neutral ephemeral colors to the group's color, and the
// browser must take on the group's focus theme.
IN_PROC_BROWSER_TEST_P(TabGroupViewTest,
                       PromotingEphemeralGroupAppliesGroupColors) {
  DisableFocusAnimations();
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->EnterFocusMode({1, 2});
  RunScheduledLayouts();
  ASSERT_TRUE(model->IsEphemeralTabGroup(group_id));

  TabGroupView* const group_view = GetTabGroupView(group_id);
  ASSERT_NE(group_view, nullptr);
  const TabGroupUnfocusButton* const unfocus_button =
      group_view->unfocus_header();
  ASSERT_TRUE(unfocus_button->GetVisible());
  BrowserWidget* const browser_widget =
      BrowserView::GetBrowserViewForBrowser(browser())->browser_widget();

  // The color provider changes when the browser theme does, so these read it
  // each time.
  const auto button_color = [&]() {
    return unfocus_button->GetBackground()->color().ResolveToSkColor(
        unfocus_button->GetColorProvider());
  };
  const auto ephemeral_color = [&]() {
    return unfocus_button->GetColorProvider()->GetColor(
        unfocus_button->GetWidget()->ShouldPaintAsActive()
            ? kColorTabGroupEphemeralHeaderBackgroundFrameActive
            : kColorTabGroupEphemeralHeaderBackgroundFrameInactive);
  };
  const auto group_color = [&]() {
    return unfocus_button->GetColorProvider()->GetColor(
        GetTabGroupTabStripColorId(
            model->group_model()->GetTabGroup(group_id)->visual_data()->color(),
            unfocus_button->GetWidget()->ShouldPaintAsActive()));
  };
  // On shared browser_tests runners, the OS cursor may rest over the unfocus
  // button, causing TabGroupUnfocusButton::GetBackgroundColor() to composite
  // kColorSysStateHoverOnSubtle over the base color.
  const auto hovered_color = [&](SkColor base_color) {
    return color_utils::GetResultingPaintColor(
        unfocus_button->GetColorProvider()->GetColor(
            ui::kColorSysStateHoverOnSubtle),
        base_color);
  };
  const auto button_matches = [&](SkColor base_color) {
    const SkColor actual = button_color();
    return actual == base_color || actual == hovered_color(base_color);
  };

  // Ephemeral groups use neutral colors and do not theme the browser.
  EXPECT_THAT(button_color(), testing::AnyOf(ephemeral_color(),
                                             hovered_color(ephemeral_color())));
  EXPECT_EQ(browser_widget->user_color_override(), std::nullopt);

  model->PromoteEphemeralTabGroup(group_id);
  RunScheduledLayouts();
  ASSERT_FALSE(model->IsEphemeralTabGroup(group_id));
  ASSERT_EQ(model->GetFocusedGroup(), group_id);
  ASSERT_NE(group_color(), ephemeral_color());
  EXPECT_NE(browser_widget->user_color_override(), std::nullopt);
  // The theme change that refreshes the button can be delivered in a later
  // task.
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return button_matches(group_color()); }));

  // A later color change is applied to the now-regular group.
  const tab_groups::TabGroupColorId new_color =
      model->group_model()->GetTabGroup(group_id)->visual_data()->color() ==
              tab_groups::TabGroupColorId::kRed
          ? tab_groups::TabGroupColorId::kBlue
          : tab_groups::TabGroupColorId::kRed;
  model->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(u"Promoted", new_color));
  RunScheduledLayouts();
  EXPECT_THAT(button_color(),
              testing::AnyOf(group_color(), hovered_color(group_color())));
  EXPECT_NE(browser_widget->user_color_override(), std::nullopt);
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabGroupViewTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

class VerticalTabGroupViewBrowserTest : public TabGroupViewTestBase {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return TabStripOrientation::kVertical;
  }
};

IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       HeaderCollapseIconUpdatesWithCollapseState) {
  CreateInactiveTabGroup();

  // Verify the collapse icon is correct.
  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  TabGroupHeaderView* group_header =
      views::AsViewClass<TabGroupView>(group_node->view())->group_header();
  EXPECT_EQ(group_header->collapse_icon_for_testing()
                ->GetImageModel()
                .GetVectorIcon()
                .vector_icon()
                ->name,
            features::IsRoundedIconsEnabled()
                ? vector_icons::kKeyboardArrowUpIcon.name
                : kKeyboardArrowUpChromeRefreshOldIcon.name);

  // Collapse the tab group and verify the collapse icon is correctly updated.
  ClickTabGroupHeaderToToggleCollapse();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return group_header->collapse_icon_for_testing()
               ->GetImageModel()
               .GetVectorIcon()
               .vector_icon()
               ->name == (features::IsRoundedIconsEnabled()
                              ? kKeyboardArrowDownIcon.name
                              : kKeyboardArrowDownChromeRefreshOldIcon.name);
  }));
}

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)
#define MAYBE_EditorBubbleOpensOnEditorBubbleButtonPress \
  EditorBubbleOpensOnEditorBubbleButtonPress
#else
#define MAYBE_EditorBubbleOpensOnEditorBubbleButtonPress \
  DISABLED_EditorBubbleOpensOnEditorBubbleButtonPress
#endif
IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       MAYBE_EditorBubbleOpensOnEditorBubbleButtonPress) {
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::GetInstance()->RunningOnWaylandForTest()) {
    // The test constantly failing on wayland.
    return;
  }
#endif

  CreateInactiveTabGroup();

  TabGroupHeaderView* const tab_group_header =
      views::AsViewClass<TabGroupHeaderView>(
          BrowserElementsViews::From(browser())->GetView(
              kTabGroupHeaderElementId));
  ui::MouseEvent mouse_press_event(ui::EventType::kMousePressed, gfx::Point(),
                                   gfx::Point(), ui::EventTimeForNow(),
                                   ui::EF_LEFT_MOUSE_BUTTON,
                                   ui::EF_LEFT_MOUSE_BUTTON);

  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTabGroupEditorBubbleId));
  tab_group_header->editor_bubble_button()->OnMousePressed(mouse_press_event);
  // The editor dialog should be visible after activating it via the tab group
  // header's editor bubble button.
  EXPECT_TRUE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTabGroupEditorBubbleId));
}

IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       GroupLineHiddenAndTabsAlignedInFocusMode) {
  auto animation_mode_reset = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  tab_groups::TabGroupId group_id = CreateInactiveTabGroup();

  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  TabGroupView* group_view =
      views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_TRUE(group_view);

  TabCollectionNode* tab_node = group_node->children()[0].get();
  TabView* tab = views::AsViewClass<TabView>(tab_node->view());
  ASSERT_TRUE(tab);

  // Initially in expanded mode (not focused), group line is visible and tab is
  // indented.
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  EXPECT_EQ(tab->x(), TabGroupView::kTabLeadingPadding);

  // Focus the group.
  browser()->GetTabStripModel()->EnterFocusMode(group_id);
  RunScheduledLayouts();

  // In focus mode, group line should be hidden and tab should be aligned at x =
  // 0.
  EXPECT_FALSE(group_view->group_line()->GetVisible());
  EXPECT_EQ(tab->x(), 0);

  // Unfocus the group.
  browser()->GetTabStripModel()->ExitFocusMode();
  RunScheduledLayouts();

  // Group line should be restored and tab indented again.
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  EXPECT_EQ(tab->x(), TabGroupView::kTabLeadingPadding);
}

IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       HeaderVisibilityInNonGroupFocusMode) {
  AppendTab();
  AppendTab();

  // Enter non-group focus mode, which creates an ephemeral tab group.
  browser()->GetTabStripModel()->EnterFocusMode({1});
  RunScheduledLayouts();

  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_TRUE(group_node);
  TabGroupView* group_view =
      views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_TRUE(group_view);
  TabGroupHeaderView* group_header = group_view->group_header();
  ASSERT_TRUE(group_header);

  // In non-group focus mode, the collapse (caret) icon should be hidden and
  // the 3-dot editor bubble button should be visible.
  EXPECT_FALSE(group_header->collapse_icon_for_testing()->GetVisible());
  EXPECT_TRUE(group_header->editor_bubble_button()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       EditorBubbleButtonNotVisibleOnHoverWhenCollapsed) {
  auto animation_mode_reset = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  tab_groups::TabGroupId group_id = CreateInactiveTabGroup();

  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_TRUE(group_node);
  TabGroupView* group_view =
      views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_TRUE(group_view);
  TabGroupHeaderView* group_header = group_view->group_header();
  ASSERT_TRUE(group_header);

  // Collapse vertical tabs.
  vertical_tab_strip_state_controller()->RequestCollapse(true);
  RunScheduledLayouts();
  ASSERT_TRUE(vertical_tab_strip_state_controller()->IsCollapsed());

  // Enter focus mode.
  browser()->GetTabStripModel()->EnterFocusMode(group_id);
  RunScheduledLayouts();
  EXPECT_TRUE(group_header->editor_bubble_button()->GetVisible());

  // Exit focus mode.
  browser()->GetTabStripModel()->ExitFocusMode();
  RunScheduledLayouts();

  // Hover over the tab group header and verify the 3-dot button is not visible.
  ui::test::EventGenerator event_generator(
      views::GetRootWindow(group_header->GetWidget()),
      browser()->GetWindow()->GetNativeWindow());
  event_generator.MoveMouseTo(group_header->GetBoundsInScreen().CenterPoint());
  ui::MouseEvent mouse_enter_event(ui::EventType::kMouseEntered, gfx::Point(),
                                   gfx::Point(), ui::EventTimeForNow(), 0, 0);
  group_header->OnMouseEntered(mouse_enter_event);

  EXPECT_FALSE(group_header->editor_bubble_button()->GetVisible());
}

// Creating a tab group in a collapsed vertical tab strip must snap the new
// `TabGroupHeaderView` to its full target width immediately rather than
// animating its width from zero.
IN_PROC_BROWSER_TEST_F(
    VerticalTabGroupViewBrowserTest,
    CreateTabGroupInCollapsedVerticalTabStripSnapsHeaderWidth) {
  AppendTab();
  views::Widget* const widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  ASSERT_NE(widget, nullptr);

  // Collapse the vertical tab strip without waiting for the collapse animation.
  {
    auto disable_animations = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
    vertical_tab_strip_state_controller()->RequestCollapse(true);
    RunScheduledLayouts();
    ASSERT_TRUE(vertical_tab_strip_state_controller()->IsCollapsed());
  }

  auto enable_animations = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  const tab_groups::TabGroupId group_id =
      browser()->GetTabStripModel()->AddToNewGroup({0});
  widget->LayoutRootViewIfNecessary();

  TabGroupView* const group_view = GetTabGroupView(group_id);
  ASSERT_NE(group_view, nullptr);
  TabGroupHeaderView* const group_header = group_view->group_header();
  ASSERT_NE(group_header, nullptr);
  auto* const controller = root_node()->GetController();
  ASSERT_NE(controller, nullptr);
  ASSERT_TRUE(controller->animation_coordinator().IsAnimating());

  const int initial_header_width = group_header->width();
  EXPECT_GT(initial_header_width, 0);

  gfx::SlideAnimation progress(nullptr);
  progress.Reset(0.5);
  controller->animation_coordinator().AnimationProgressed(&progress);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(group_header->width(), initial_header_width);

  controller->animation_coordinator().AnimationEnded(nullptr);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(group_header->width(), initial_header_width);
}

IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       FocusModeEnterAndExitAnimation) {
  DisableFocusAnimations();
  tab_groups::TabGroupId group_id = CreateInactiveTabGroup();
  TabGroupView* const group_view = GetTabGroupView(group_id);
  ASSERT_NE(group_view, nullptr);
  const TabGroupUnfocusButton* const unfocus_button =
      group_view->unfocus_header();
  TabGroupLineView* const group_line = group_view->group_line();
  views::View* const grouped_tab_view =
      group_view->collection_node()->children()[0]->view();
  views::View* const unrelated_tab_view =
      unpinned_collection_node()->children()[0]->view();
  const int unrelated_tab_height = unrelated_tab_view->height();
  ASSERT_GT(unrelated_tab_height, 0);

  EXPECT_FALSE(unfocus_button->GetVisible());
  EXPECT_TRUE(group_line->GetVisible());
  EXPECT_EQ(grouped_tab_view->x(), TabGroupView::kTabLeadingPadding);
  EXPECT_LE(group_line->bounds().right(), grouped_tab_view->x());

  EnableFocusAnimations();
  TabStripModel* const model = browser()->GetTabStripModel();
  const BrowserAnimationController* const anim_controller =
      BrowserAnimationController::From(browser());

  // Enter: the focus motion drives the layouts directly, so no tab layout
  // animation runs alongside it. The Unfocus button grows in from zero height
  // while the group line stays to the left of the grouped tabs as it fades out,
  // and the unrelated tab shrinks away rather than disappearing at once.
  model->EnterFocusMode(group_id);
  RunScheduledLayouts();
  EXPECT_TRUE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  EXPECT_FALSE(IsAnyTabLayoutAnimating());
  EXPECT_TRUE(group_line->GetVisible());
  EXPECT_LE(group_line->bounds().right(), grouped_tab_view->x());
  EXPECT_TRUE(unrelated_tab_view->GetVisible());

  AdvanceFocusMotion(base::Milliseconds(150));
  EXPECT_TRUE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  EXPECT_TRUE(unfocus_button->GetVisible());
  EXPECT_GT(unfocus_button->height(), 0);
  EXPECT_LT(group_line->opacity(), 1.0f);
  EXPECT_TRUE(group_line->GetVisible());
  EXPECT_LE(group_line->bounds().right(), grouped_tab_view->x());
  EXPECT_LT(unrelated_tab_view->height(), unrelated_tab_height);
  EXPECT_FALSE(IsAnyTabLayoutAnimating());

  FinishFocusMotion();
  EXPECT_TRUE(unfocus_button->GetVisible());
  EXPECT_FALSE(group_line->GetVisible());
  EXPECT_EQ(grouped_tab_view->x(), 0);
  EXPECT_FALSE(unrelated_tab_view->GetVisible());

  // Exit: the Unfocus button stays visible while it shrinks out and the
  // unrelated tab grows back in.
  model->ExitFocusMode();
  RunScheduledLayouts();
  EXPECT_TRUE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  EXPECT_FALSE(IsAnyTabLayoutAnimating());
  EXPECT_TRUE(unfocus_button->GetVisible());
  EXPECT_LE(group_line->bounds().right(), grouped_tab_view->x());

  AdvanceFocusMotion(base::Milliseconds(125));
  EXPECT_TRUE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  EXPECT_TRUE(unrelated_tab_view->GetVisible());
  EXPECT_GT(unrelated_tab_view->height(), 0);
  EXPECT_LT(unrelated_tab_view->height(), unrelated_tab_height);
  EXPECT_LE(group_line->bounds().right(), grouped_tab_view->x());

  FinishFocusMotion();
  EXPECT_FALSE(unfocus_button->GetVisible());
  EXPECT_TRUE(group_line->GetVisible());
  EXPECT_EQ(grouped_tab_view->x(), TabGroupView::kTabLeadingPadding);
  EXPECT_LE(group_line->bounds().right(), grouped_tab_view->x());
  EXPECT_TRUE(unrelated_tab_view->GetVisible());
  EXPECT_EQ(unrelated_tab_view->height(), unrelated_tab_height);
}

IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       FocusModeSwitchGroupsMidAnimation) {
  DisableFocusAnimations();
  AppendTab();
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_a = model->AddToNewGroup({1});
  const tab_groups::TabGroupId group_b = model->AddToNewGroup({3});
  ActivateTab(model->GetTabAtIndex(2));

  TabGroupView* const group_view_a = GetTabGroupView(group_a);
  TabGroupView* const group_view_b = GetTabGroupView(group_b);
  ASSERT_NE(group_view_a, nullptr);
  ASSERT_NE(group_view_b, nullptr);
  views::View* const unrelated_tab_view =
      unpinned_collection_node()->children()[0]->view();

  EnableFocusAnimations();
  model->EnterFocusMode(group_a);
  AdvanceFocusMotion(base::Milliseconds(150));
  ASSERT_TRUE(group_view_a->unfocus_header()->GetVisible());
  ASSERT_GT(group_view_a->unfocus_header()->height(), 0);

  model->EnterFocusMode(group_b);
  RunScheduledLayouts();

  EXPECT_FALSE(unrelated_tab_view->GetVisible());
  EXPECT_TRUE(group_view_a->unfocus_header()->GetVisible());
  EXPECT_FALSE(group_view_a->group_line()->GetVisible());

  // The enter curve is front-loaded, so kFocusSwitchHandoffProgress (0.75) is
  // reached around 50 ms into the 300 ms motion. Before the handoff the
  // outgoing group holds the top of the container and slides out.
  AdvanceFocusMotion(base::Milliseconds(25));
  EXPECT_TRUE(group_view_a->GetVisible());
  EXPECT_FALSE(group_view_b->GetVisible());
  EXPECT_LT(group_view_a->GetFocusSwitchSlideOffset(), 0);
  EXPECT_FALSE(unrelated_tab_view->GetVisible());
  EXPECT_EQ(unrelated_tab_view->layer(), nullptr);
  ASSERT_NE(group_view_a->layer(), nullptr);
  EXPECT_GT(group_view_a->layer()->opacity(), 0.0f);
  EXPECT_LT(group_view_a->layer()->opacity(), 1.0f);
  EXPECT_EQ(group_view_b->layer(), nullptr);
  EXPECT_EQ(group_view_a->y(), 0);

  // After the handoff (100 ms in) the incoming group takes its place and
  // slides in.
  AdvanceFocusMotion(base::Milliseconds(75));
  EXPECT_FALSE(group_view_a->GetVisible());
  EXPECT_TRUE(group_view_b->GetVisible());
  EXPECT_GT(group_view_b->GetFocusSwitchSlideOffset(), 0);
  EXPECT_FALSE(unrelated_tab_view->GetVisible());
  EXPECT_EQ(unrelated_tab_view->layer(), nullptr);
  EXPECT_EQ(group_view_a->layer(), nullptr);
  ASSERT_NE(group_view_b->layer(), nullptr);
  EXPECT_GT(group_view_b->layer()->opacity(), 0.0f);
  EXPECT_LT(group_view_b->layer()->opacity(), 1.0f);
  EXPECT_EQ(group_view_b->y(), 0);
  EXPECT_TRUE(group_view_b->unfocus_header()->GetVisible());
  EXPECT_FALSE(group_view_b->group_line()->GetVisible());

  FinishFocusMotion();

  EXPECT_FALSE(unrelated_tab_view->GetVisible());
  EXPECT_FALSE(group_view_a->GetVisible());
  EXPECT_FALSE(group_view_a->unfocus_header()->GetVisible());
  EXPECT_TRUE(group_view_b->GetVisible());
  EXPECT_TRUE(group_view_b->unfocus_header()->GetVisible());
  EXPECT_EQ(group_view_a->GetFocusSwitchSlideOffset(), 0);
  EXPECT_EQ(group_view_b->GetFocusSwitchSlideOffset(), 0);
  EXPECT_EQ(group_view_a->layer(), nullptr);
  EXPECT_EQ(group_view_b->layer(), nullptr);
}

// Exiting focus on an ephemeral (non-group focus) group defers removing the
// group in the model until the exit motion finishes, so the group view stays
// alive and shrinks both its unfocus button and header away while the
// unrelated tabs grow back.
IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       FocusModeExitOfEphemeralGroup) {
  DisableFocusAnimations();
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  views::View* const unpinned_view = unpinned_collection_node()->view();
  views::View* const unrelated_tab_view =
      unpinned_collection_node()->children()[0]->view();
  const int unrelated_tab_height = unrelated_tab_view->height();
  ASSERT_GT(unrelated_tab_height, 0);
  const auto find_group_view = [&]() -> TabGroupView* {
    const auto it = std::ranges::find_if(
        unpinned_view->children(),
        [](views::View* v) { return views::IsViewClass<TabGroupView>(v); });
    return it == unpinned_view->children().end()
               ? nullptr
               : views::AsViewClass<TabGroupView>(*it);
  };

  EnableFocusAnimations();
  const BrowserAnimationController* const anim_controller =
      BrowserAnimationController::From(browser());
  const tab_groups::TabGroupId group_id = model->EnterFocusMode({1, 2});
  RunScheduledLayouts();
  EXPECT_TRUE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  TabGroupView* const group_view = find_group_view();
  ASSERT_NE(group_view, nullptr);
  EXPECT_EQ(SkColorGetA(group_view->group_header()
                            ->title_label_for_testing()
                            ->GetEnabledColor()),
            0u);

  FinishFocusMotion();
  const int group_view_height = group_view->height();
  EXPECT_FALSE(unrelated_tab_view->GetVisible());
  EXPECT_EQ(SkColorGetA(group_view->group_header()
                            ->title_label_for_testing()
                            ->GetEnabledColor()),
            SK_AlphaOPAQUE);

  model->ExitFocusMode();
  RunScheduledLayouts();
  // The controller holds the group's removal lock while the exit animation
  // runs, so the group stays in the model, unfocused.
  EXPECT_TRUE(model->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ(model->GetFocusedGroup(), std::nullopt);
  EXPECT_TRUE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  EXPECT_FALSE(IsAnyTabLayoutAnimating());
  EXPECT_EQ(find_group_view(), group_view);

  AdvanceFocusMotion(base::Milliseconds(125));
  EXPECT_TRUE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  ASSERT_EQ(find_group_view(), group_view);
  EXPECT_TRUE(group_view->GetVisible());
  EXPECT_GT(group_view->height(), 0);
  EXPECT_LT(group_view->height(), group_view_height);
  EXPECT_EQ(SkColorGetA(group_view->group_header()
                            ->title_label_for_testing()
                            ->GetEnabledColor()),
            0u);
  EXPECT_TRUE(unrelated_tab_view->GetVisible());

  FinishFocusMotion();
  // Removing the ephemeral group at the end of kExit must not kick off a
  // secondary layout animation.
  EXPECT_FALSE(IsAnyTabLayoutAnimating());
  EXPECT_FALSE(model->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ(find_group_view(), nullptr);
  EXPECT_EQ(unrelated_tab_view->height(), unrelated_tab_height);
  // The removed group's tabs were reparented into the container as the exit
  // motion ended; neither they nor the unrelated tab keep a fade layer.
  for (views::View* child : unpinned_view->children()) {
    EXPECT_EQ(child->layer(), nullptr);
  }
}

// With rich animations disabled (e.g. reduced motion), entering and exiting
// focus mode snap straight to their resting states without layering children.
IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       FocusModeWithoutRichAnimations) {
  DisableFocusAnimations();
  tab_groups::TabGroupId group_id = CreateInactiveTabGroup();
  TabGroupView* const group_view = GetTabGroupView(group_id);
  ASSERT_NE(group_view, nullptr);
  views::View* const unpinned_view = unpinned_collection_node()->view();
  TabStripModel* const model = browser()->GetTabStripModel();

  const base::CallbackListSubscription sub =
      BrowserAnimationController::From(browser())->Subscribe(
          FocusModeAnimations::kFocusMode,
          base::BindRepeating(
              [](views::View* unpinned_view, const BrowserAnimationController*,
                 BrowserAnimationUpdate) {
                for (views::View* child : unpinned_view->children()) {
                  EXPECT_EQ(child->layer(), nullptr);
                }
              },
              unpinned_view));

  model->EnterFocusMode(group_id);
  RunScheduledLayouts();
  FinishFocusMotion();

  EXPECT_TRUE(group_view->unfocus_header()->GetVisible());
  EXPECT_FALSE(group_view->group_line()->GetVisible());
  for (views::View* child : unpinned_view->children()) {
    EXPECT_EQ(child->GetVisible(), child == group_view);
    EXPECT_EQ(child->layer(), nullptr);
  }

  model->ExitFocusMode();
  RunScheduledLayouts();
  FinishFocusMotion();

  EXPECT_FALSE(group_view->unfocus_header()->GetVisible());
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  for (views::View* child : unpinned_view->children()) {
    EXPECT_TRUE(child->GetVisible());
    EXPECT_EQ(child->layer(), nullptr);
  }
}

// While a focus transition runs, the container's unrelated children paint to
// layers that fade with `FocusModeAnimations::kUnrelatedTabsOpacity`; the
// focused group never does. The layers are released once the motion ends.
IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       FocusModeFadesUnrelatedChildren) {
  DisableFocusAnimations();
  tab_groups::TabGroupId group_id = CreateInactiveTabGroup();
  TabGroupView* const group_view = GetTabGroupView(group_id);
  ASSERT_NE(group_view, nullptr);
  views::View* const unrelated_tab_view =
      unpinned_collection_node()->children()[0]->view();
  ASSERT_EQ(unrelated_tab_view->layer(), nullptr);

  EnableFocusAnimations();
  auto animation_container = base::MakeRefCounted<gfx::AnimationContainer>();
  BrowserAnimationController* const anim_controller =
      BrowserAnimationController::From(browser());
  anim_controller->SetAnimationContainerForTesting(
      FocusModeAnimations::kFocusMode, animation_container.get());
  TabStripModel* const model = browser()->GetTabStripModel();

  // Enter: the unrelated tab is layered on the first progress step and fades
  // out over [0, 100] ms while the 300 ms enter motion shrinks it away.
  model->EnterFocusMode(group_id);
  gfx::AnimationContainerTestApi enter_test_api(animation_container.get());
  RunScheduledLayouts();
  EXPECT_EQ(unrelated_tab_view->layer(), nullptr);
  EXPECT_EQ(group_view->layer(), nullptr);

  enter_test_api.IncrementTime(base::Milliseconds(50));
  RunScheduledLayouts();
  ASSERT_NE(unrelated_tab_view->layer(), nullptr);
  EXPECT_GT(unrelated_tab_view->layer()->opacity(), 0.0f);
  EXPECT_LT(unrelated_tab_view->layer()->opacity(), 1.0f);
  EXPECT_EQ(group_view->layer(), nullptr);

  enter_test_api.IncrementTime(base::Milliseconds(100));
  RunScheduledLayouts();
  ASSERT_NE(unrelated_tab_view->layer(), nullptr);
  EXPECT_EQ(unrelated_tab_view->layer()->opacity(), 0.0f);
  EXPECT_EQ(group_view->layer(), nullptr);

  enter_test_api.IncrementTime(base::Milliseconds(200));
  RunScheduledLayouts();
  EXPECT_FALSE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  EXPECT_EQ(unrelated_tab_view->layer(), nullptr);
  EXPECT_EQ(group_view->layer(), nullptr);

  // Exit: the unrelated tab is layered at opacity 0 while growing back, then
  // fades in over [167, 250] ms and releases its layer when the motion ends.
  model->ExitFocusMode();
  gfx::AnimationContainerTestApi exit_test_api(animation_container.get());
  RunScheduledLayouts();
  EXPECT_EQ(unrelated_tab_view->layer(), nullptr);
  EXPECT_EQ(group_view->layer(), nullptr);

  exit_test_api.IncrementTime(base::Milliseconds(100));
  RunScheduledLayouts();
  ASSERT_NE(unrelated_tab_view->layer(), nullptr);
  EXPECT_EQ(unrelated_tab_view->layer()->opacity(), 0.0f);
  EXPECT_TRUE(unrelated_tab_view->GetVisible());
  EXPECT_EQ(group_view->layer(), nullptr);

  exit_test_api.IncrementTime(base::Milliseconds(100));
  RunScheduledLayouts();
  ASSERT_NE(unrelated_tab_view->layer(), nullptr);
  EXPECT_GT(unrelated_tab_view->layer()->opacity(), 0.0f);
  EXPECT_LT(unrelated_tab_view->layer()->opacity(), 1.0f);
  EXPECT_EQ(group_view->layer(), nullptr);

  exit_test_api.IncrementTime(base::Milliseconds(100));
  RunScheduledLayouts();
  EXPECT_FALSE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  EXPECT_EQ(unrelated_tab_view->layer(), nullptr);
  EXPECT_EQ(group_view->layer(), nullptr);
  EXPECT_TRUE(unrelated_tab_view->GetVisible());

  anim_controller->SetAnimationContainerForTesting(
      FocusModeAnimations::kFocusMode, nullptr);
}

// A child that leaves the container mid-transition (here, an unrelated tab
// pulled into the focused group) gives up its fade layer rather than carrying
// it into its new parent.
IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       FocusModeFadeReleasedWhenChildLeavesContainer) {
  DisableFocusAnimations();
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->AddToNewGroup({2});
  ActivateTab(model->GetTabAtIndex(0));
  TabGroupView* const group_view = GetTabGroupView(group_id);
  ASSERT_NE(group_view, nullptr);
  views::View* const unpinned_view = unpinned_collection_node()->view();
  views::View* const tab_view_1 =
      unpinned_collection_node()->children()[1]->view();
  ASSERT_TRUE(views::IsViewClass<TabView>(tab_view_1));

  EnableFocusAnimations();
  auto animation_container = base::MakeRefCounted<gfx::AnimationContainer>();
  BrowserAnimationController* const anim_controller =
      BrowserAnimationController::From(browser());
  anim_controller->SetAnimationContainerForTesting(
      FocusModeAnimations::kFocusMode, animation_container.get());

  model->EnterFocusMode(group_id);
  gfx::AnimationContainerTestApi test_api(animation_container.get());
  test_api.IncrementTime(base::Milliseconds(50));
  RunScheduledLayouts();
  ASSERT_NE(tab_view_1->layer(), nullptr);
  EXPECT_LT(tab_view_1->layer()->opacity(), 1.0f);

  // Move tab 1 into the focused group while the enter motion is still running.
  model->AddToExistingGroup({1}, group_id);
  RunScheduledLayouts();
  EXPECT_TRUE(group_view->Contains(tab_view_1));
  EXPECT_EQ(tab_view_1->layer(), nullptr);

  test_api.IncrementTime(base::Milliseconds(300));
  RunScheduledLayouts();
  EXPECT_FALSE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
  EXPECT_EQ(tab_view_1->layer(), nullptr);
  for (views::View* child : unpinned_view->children()) {
    EXPECT_EQ(child->layer(), nullptr);
  }

  anim_controller->SetAnimationContainerForTesting(
      FocusModeAnimations::kFocusMode, nullptr);
}

class HorizontalTabGroupViewBrowserTest : public InProcessBrowserTest {
 public:
  HorizontalTabGroupViewBrowserTest()
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED)) {
    feature_list_.InitWithFeatures(
        {tabs::kTabStripUnification, features::kTabGroupsFocusing,
         features::kNonGroupFocus},
        {});
  }

 protected:
  RootTabCollectionNode* root_node() {
    auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
    return base_region_view ? base_region_view->root_node_for_testing()
                            : nullptr;
  }

  TabStripModel* GetTabStripModel() { return browser()->GetTabStripModel(); }

  void AppendTab() {
    chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), /*index=*/-1,
                     /*foreground=*/true);
  }

  void ResetAnimationMode() { animation_mode_reset_.reset(); }

  TabStripView* tab_strip_view() {
    return views::AsViewClass<TabStripView>(
        views::AsViewClass<BaseTabStripRegionView>(
            BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view())
            ->GetTabStripView());
  }

  TabGroupView* SetUpTrailingGroup(int ungrouped_tabs,
                                   std::optional<int> window_width = {}) {
    while (GetTabStripModel()->count() < ungrouped_tabs + 2) {
      AppendTab();
    }
    GetTabStripModel()->ActivateTabAt(0);
    tab_groups::TabGroupId group_id =
        GetTabStripModel()->AddToNewGroup({ungrouped_tabs, ungrouped_tabs + 1});
    auto* widget = tab_strip_view()->GetWidget();
    if (window_width.has_value()) {
      gfx::Rect bounds = widget->GetWindowBoundsInScreen();
      bounds.set_width(*window_width);
      widget->SetBounds(bounds);
    }
    widget->LayoutRootViewIfNecessary();
    views::View* group_header = BrowserView::GetBrowserViewForBrowser(browser())
                                    ->tab_strip_view()
                                    ->GetTabGroupAnchorView(group_id);
    return group_header
               ? views::AsViewClass<TabGroupView>(group_header->parent())
               : nullptr;
  }

  void ToggleCollapse(TabGroupView* group_view,
                      bool expected_collapsed,
                      ToggleTabGroupCollapsedStateOrigin origin =
                          ToggleTabGroupCollapsedStateOrigin::kMouse) {
    group_view->ToggleCollapsedState(origin);
    EXPECT_EQ(group_view->IsCollapsed(), expected_collapsed);
    tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();
  }

  void ExpectTrailingPadding(TabGroupView* group_view) {
    const int expected_padding = TabGroupStyle::GetTrailingGroupHeaderPadding();
    EXPECT_EQ(tab_strip_view()->GetUnpinnedTabsContainer()->width() -
                  group_view->bounds().right(),
              expected_padding);
    const int expected_ntb_spacing =
        expected_padding - TabStyle::Get()->GetBottomExtensionWidth() +
        GetLayoutConstant(LayoutConstant::kTabStripPadding) +
        GetLayoutConstant(LayoutConstant::kNewTabButtonLeadingMargin);
    EXPECT_EQ(BrowserElementsViews::From(browser())
                      ->GetViewAs<views::View>(kNewTabButtonElementId)
                      ->GetBoundsInScreen()
                      .x() -
                  group_view->group_header()->GetBoundsInScreen().right(),
              expected_ntb_spacing);
  }

  struct ScopedCondensedFullscreen {
    ScopedCondensedFullscreen() = default;
    ScopedCondensedFullscreen(ScopedCondensedFullscreen&&) = default;
    ~ScopedCondensedFullscreen() {}
#if BUILDFLAG(IS_CHROMEOS)
    // Keeps TopContainerView visible in ChromeOS immersive fullscreen.
    std::unique_ptr<ImmersiveRevealedLock> revealed_lock;
#endif
  };

  void EnableCustomChromeFrameIfNeeded() {
#if BUILDFLAG(IS_LINUX)
    // System titlebars on Linux hide custom frame chrome and make the frame
    // condensed even when restored.
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        prefs::kUseCustomChromeFrame, true);
#endif
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
  }

  [[nodiscard]] ScopedCondensedFullscreen EnterCondensedFullscreen(
      views::View* view_in_tab_strip) {
    BrowserWindowFullscreenController::From(browser())
        ->set_should_hide_ui_for_fullscreen_for_testing(false);
    ui_test_utils::ToggleFullscreenModeAndWait(browser());
    ScopedCondensedFullscreen scope;
#if BUILDFLAG(IS_CHROMEOS)
    scope.revealed_lock =
        ImmersiveModeController::From(browser())->GetRevealedLock(
            ImmersiveModeController::ANIMATE_REVEAL_NO);
#endif
    // Flush layout on both BrowserView and the tab strip's current widget
    // (on macOS immersive fullscreen the tab strip moves to an overlay widget).
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));
    views::test::RunScheduledLayout(view_in_tab_strip->GetWidget());
    return scope;
  }

  static gfx::Point ConvertHeaderPoint(TabGroupHeaderView* header_view,
                                       views::View* target,
                                       int x_in_header,
                                       int y_in_group) {
    gfx::Point pt(x_in_header, y_in_group - header_view->y());
    views::View::ConvertPointToTarget(header_view, target, &pt);
    return pt;
  }

  static void ExpectHeaderHitAndCaption(
      TabGroupHeaderView* header_view,
      BaseTabStripRegionView* region_view,
      int x_in_header,
      int y_in_group,
      bool expect_hit,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(testing::Message()
                 << location.ToString() << " x_in_header=" << x_in_header
                 << " y_in_group=" << y_in_group
                 << " expect_hit=" << expect_hit);
    views::Widget* const widget = header_view->GetWidget();
    const gfx::Point in_region =
        ConvertHeaderPoint(header_view, region_view, x_in_header, y_in_group);
    const gfx::Point in_root = ConvertHeaderPoint(
        header_view, widget->GetRootView(), x_in_header, y_in_group);
    EXPECT_EQ(region_view->IsPositionInWindowCaption(in_region), !expect_hit);
    if (expect_hit) {
      EXPECT_EQ(widget->GetRootView()->GetEventHandlerForPoint(in_root),
                header_view);
    } else {
      EXPECT_NE(widget->GetRootView()->GetEventHandlerForPoint(in_root),
                header_view);
    }
  }

  static void ClickInRoot(views::Widget* widget, const gfx::Point& point) {
    ui::MouseEvent press(ui::EventType::kMousePressed, point, point,
                         ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    widget->OnMouseEvent(&press);
    ui::MouseEvent release(ui::EventType::kMouseReleased, point, point,
                           ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                           ui::EF_LEFT_MOUSE_BUTTON);
    widget->OnMouseEvent(&release);
  }

  void VerifyFocusAnimationLeadingHitMargin() {
    TabGroupView* const group_view = SetUpTrailingGroup(/*ungrouped_tabs=*/1);
    ASSERT_NE(group_view, nullptr);
    const tab_groups::TabGroupId group_id = group_view->GetTabGroup().id();
    GetTabStripModel()->ChangeTabGroupVisuals(
        group_id,
        tab_groups::TabGroupVisualData(u"Focus",
                                       tab_groups::TabGroupColorId::kGreen),
        false);
    EnableCustomChromeFrameIfNeeded();

    BrowserView* const browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    auto* const region_view = views::AsViewClass<BaseTabStripRegionView>(
        browser_view->tab_strip_view());
    TabGroupHeaderView* const header_view = group_view->group_header();
    TabGroupUnfocusButton* const unfocus_button =
        group_view->unfocus_header_for_testing();
    ASSERT_NE(region_view, nullptr);
    ASSERT_NE(header_view, nullptr);
    ASSERT_NE(unfocus_button, nullptr);

    ResetAnimationMode();
    auto enable_rich_animations =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
    gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
        gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
    auto animation_container = base::MakeRefCounted<gfx::AnimationContainer>();
    BrowserAnimationController* const anim_controller =
        BrowserAnimationController::From(browser());
    anim_controller->SetAnimationContainerForTesting(
        FocusModeAnimations::kFocusMode, animation_container.get());
    base::ScopedClosureRunner clear_animation_container(base::BindOnce(
        &BrowserAnimationController::SetAnimationContainerForTesting,
        base::Unretained(anim_controller), FocusModeAnimations::kFocusMode,
        nullptr));

    GetTabStripModel()->EnterFocusMode(group_id);
    gfx::AnimationContainerTestApi test_api(animation_container.get());
    views::test::RunScheduledLayout(browser_view);

    const bool is_rtl = base::i18n::IsRTL();
    const int full_margin = TabGroupStyle::GetHeaderHorizontalHitMargin();
    const int focused_gap = TabGroupStyle::GetFocusedHeadersGap();
    const int bottom_y = group_view->height() - 1;
    views::Widget* const widget = header_view->GetWidget();
    auto leading_edge_x = [header_view, is_rtl](int margin) {
      return is_rtl ? header_view->width() + margin - 1 : -margin;
    };
    auto unfocus_trailing_x = [unfocus_button, is_rtl]() {
      return is_rtl ? 0 : unfocus_button->width() - 1;
    };

    // At animation start, the Unfocus button is visible at width 0, so the
    // header keeps the full leading hit margin rather than shrinking to 2 DIP.
    ASSERT_TRUE(unfocus_button->GetVisible());
    ASSERT_EQ(unfocus_button->width(), 0);
    EXPECT_EQ(group_view->GetLeadingHitMargin(), full_margin);
    ExpectHeaderHitAndCaption(header_view, region_view,
                              leading_edge_x(full_margin), bottom_y,
                              /*expect_hit=*/true);

    // Step through early animation frames so both the 0-gap and partial-gap
    // (<2 DIP) states are verified without stealing hits from unfocus_button.
    bool observed_zero_gap = false;
    bool observed_partial_gap = false;
    for (int i = 0;
         i < 60 &&
         anim_controller->IsAnimating(FocusModeAnimations::kFocusMode) &&
         !(observed_zero_gap && observed_partial_gap);
         ++i) {
      test_api.IncrementTime(base::Milliseconds(5));
      views::test::RunScheduledLayout(browser_view);
      const int laid_out_gap =
          header_view->x() - unfocus_button->bounds().right();
      if (unfocus_button->width() <= 0 || laid_out_gap >= focused_gap) {
        continue;
      }
      SCOPED_TRACE(testing::Message()
                   << "step=" << i
                   << " unfocus_width=" << unfocus_button->width()
                   << " laid_out_gap=" << laid_out_gap << " is_rtl=" << is_rtl);
      EXPECT_EQ(group_view->GetLeadingHitMargin(), laid_out_gap);

      gfx::Point unfocus_trailing_in_root(unfocus_trailing_x(),
                                          bottom_y - unfocus_button->y());
      views::View::ConvertPointToTarget(unfocus_button, widget->GetRootView(),
                                        &unfocus_trailing_in_root);
      EXPECT_EQ(widget->GetRootView()->GetEventHandlerForPoint(
                    unfocus_trailing_in_root),
                unfocus_button);
      if (laid_out_gap == 0) {
        observed_zero_gap = true;
      } else {
        observed_partial_gap = true;
        ExpectHeaderHitAndCaption(header_view, region_view,
                                  leading_edge_x(laid_out_gap), bottom_y,
                                  /*expect_hit=*/true);
      }
    }
    ASSERT_TRUE(observed_zero_gap);
    ASSERT_TRUE(observed_partial_gap);

    // Once the animation settles, the leading hit margin matches the resting
    // focus-mode gap.
    test_api.IncrementTime(
        anim_controller->GetMotionDuration(FocusModeAnimations::kFocusMode));
    views::test::RunScheduledLayout(browser_view);
    EXPECT_FALSE(anim_controller->IsAnimating(FocusModeAnimations::kFocusMode));
    EXPECT_EQ(group_view->GetLeadingHitMargin(), focused_gap);
    ExpectHeaderHitAndCaption(header_view, region_view,
                              leading_edge_x(focused_gap), bottom_y,
                              /*expect_hit=*/true);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      animation_mode_reset_;
};

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       UnboundedLayoutQueryDoesNotClearAvailableSpace) {
  AppendTab();
  AppendTab();
  tab_groups::TabGroupId group_id = GetTabStripModel()->AddToNewGroup({1, 2});

  auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  ASSERT_NE(base_region_view, nullptr);

  auto* tab_strip_view =
      views::AsViewClass<TabStripView>(base_region_view->GetTabStripView());
  ASSERT_NE(tab_strip_view, nullptr);

  auto* unpinned_container = tab_strip_view->GetUnpinnedTabsContainer();
  ASSERT_NE(unpinned_container, nullptr);

  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);

  // Perform a standard layout pass so bounded available space is established.
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  const views::SizeBounds original_available_size =
      tab_strip_view->GetAvailableSize(
          tab_strip_view->unpinned_tabs_scroll_view());
  ASSERT_TRUE(original_available_size.width().is_bounded());
  EXPECT_GT(original_available_size.width().value(), 0);

  const int original_group_target_width =
      GetTabStripViewTargetBounds(group_view).width();
  EXPECT_GT(original_group_target_width, 0);

  // Perform unconstrained layout measurement queries on TabStripView and
  // UnpinnedTabContainerView.
  tab_strip_view->GetPreferredSize(views::SizeBounds());
  unpinned_container->GetPreferredSize(views::SizeBounds());

  // Verify that unbounded size queries did not clear or overwrite the bounded
  // available space or group target width.
  const views::SizeBounds available_size = tab_strip_view->GetAvailableSize(
      tab_strip_view->unpinned_tabs_scroll_view());
  EXPECT_EQ(available_size.width(), original_available_size.width());

  EXPECT_EQ(GetTabStripViewTargetBounds(group_view).width(),
            original_group_target_width);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       ZeroSizedLayoutQueryDoesNotClearAvailableSpace) {
  AppendTab();
  AppendTab();
  tab_groups::TabGroupId group_id = GetTabStripModel()->AddToNewGroup({1, 2});

  auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  auto* tab_strip_view =
      views::AsViewClass<TabStripView>(base_region_view->GetTabStripView());
  auto* unpinned_container = tab_strip_view->GetUnpinnedTabsContainer();
  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());

  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  const views::SizeBounds original_available_size =
      tab_strip_view->GetAvailableSize(
          tab_strip_view->unpinned_tabs_scroll_view());
  ASSERT_TRUE(original_available_size.width().is_bounded());
  const int original_group_target_width =
      GetTabStripViewTargetBounds(group_view).width();
  ASSERT_GT(original_available_size.width().value(), 0);
  ASSERT_GT(original_group_target_width, 0);

  // Perform zero-sized layout measurement queries on TabStripView and
  // UnpinnedTabContainerView (e.g. minimum size calculations).
  tab_strip_view->GetMinimumSize();
  tab_strip_view->GetPreferredSize(views::SizeBounds(0, 0));
  unpinned_container->GetMinimumSize();
  unpinned_container->GetPreferredSize(views::SizeBounds(0, 0));

  const views::SizeBounds available_size = tab_strip_view->GetAvailableSize(
      tab_strip_view->unpinned_tabs_scroll_view());
  EXPECT_EQ(available_size.width(), original_available_size.width());
  EXPECT_EQ(GetTabStripViewTargetBounds(group_view).width(),
            original_group_target_width);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       UncollapsingGroupInHorizontalStripRestoresTabWidths) {
  AppendTab();
  AppendTab();
  AppendTab();
  tab_groups::TabGroupId group_id = GetTabStripModel()->AddToNewGroup({2, 3});
  GetTabStripModel()->ActivateTabAt(0);

  auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  ASSERT_NE(base_region_view, nullptr);

  auto* tab_strip_view =
      views::AsViewClass<TabStripView>(base_region_view->GetTabStripView());
  ASSERT_NE(tab_strip_view, nullptr);

  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);

  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  // Collapse the group.
  group_view->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return group_view->IsCollapsed(); }));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  // Uncollapse the group.
  group_view->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !group_view->IsCollapsed(); }));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  // Tabs within the group should be restored to the same width as ungrouped
  // tabs, allowing a 1px difference for proportional space allocation.
  auto* unpinned_node =
      root_node()->GetChildNodeOfType(TabCollectionNode::Type::UNPINNED);
  ASSERT_NE(unpinned_node, nullptr);
  ASSERT_GE(unpinned_node->children().size(), 2u);
  auto* ungrouped_tab_node = unpinned_node->children()[1].get();
  auto* grouped_tab_node = group_node->children()[0].get();

  auto* ungrouped_tab_view =
      views::AsViewClass<TabView>(ungrouped_tab_node->view());
  auto* grouped_tab_view =
      views::AsViewClass<TabView>(grouped_tab_node->view());
  ASSERT_NE(ungrouped_tab_view, nullptr);
  ASSERT_NE(grouped_tab_view, nullptr);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    RunScheduledLayouts();
    return std::abs(grouped_tab_view->width() - ungrouped_tab_view->width()) <=
           1;
  }));
  EXPECT_GT(grouped_tab_view->width(), 50);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       HeaderBoundsAndSizingMatchesLegacy) {
  AppendTab();
  AppendTab();
  tab_groups::TabGroupId group_id = GetTabStripModel()->AddToNewGroup({1, 2});

  auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  ASSERT_NE(base_region_view, nullptr);

  auto* tab_strip_view =
      views::AsViewClass<TabStripView>(base_region_view->GetTabStripView());
  ASSERT_NE(tab_strip_view, nullptr);

  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);

  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  auto* header_view = group_view->group_header();
  ASSERT_NE(header_view, nullptr);

  // Unnamed group header height and width should match legacy header size
  // (20x20).
  EXPECT_EQ(header_view->bounds().height(), TabGroupStyle::GetHeaderHeight());
  EXPECT_EQ(header_view->bounds().width(), TabGroupStyle::GetHeaderHeight());
  // Header should be vertically centered.
  EXPECT_EQ(header_view->bounds().y(), TabGroupStyle::GetHeaderOffset().y());

  // Set a title.
  GetTabStripModel()->ChangeTabGroupVisuals(
      group_id,
      tab_groups::TabGroupVisualData(u"Group Title",
                                     tab_groups::TabGroupColorId::kBlue),
      false);
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  // Named group header height should remain 20 DIPs, vertically centered,
  // and width should expand to fit the label.
  EXPECT_EQ(header_view->bounds().height(), TabGroupStyle::GetHeaderHeight());
  EXPECT_GT(header_view->bounds().width(), TabGroupStyle::GetHeaderHeight());
  EXPECT_EQ(header_view->bounds().y(), TabGroupStyle::GetHeaderOffset().y());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       FocusedHeaderBoundsAndLabelHeight) {
  AppendTab();
  AppendTab();
  const tab_groups::TabGroupId group_id =
      GetTabStripModel()->AddToNewGroup({1, 2});
  GetTabStripModel()->ChangeTabGroupVisuals(
      group_id,
      tab_groups::TabGroupVisualData(u"Sprint Planning gyQp",
                                     tab_groups::TabGroupColorId::kBlue),
      false);

  ASSERT_NE(tab_strip_view(), nullptr);
  TabCollectionNode* group_node =
      root_node()->GetNodeForHandle(GetTabStripModel()
                                        ->group_model()
                                        ->GetTabGroup(group_id)
                                        ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  TabGroupView* group_view =
      views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  TabGroupHeaderView* header_view = group_view->group_header();
  ASSERT_NE(header_view, nullptr);

  GetTabStripModel()->EnterFocusMode(group_id);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();

  const int focused_height =
      TabGroupStyle::GetHeaderHeight(/*in_focused_state=*/true);
  EXPECT_EQ(header_view->bounds().height(), focused_height);
  EXPECT_EQ(header_view->bounds().y(),
            TabGroupStyle::GetHeaderOffset(focused_height).y());
  EXPECT_EQ(header_view->GetInteriorMargin(), gfx::Insets::TLBR(0, 12, 0, 10));
  EXPECT_EQ(header_view->title_label_for_testing()->y(), 0);
  EXPECT_EQ(header_view->title_label_for_testing()->height(), focused_height);

  GetTabStripModel()->ExitFocusMode();
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();

  const int unfocused_height =
      TabGroupStyle::GetHeaderHeight(/*in_focused_state=*/false);
  EXPECT_EQ(header_view->bounds().height(), unfocused_height);
  EXPECT_EQ(header_view->title_label_for_testing()->y(), 0);
  EXPECT_EQ(header_view->title_label_for_testing()->height(), unfocused_height);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       PaddingBetweenCollapsedHeadersMatchesLegacy) {
  // Tabs layout:
  // Tab 0: ungrouped (keeps active tab outside collapsed groups)
  // Tab 1, 2: Group 1
  // Tab 3, 4: Group 2
  AppendTab();
  AppendTab();
  AppendTab();
  AppendTab();
  GetTabStripModel()->ActivateTabAt(0);

  tab_groups::TabGroupId group_id1 = GetTabStripModel()->AddToNewGroup({1, 2});
  tab_groups::TabGroupId group_id2 = GetTabStripModel()->AddToNewGroup({3, 4});

  auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  ASSERT_NE(base_region_view, nullptr);

  auto* tab_strip_view =
      views::AsViewClass<TabStripView>(base_region_view->GetTabStripView());
  ASSERT_NE(tab_strip_view, nullptr);

  auto* group_node1 =
      root_node()->GetNodeForHandle(GetTabStripModel()
                                        ->group_model()
                                        ->GetTabGroup(group_id1)
                                        ->GetCollectionHandle());
  ASSERT_NE(group_node1, nullptr);
  auto* group_view1 = views::AsViewClass<TabGroupView>(group_node1->view());
  ASSERT_NE(group_view1, nullptr);

  auto* group_node2 =
      root_node()->GetNodeForHandle(GetTabStripModel()
                                        ->group_model()
                                        ->GetTabGroup(group_id2)
                                        ->GetCollectionHandle());
  ASSERT_NE(group_node2, nullptr);
  auto* group_view2 = views::AsViewClass<TabGroupView>(group_node2->view());
  ASSERT_NE(group_view2, nullptr);

  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  // Collapse both groups.
  group_view1->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  group_view2->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return group_view1->IsCollapsed() && group_view2->IsCollapsed();
  }));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  const int expected_padding =
      TabGroupStyle::GetPaddingBetweenCollapsedHeaders();
  EXPECT_EQ(expected_padding, 14);

  // Verify padding between group views.
  EXPECT_EQ(group_view2->bounds().x() - group_view1->bounds().right(),
            expected_padding);

  // Verify visual padding between header views in screen coordinates.
  auto* header_view1 = group_view1->group_header();
  auto* header_view2 = group_view2->group_header();
  ASSERT_NE(header_view1, nullptr);
  ASSERT_NE(header_view2, nullptr);
  EXPECT_EQ(header_view2->GetBoundsInScreen().x() -
                header_view1->GetBoundsInScreen().right(),
            expected_padding);

  // When group 2 is uncollapsed, its leading child is still header 2, so the
  // padding between header chips should remain 14 DIPs.
  group_view2->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !group_view2->IsCollapsed(); }));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_EQ(group_view2->bounds().x() - group_view1->bounds().right(),
            expected_padding);
  EXPECT_EQ(header_view2->GetBoundsInScreen().x() -
                header_view1->GetBoundsInScreen().right(),
            expected_padding);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       FirstGroupHeaderPaddingWithPinnedTab) {
  // Tabs layout:
  // Tab 0: Pinned tab
  // Tab 1, 2: Group 1
  AppendTab();
  AppendTab();
  GetTabStripModel()->SetTabPinned(0, true);
  tab_groups::TabGroupId group_id = GetTabStripModel()->AddToNewGroup({1, 2});

  auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  ASSERT_NE(base_region_view, nullptr);

  auto* tab_strip_view =
      views::AsViewClass<TabStripView>(base_region_view->GetTabStripView());
  ASSERT_NE(tab_strip_view, nullptr);

  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);

  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  // In the unpinned container, group view is the first child and starts at
  // TabGroupStyle::GetLeadingGroupHeaderPadding().
  EXPECT_EQ(group_view->bounds().x(),
            TabGroupStyle::GetLeadingGroupHeaderPadding());

  auto* pinned_node =
      root_node()->GetChildNodeOfType(TabCollectionNode::Type::PINNED);
  ASSERT_NE(pinned_node, nullptr);
  ASSERT_GE(pinned_node->children().size(), 1u);
  auto* pinned_tab_view =
      views::AsViewClass<TabView>(pinned_node->children()[0]->view());
  ASSERT_NE(pinned_tab_view, nullptr);

  auto* header_view = group_view->group_header();
  ASSERT_NE(header_view, nullptr);

  // Visually, the header overlaps the pinned tab by
  // TabGroupStyle::GetOverlapAdjustment() (2 DIPs).
  const int header_overlap = TabGroupStyle::GetOverlapAdjustment();
  EXPECT_EQ(pinned_tab_view->GetBoundsInScreen().right() -
                header_view->GetBoundsInScreen().x(),
            header_overlap);
}

IN_PROC_BROWSER_TEST_F(
    HorizontalTabGroupViewBrowserTest,
    GroupLineRemainsVisibleAndShrinksDuringCollapseAnimation) {
  ResetAnimationMode();
  auto animation_mode_reset = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode duration_scale_mode(
      gfx::ScopedAnimationDurationScaleMode::SLOW_DURATION);

  AppendTab();
  AppendTab();
  GetTabStripModel()->AddToNewGroup({1, 2});
  GetTabStripModel()->ActivateTabAt(0);

  auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  ASSERT_NE(base_region_view, nullptr);
  auto* controller = base_region_view->GetTabStripCollectionController();
  ASSERT_NE(controller, nullptr);
  auto* widget = base_region_view->GetWidget();

  controller->animation_coordinator().AnimationEnded(nullptr);
  widget->LayoutRootViewIfNecessary();

  auto* group_node = root_node()
                         ->GetChildNodeOfType(TabCollectionNode::Type::UNPINNED)
                         ->GetChildNodeOfType(TabCollectionNode::Type::GROUP);
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  auto* last_grouped_tab = group_node->children()[1]->view();

  const int expanded_width = group_view->width();
  const int header_width = group_view->group_header()->width();
  ASSERT_GT(expanded_width, header_width);
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  EXPECT_EQ(group_view->group_line()->width(), expanded_width);

  group_view->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(group_view->IsCollapsed());
  EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(group_view));
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  EXPECT_EQ(group_view->group_line()->width(), group_view->width());

  gfx::SlideAnimation half_progress(nullptr);
  half_progress.Reset(0.5);
  controller->animation_coordinator().AnimationProgressed(&half_progress);
  widget->LayoutRootViewIfNecessary();
  EXPECT_LT(group_view->width(), expanded_width);
  EXPECT_GT(group_view->width(), header_width);
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  EXPECT_NEAR(group_view->group_line()->width(), group_view->width(), 1);
  EXPECT_LE(last_grouped_tab->bounds().right(), group_view->width() + 1);

  controller->animation_coordinator().AnimationEnded(nullptr);
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(group_view->width(), header_width);
  EXPECT_FALSE(group_view->group_line()->GetVisible());
  EXPECT_FALSE(last_grouped_tab->GetVisible());

  // Expanding by activating a grouped tab starts that active tab at 0 width;
  // group_line must stay visible without painting an overline arch past
  // header_width.
  GetTabStripModel()->ActivateTabAt(1);
  widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(group_view->IsCollapsed());
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  EXPECT_EQ(group_view->group_line()->width(), group_view->width());
  gfx::Canvas canvas(gfx::Size(expanded_width, group_view->height()), 1.0f,
                     false);
  group_view->group_line()->OnPaint(&canvas);
  EXPECT_EQ(canvas.GetBitmap().getColor(header_width + 2, 1),
            SK_ColorTRANSPARENT);

  controller->animation_coordinator().AnimationProgressed(&half_progress);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  EXPECT_NEAR(group_view->group_line()->width(), group_view->width(), 1);

  controller->animation_coordinator().AnimationEnded(nullptr);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  EXPECT_EQ(group_view->group_line()->width(), expanded_width);
}

IN_PROC_BROWSER_TEST_F(
    HorizontalTabGroupViewBrowserTest,
    CollapsedTrailingGroupHeaderHasPaddingBeforeNewTabButton) {
  auto* group_view = SetUpTrailingGroup(/*ungrouped_tabs=*/1);
  auto* unpinned_container = tab_strip_view()->GetUnpinnedTabsContainer();
  ASSERT_NE(group_view, nullptr);
  ASSERT_FALSE(group_view->IsCollapsed());
  EXPECT_EQ(unpinned_container->width(), group_view->bounds().right());

  ToggleCollapse(group_view, /*expected_collapsed=*/true);

  ExpectTrailingPadding(group_view);

  ToggleCollapse(group_view, /*expected_collapsed=*/false);

  EXPECT_EQ(unpinned_container->width(), group_view->bounds().right());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       CollapsingConstrainedGroupMaintainsPrecedingTabWidths) {
  auto* group_view =
      SetUpTrailingGroup(/*ungrouped_tabs=*/5, /*window_width=*/800);
  auto* unpinned_node =
      root_node()->GetChildNodeOfType(TabCollectionNode::Type::UNPINNED);
  ASSERT_NE(group_view, nullptr);
  auto* first_tab_view =
      views::AsViewClass<TabView>(unpinned_node->children().at(0)->view());
  EXPECT_LT(first_tab_view->width(),
            TabStyle::Get()->GetStandardWidth(/*is_split=*/false));
  ASSERT_FALSE(tab_strip_view()
                   ->unpinned_tabs_scroll_view()
                   ->GetDrawOverflowIndicator());
  const int tab_width_before = first_tab_view->width();
  const int group_x_before = group_view->bounds().x();

  ToggleCollapse(group_view, /*expected_collapsed=*/true);

  EXPECT_EQ(first_tab_view->width(), tab_width_before);
  EXPECT_EQ(group_view->bounds().x(), group_x_before);
  ExpectTrailingPadding(group_view);

  ToggleCollapse(group_view, /*expected_collapsed=*/false);
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), /*index=*/-1,
                   /*foreground=*/false);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();
  const int non_trailing_tab_width = first_tab_view->width();
  const int non_trailing_group_x = group_view->bounds().x();

  ToggleCollapse(group_view, /*expected_collapsed=*/true);

  EXPECT_EQ(first_tab_view->width(), non_trailing_tab_width);
  EXPECT_EQ(group_view->bounds().x(), non_trailing_group_x);
}

IN_PROC_BROWSER_TEST_F(
    HorizontalTabGroupViewBrowserTest,
    ClosingTabsBeforeCollapsedTrailingGroupPreservesPadding) {
  auto* group_view =
      SetUpTrailingGroup(/*ungrouped_tabs=*/5, /*window_width=*/800);
  auto* unpinned_node =
      root_node()->GetChildNodeOfType(TabCollectionNode::Type::UNPINNED);
  ASSERT_NE(group_view, nullptr);
  ToggleCollapse(group_view, /*expected_collapsed=*/true,
                 ToggleTabGroupCollapsedStateOrigin::kMenuAction);
  const std::vector<int> expected_widths = {
      unpinned_node->children().at(0)->view()->width(),
      unpinned_node->children().at(2)->view()->width(),
      unpinned_node->children().at(3)->view()->width(),
      unpinned_node->children().at(4)->view()->width(),
  };

  root_node()->GetController()->CloseTab(GetTabStripModel()->GetTabAtIndex(1),
                                         CloseTabSource::kFromMouse);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();

  ASSERT_EQ(unpinned_node->children().size(), 5u);
  for (size_t i = 0; i < expected_widths.size(); ++i) {
    EXPECT_EQ(unpinned_node->children().at(i)->view()->width(),
              expected_widths[i]);
  }
  ExpectTrailingPadding(group_view);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       TabAfterGroupIsTargetableInOverlapRegion) {
  // Tabs layout:
  // Tab 0, 1: Group (with Tab 1 active so the group has highest Z-order)
  // Tab 2: Ungrouped tab immediately after the group
  AppendTab();
  AppendTab();
  tab_groups::TabGroupId group_id = GetTabStripModel()->AddToNewGroup({0, 1});
  GetTabStripModel()->ActivateTabAt(1);

  auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  auto* tab_strip_view =
      views::AsViewClass<TabStripView>(base_region_view->GetTabStripView());
  auto* unpinned_container = tab_strip_view->GetUnpinnedTabsContainer();

  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_EQ(group_node->children().size(), 2u);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());

  auto* unpinned_node =
      root_node()->GetChildNodeOfType(TabCollectionNode::Type::UNPINNED);
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  auto* ungrouped_tab_view =
      views::AsViewClass<TabView>(unpinned_node->children()[1]->view());
  auto* last_grouped_tab_view =
      views::AsViewClass<TabView>(group_node->children()[1]->view());

  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  gfx::RectF last_grouped_tab_hit_bounds = gfx::SkRectToRectF(
      last_grouped_tab_view->tab_styling()
          ->GetPath(TabStyle::PathType::kHitTest, /*scale=*/1.0f,
                    {.render_units = TabStyle::RenderUnits::kDips})
          .getBounds());
  views::View::ConvertRectToTarget(last_grouped_tab_view, unpinned_container,
                                   &last_grouped_tab_hit_bounds);
  const int hit_threshold_x =
      gfx::ToEnclosingRect(last_grouped_tab_hit_bounds).right();

  // A point 1 DIP past `last_grouped_tab_view`'s right hit-test edge still
  // lies inside `group_view->bounds()` and inside `ungrouped_tab_view`'s
  // hit-test mask, so it should target `ungrouped_tab_view`.
  const gfx::Point point_in_trailing_overlap(hit_threshold_x + 1,
                                             group_view->height() / 2);
  ASSERT_TRUE(group_view->bounds().Contains(point_in_trailing_overlap));
  EXPECT_EQ(
      unpinned_container->GetEventHandlerForPoint(point_in_trailing_overlap),
      ungrouped_tab_view);

  // A point 1 DIP inside `last_grouped_tab_view`'s right hit-test edge should
  // still target `last_grouped_tab_view`.
  const gfx::Point point_in_last_grouped_tab(hit_threshold_x - 1,
                                             group_view->height() / 2);
  EXPECT_EQ(
      unpinned_container->GetEventHandlerForPoint(point_in_last_grouped_tab),
      last_grouped_tab_view);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       FocusingMouseCollapsedGroupInClosingMode) {
  TabGroupView* const group_view =
      SetUpTrailingGroup(/*ungrouped_tabs=*/5, /*window_width=*/800);
  ASSERT_NE(group_view, nullptr);
  const tab_groups::TabGroupId group_id = group_view->GetTabGroup().id();

  ToggleCollapse(group_view, /*expected_collapsed=*/true,
                 ToggleTabGroupCollapsedStateOrigin::kMouse);
  HorizontalTabClosingHelper* const closing_helper =
      root_node()->GetController()->tab_closing_helper();
  ASSERT_NE(closing_helper, nullptr);
  ASSERT_TRUE(closing_helper->in_tab_close());

  GetTabStripModel()->EnterFocusMode(group_id);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_EQ(GetTabStripModel()->GetFocusedGroup(), group_id);
  EXPECT_FALSE(group_view->IsCollapsed());
  EXPECT_FALSE(closing_helper->in_tab_close());
  EXPECT_TRUE(group_view->unfocus_header()->GetVisible());
  EXPECT_LE(group_view->GetMinimumSize().width(),
            group_view->GetCrossoverWidth());
  EXPECT_LE(group_view->GetCrossoverWidth(),
            group_view->GetPreferredSize(views::SizeBounds()).width());
}

IN_PROC_BROWSER_TEST_F(
    HorizontalTabGroupViewBrowserTest,
    CachedGroupSizesRemainConsistentDuringSelectionChangeNotification) {
  TabGroupView* const group_view =
      SetUpTrailingGroup(/*ungrouped_tabs=*/5, /*window_width=*/800);
  ASSERT_NE(group_view, nullptr);
  const tab_groups::TabGroupId group_id = group_view->GetTabGroup().id();
  views::Widget* const widget = tab_strip_view()->GetWidget();

  // Keep active tab 5 inside `group_id` while also selecting ungrouped tab 0 so
  // `EnterFocusMode()` deselects tab 0 (`selection_changed() == true`,
  // `active_tab_changed() == false`), invalidating `UnpinnedTabContainerView`
  // before `OnTabGroupFocusChanged()` invalidates `group_view`.
  ui::ListSelectionModel initial_selection;
  initial_selection.AddIndexToSelection(0);
  initial_selection.AddIndexToSelection(5);
  initial_selection.set_active(5);
  initial_selection.set_anchor(5);
  GetTabStripModel()->SetSelectionFromModel(std::move(initial_selection));
  widget->LayoutRootViewIfNecessary();
  ASSERT_EQ(GetTabStripModel()->active_index(), 5);
  ASSERT_FALSE(group_view->unfocus_header()->GetVisible());

  struct SelectionObserver : public TabStripModelObserver {
    SelectionObserver(views::Widget* widget,
                      TabGroupView* group_view,
                      tab_groups::TabGroupId group_id)
        : widget_(widget), group_view_(group_view), group_id_(group_id) {}

    void OnTabStripModelChanged(
        TabStripModel* tab_strip_model,
        const TabStripModelChange& change,
        const TabStripSelectionChange& selection) override {
      if (!selection.selection_changed()) {
        return;
      }
      observed_selection_change = true;
      EXPECT_EQ(tab_strip_model->GetFocusedGroup(), group_id_);
      observed_min = group_view_->GetMinimumSize().width();
      observed_crossover = group_view_->GetCrossoverWidth();
      observed_pref =
          group_view_->GetPreferredSize(views::SizeBounds()).width();
      EXPECT_LE(observed_min, observed_crossover);
      EXPECT_LE(observed_crossover, observed_pref);
      widget_->LayoutRootViewIfNecessary();
    }

    raw_ptr<views::Widget> widget_;
    raw_ptr<TabGroupView> group_view_;
    tab_groups::TabGroupId group_id_;
    bool observed_selection_change = false;
    int observed_min = 0;
    int observed_crossover = 0;
    int observed_pref = 0;
  };

  SelectionObserver observer(widget, group_view, group_id);
  GetTabStripModel()->AddObserver(&observer);
  GetTabStripModel()->EnterFocusMode(group_id);
  GetTabStripModel()->RemoveObserver(&observer);
  ASSERT_TRUE(observer.observed_selection_change);

  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(group_view->unfocus_header()->GetVisible());
  const int focused_min = group_view->GetMinimumSize().width();
  const int focused_crossover = group_view->GetCrossoverWidth();
  const int focused_pref =
      group_view->GetPreferredSize(views::SizeBounds()).width();
  EXPECT_GT(focused_min, observer.observed_min);
  EXPECT_GT(focused_crossover, observer.observed_crossover);
  EXPECT_GT(focused_pref, observer.observed_pref);
  EXPECT_LE(focused_min, focused_crossover);
  EXPECT_LE(focused_crossover, focused_pref);

  GetTabStripModel()->ExitFocusMode();
  widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(group_view->unfocus_header()->GetVisible());
  EXPECT_EQ(group_view->GetMinimumSize().width(), observer.observed_min);
  EXPECT_EQ(group_view->GetCrossoverWidth(), observer.observed_crossover);
  EXPECT_EQ(group_view->GetPreferredSize(views::SizeBounds()).width(),
            observer.observed_pref);
}

// Adding multiple tabs to a new group in RTL animates them smoothly leftward in
// RTL visual order (tab 0 stays to the right of tab 1) without reversing or
// crossing over.
IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       AddingTabsToNewGroupAnimatesInRTLOrder) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);

  AppendTab();
  AppendTab();
  views::Widget* const widget = tab_strip_view()->GetWidget();
  widget->LayoutRootViewIfNecessary();

  TabCollectionNode* const unpinned =
      root_node()->GetChildNodeOfType(TabCollectionNode::Type::UNPINNED);
  ASSERT_NE(unpinned, nullptr);
  ASSERT_GE(unpinned->children().size(), 3u);

  views::View* const tab0_view = unpinned->children()[0]->view();
  views::View* const tab1_view = unpinned->children()[1]->view();
  const int initial_tab0_x = tab0_view->GetBoundsInScreen().x();
  const int initial_tab1_x = tab1_view->GetBoundsInScreen().x();
  ASSERT_GT(initial_tab0_x, initial_tab1_x);

  ResetAnimationMode();
  auto animation_mode_reset = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  GetTabStripModel()->AddToNewGroup({0, 1});
  widget->LayoutRootViewIfNecessary();

  auto* const controller = root_node()->GetController();
  ASSERT_NE(controller, nullptr);
  EXPECT_TRUE(controller->animation_coordinator().IsAnimating());
  EXPECT_EQ(tab0_view->GetBoundsInScreen().x(), initial_tab0_x);
  EXPECT_EQ(tab1_view->GetBoundsInScreen().x(), initial_tab1_x);

  int prev_tab0_x = initial_tab0_x;
  int prev_tab1_x = initial_tab1_x;
  gfx::SlideAnimation progress(nullptr);
  for (double value : {0.25, 0.5, 0.75}) {
    progress.Reset(value);
    controller->animation_coordinator().AnimationProgressed(&progress);
    widget->LayoutRootViewIfNecessary();

    const int curr_tab0_x = tab0_view->GetBoundsInScreen().x();
    const int curr_tab1_x = tab1_view->GetBoundsInScreen().x();
    EXPECT_GT(curr_tab0_x, curr_tab1_x) << "at progress " << value;
    EXPECT_LE(curr_tab0_x, prev_tab0_x) << "at progress " << value;
    EXPECT_LE(curr_tab1_x, prev_tab1_x) << "at progress " << value;
    prev_tab0_x = curr_tab0_x;
    prev_tab1_x = curr_tab1_x;
  }

  controller->animation_coordinator().AnimationEnded(nullptr);
  widget->LayoutRootViewIfNecessary();
  EXPECT_GT(tab0_view->GetBoundsInScreen().x(),
            tab1_view->GetBoundsInScreen().x());
  EXPECT_LT(tab0_view->GetBoundsInScreen().x(), initial_tab0_x);
  EXPECT_LT(tab1_view->GetBoundsInScreen().x(), initial_tab1_x);
}

IN_PROC_BROWSER_TEST_F(
    VerticalTabGroupViewBrowserTest,
    FocusModeExitKeepsUnfocusButtonVisibleOnStartNotification) {
  DisableFocusAnimations();
  TabGroupView* group_view = nullptr;
  bool observed_exit_start = false;

  // Subscribe before creating `group_view` so this callback runs right after
  // `UnpinnedTabContainerView::OnFocusAnimationUpdated()` on `kStarted`.
  base::CallbackListSubscription sub =
      BrowserAnimationController::From(browser())->Subscribe(
          FocusModeAnimations::kFocusMode,
          base::BindRepeating(
              [](TabGroupView** group_view_ptr, bool* observed_exit_start,
                 TabStripModel* model, const BrowserAnimationController*,
                 BrowserAnimationUpdate status) {
                if (status == BrowserAnimationUpdate::kStarted &&
                    *group_view_ptr && !model->GetFocusedGroup().has_value()) {
                  *observed_exit_start = true;
                  EXPECT_TRUE((*group_view_ptr)->ShouldShowUnfocusButton());
                }
              },
              &group_view, &observed_exit_start,
              browser()->GetTabStripModel()));

  const tab_groups::TabGroupId group_id = CreateActiveTabGroup();
  group_view = GetTabGroupView(group_id);
  ASSERT_NE(group_view, nullptr);

  browser()->GetTabStripModel()->EnterFocusMode(group_id);
  RunScheduledLayouts();
  FinishFocusMotion();
  ASSERT_TRUE(group_view->unfocus_header()->GetVisible());

  EnableFocusAnimations();
  browser()->GetTabStripModel()->ExitFocusMode();
  RunScheduledLayouts();

  EXPECT_TRUE(observed_exit_start);
  FinishFocusMotion();
  EXPECT_FALSE(group_view->unfocus_header()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(VerticalTabGroupViewBrowserTest,
                       FocusModeInterruptedSwitchSettlesOutgoingGroupCleanly) {
  DisableFocusAnimations();
  AppendTab();
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_a = model->AddToNewGroup({1});
  const tab_groups::TabGroupId group_b = model->AddToNewGroup({2});
  const tab_groups::TabGroupId group_c = model->AddToNewGroup({3});
  TabGroupView* const group_view_a = GetTabGroupView(group_a);
  TabGroupView* const group_view_b = GetTabGroupView(group_b);
  TabGroupView* const group_view_c = GetTabGroupView(group_c);
  ASSERT_NE(group_view_a, nullptr);
  ASSERT_NE(group_view_b, nullptr);
  ASSERT_NE(group_view_c, nullptr);

  model->EnterFocusMode(group_a);
  RunScheduledLayouts();
  FinishFocusMotion();

  EnableFocusAnimations();
  // Interrupting `group_a -> group_b` mid-switch by switching again to
  // `group_c` settles `group_view_a` immediately without starting a secondary
  // layout animation.
  model->EnterFocusMode(group_b);
  AdvanceFocusMotion(base::Milliseconds(25));
  ASSERT_TRUE(group_view_a->unfocus_header()->GetVisible());
  ASSERT_NE(group_view_a->GetFocusSwitchSlideOffset(), 0);

  model->EnterFocusMode(group_c);
  RunScheduledLayouts();
  EXPECT_FALSE(group_view_a->unfocus_header()->GetVisible());
  EXPECT_EQ(group_view_a->GetFocusSwitchSlideOffset(), 0);
  EXPECT_FALSE(IsAnyTabLayoutAnimating());

  // Interrupting `group_b -> group_c` mid-switch with `ExitFocusMode` settles
  // `group_view_b` immediately without starting a secondary layout animation.
  AdvanceFocusMotion(base::Milliseconds(25));
  ASSERT_TRUE(group_view_b->unfocus_header()->GetVisible());
  ASSERT_NE(group_view_b->GetFocusSwitchSlideOffset(), 0);

  model->ExitFocusMode();
  RunScheduledLayouts();
  EXPECT_FALSE(group_view_b->unfocus_header()->GetVisible());
  EXPECT_EQ(group_view_b->GetFocusSwitchSlideOffset(), 0);
  EXPECT_FALSE(IsAnyTabLayoutAnimating());

  FinishFocusMotion();
  EXPECT_FALSE(group_view_c->unfocus_header()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       SeparatorBetweenCollapsedTabGroups) {
  // Tabs layout:
  // Tab 0: ungrouped (active)
  // Tab 1, 2: Group 1
  // Tab 3, 4: Group 2
  // Tab 5: ungrouped
  AppendTab();
  AppendTab();
  AppendTab();
  AppendTab();
  AppendTab();
  GetTabStripModel()->ActivateTabAt(0);

  tab_groups::TabGroupId group_id1 = GetTabStripModel()->AddToNewGroup({1, 2});
  tab_groups::TabGroupId group_id2 = GetTabStripModel()->AddToNewGroup({3, 4});

  auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  ASSERT_NE(base_region_view, nullptr);

  auto* tab_strip_view =
      views::AsViewClass<TabStripView>(base_region_view->GetTabStripView());
  ASSERT_NE(tab_strip_view, nullptr);

  auto* unpinned_container = tab_strip_view->GetUnpinnedTabsContainer();
  ASSERT_NE(unpinned_container, nullptr);

  auto* group_node1 =
      root_node()->GetNodeForHandle(GetTabStripModel()
                                        ->group_model()
                                        ->GetTabGroup(group_id1)
                                        ->GetCollectionHandle());
  ASSERT_NE(group_node1, nullptr);
  auto* group_view1 = views::AsViewClass<TabGroupView>(group_node1->view());
  ASSERT_NE(group_view1, nullptr);

  auto* group_node2 =
      root_node()->GetNodeForHandle(GetTabStripModel()
                                        ->group_model()
                                        ->GetTabGroup(group_id2)
                                        ->GetCollectionHandle());
  ASSERT_NE(group_node2, nullptr);
  auto* group_view2 = views::AsViewClass<TabGroupView>(group_node2->view());
  ASSERT_NE(group_view2, nullptr);

  auto* header_view1 = group_view1->group_header();
  ASSERT_NE(header_view1, nullptr);
  const int padding = TabGroupStyle::GetLeadingGroupHeaderPadding();

  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  // When both groups are expanded, neither group shows a trailing separator.
  EXPECT_EQ(group_view1->GetSeparatorOpacities().right, 0.0f);
  EXPECT_EQ(group_view2->GetSeparatorOpacities().right, 0.0f);

  // Collapse both groups.
  group_view1->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  group_view2->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return group_view1->IsCollapsed() && group_view2->IsCollapsed();
  }));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  auto* tab5 = views::AsViewClass<TabView>(
      root_node()
          ->GetNodeForHandle(GetTabStripModel()->GetTabAtIndex(5)->GetHandle())
          ->view());
  ASSERT_NE(tab5, nullptr);

  // Both groups are collapsed -> both show their trailing separator.
  ResetTabHoverState(tab5);
  EXPECT_EQ(group_view1->GetSeparatorOpacities().right, 1.0f);
  EXPECT_EQ(group_view2->GetSeparatorOpacities().right, 1.0f);

  // The tab following Group 2 must not paint a leading separator on top of the
  // one painted by Group 2's header.
  EXPECT_EQ(tab5->tab_styling()->GetSeparatorOpacitiesForTesting().left, 0.0f);

  // The separators are painted by the parent container, so the group view
  // keeps clipping its children to its bounds.
  EXPECT_TRUE(group_view1->clip_path().isEmpty());

  // When the tab following Group 2 is active it has a visible background, so
  // Group 2's header doesn't paint a separator next to it. Group 1 is followed
  // by Group 2's header, so it is unaffected.
  GetTabStripModel()->ActivateTabAt(5);
  EXPECT_EQ(group_view1->GetSeparatorOpacities().right, 1.0f);
  EXPECT_EQ(group_view2->GetSeparatorOpacities().right, 0.0f);
  GetTabStripModel()->ActivateTabAt(0);
  EXPECT_EQ(group_view2->GetSeparatorOpacities().right, 1.0f);

  // Verify the container paints Group 1's trailing separator next to where its
  // header is drawn, past the group's trailing edge.
  gfx::Canvas canvas(unpinned_container->size(), 1.0f, false);
  unpinned_container->OnPaint(&canvas);
  gfx::Point header_origin;
  views::View::ConvertPointToTarget(header_view1, unpinned_container,
                                    &header_origin);
  const gfx::Rect reference_bounds(header_origin.x() - padding, 0,
                                   header_view1->width() + 2 * padding,
                                   TabStyle::Get()->GetStandardHeight());
  gfx::RectF separator_bounds =
      HorizontalTabStyleViews::GetSeparatorBounds(reference_bounds, 1.0f,
                                                  /*stroke_thickness=*/0)
          .trailing;
  separator_bounds.Offset(reference_bounds.OffsetFromOrigin());
  EXPECT_GT(separator_bounds.x(), group_view1->GetMirroredBounds().right());
  EXPECT_NE(canvas.GetBitmap().getColor(separator_bounds.CenterPoint().x(),
                                        separator_bounds.CenterPoint().y()),
            SK_ColorTRANSPARENT);

  // When Group 2 is expanded, Group 1 is still collapsed so its trailing
  // separator remains visible, while Group 2 no longer shows one.
  group_view2->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !group_view2->IsCollapsed(); }));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_EQ(group_view1->GetSeparatorOpacities().right, 1.0f);
  EXPECT_EQ(group_view2->GetSeparatorOpacities().right, 0.0f);

  // A group in focus mode is shown expanded, so its header doesn't paint a
  // separator.
  GetTabStripModel()->EnterFocusMode(group_id1);
  EXPECT_EQ(group_view1->GetSeparatorOpacities().right, 0.0f);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       SeparatorFollowsMirroredHeaderInRTL) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);

  // Tabs layout:
  // Tab 0: ungrouped (active)
  // Tab 1, 2: Group
  AppendTab();
  AppendTab();
  GetTabStripModel()->ActivateTabAt(0);
  tab_groups::TabGroupId group_id = GetTabStripModel()->AddToNewGroup({1, 2});

  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  auto* header_view = group_view->group_header();
  ASSERT_NE(header_view, nullptr);

  group_view->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return group_view->IsCollapsed(); }));
  group_view->GetWidget()->LayoutRootViewIfNecessary();

  // In RTL, the trailing separator is on the physical left.
  const TabStyle::SeparatorOpacities opacities =
      group_view->GetSeparatorOpacities();
  EXPECT_EQ(opacities.left, 1.0f);
  EXPECT_EQ(opacities.right, 0.0f);

  // Make the group wider than its header, as it is e.g. while the collapse
  // animation runs. The header stays at logical x = 0, which is drawn on the
  // physical right of the group in RTL.
  const int padding = TabGroupStyle::GetLeadingGroupHeaderPadding();
  group_view->SetSize(
      gfx::Size(header_view->width() + 3 * padding, group_view->height()));
  ASSERT_EQ(header_view->x(), 0);
  ASSERT_GT(header_view->GetMirroredX(), 2 * padding);

  UnpinnedTabContainerView* const container =
      views::AsViewClass<UnpinnedTabContainerView>(group_view->parent());
  ASSERT_NE(container, nullptr);
  gfx::Canvas canvas(container->size(), 1.0f, false);
  container->OnPaint(&canvas);

  // The separator must be painted next to where the header is drawn.
  gfx::Point header_origin;
  views::View::ConvertPointToTarget(header_view, container, &header_origin);
  const gfx::Rect reference_bounds(header_origin.x() - padding, 0,
                                   header_view->width() + 2 * padding,
                                   TabStyle::Get()->GetStandardHeight());
  gfx::RectF separator_bounds =
      HorizontalTabStyleViews::GetSeparatorBounds(reference_bounds, 1.0f,
                                                  /*stroke_thickness=*/0)
          .leading;
  separator_bounds.Offset(reference_bounds.OffsetFromOrigin());
  EXPECT_NE(canvas.GetBitmap().getColor(separator_bounds.CenterPoint().x(),
                                        separator_bounds.CenterPoint().y()),
            SK_ColorTRANSPARENT);
}

// The separator following a collapsed group depends on the slot after the
// group, which can change without the group itself changing (e.g. while a tab
// is dragged between two groups), so the container repaints the separators
// whenever it lays out its children.
IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       SeparatorRepaintedOnContainerLayout) {
  // Tabs layout:
  // Tab 0: ungrouped (active)
  // Tab 1: Group
  // Tab 2: ungrouped
  AppendTab();
  AppendTab();
  GetTabStripModel()->ActivateTabAt(0);
  const tab_groups::TabGroupId group_id =
      GetTabStripModel()->AddToNewGroup({1});
  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  UnpinnedTabContainerView* const container =
      tab_strip_view()->GetUnpinnedTabsContainer();
  ASSERT_EQ(group_view->parent(), container);

  ToggleCollapse(group_view, /*expected_collapsed=*/true);
  ResetTabHoverState(
      root_node()
          ->GetNodeForHandle(GetTabStripModel()->GetTabAtIndex(2)->GetHandle())
          ->view());
  ASSERT_EQ(group_view->GetSeparatorOpacities().right, 1.0f);
  const gfx::Rect separator_rect = group_view->ConvertRectToParent(
      group_view->GetSeparatorReferenceBounds());
  // The separator extends past the group's bounds.
  ASSERT_GT(separator_rect.right(), group_view->GetMirroredBounds().right());

  container->TakeScheduledPaintRectForTesting();
  container->InvalidateLayout();
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_TRUE(
      container->TakeScheduledPaintRectForTesting().Contains(separator_rect));

  // Changing the collapsed state repaints the separators too.
  ToggleCollapse(group_view, /*expected_collapsed=*/false);
  EXPECT_EQ(group_view->GetSeparatorOpacities().right, 0.0f);
  EXPECT_TRUE(
      container->TakeScheduledPaintRectForTesting().Contains(separator_rect));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       CollapsedGroupDragHidesGroupLineAndShowsHighlight) {
  ResetAnimationMode();
  auto enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  AppendTab();
  AppendTab();
  GetTabStripModel()->ActivateTabAt(0);
  const tab_groups::TabGroupId group_id =
      GetTabStripModel()->AddToNewGroup({1, 2});
  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  TabGroupHeaderView* const header_view = group_view->group_header();
  TabGroupHighlightView* const highlight_view = group_view->group_highlight();
  ASSERT_NE(header_view, nullptr);
  ASSERT_NE(highlight_view, nullptr);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();

  AcquireViewLayer(group_view);
  group_view->SetIsGroupDragging(true);
  GetTabStripModel()->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(
                    u"", tab_groups::TabGroupColorId::kGrey, true));
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();

  const int leading_padding = TabGroupStyle::GetLeadingGroupHeaderPadding();
  const int trailing_padding = TabGroupStyle::GetTrailingGroupHeaderPadding();
  EXPECT_FALSE(group_view->group_line()->GetVisible());
  EXPECT_EQ(group_view->group_line()->layer(), nullptr);
  EXPECT_TRUE(highlight_view->GetVisible());
  EXPECT_EQ(highlight_view->bounds(),
            gfx::Rect(-leading_padding, 0,
                      header_view->width() + leading_padding + trailing_padding,
                      TabStyle::Get()->GetStandardHeight()));
  ASSERT_NE(group_view->layer(), nullptr);
  ASSERT_NE(highlight_view->layer(), nullptr);
  ASSERT_NE(header_view->layer(), nullptr);
  const auto& child_layers = group_view->layer()->children();
  auto highlight_it = std::ranges::find(child_layers, highlight_view->layer());
  auto header_it = std::ranges::find(child_layers, header_view->layer());
  ASSERT_NE(highlight_it, child_layers.end());
  ASSERT_NE(header_it, child_layers.end());
  EXPECT_LT(highlight_it, header_it);
  gfx::Canvas canvas(highlight_view->size(), 1.0f, false);
  highlight_view->OnPaint(&canvas);
  EXPECT_EQ(canvas.GetBitmap().getColor(highlight_view->width() / 2,
                                        highlight_view->height() / 2),
            TabStyle::Get()->GetTabBackgroundColor(
                TabStyle::TabSelectionState::kSelected, /*hovered=*/false,
                group_view->GetWidget()->ShouldPaintAsActive(),
                group_view->GetColorProvider()));
  group_view->SetIsGroupDragging(false);
  ReleaseViewLayer(group_view);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       StoppingGroupDragHidesHighlightAndReleasesLayers) {
  AppendTab();
  AppendTab();
  GetTabStripModel()->ActivateTabAt(0);
  const tab_groups::TabGroupId group_id =
      GetTabStripModel()->AddToNewGroup({1, 2});
  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  TabGroupHeaderView* const header_view = group_view->group_header();
  TabGroupHighlightView* const highlight_view = group_view->group_highlight();
  ASSERT_NE(header_view, nullptr);
  ASSERT_NE(highlight_view, nullptr);
  AcquireViewLayer(group_view);
  group_view->SetIsGroupDragging(true);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(highlight_view->GetVisible());

  group_view->SetIsGroupDragging(false);
  ReleaseViewLayer(group_view);

  EXPECT_FALSE(highlight_view->GetVisible());
  EXPECT_EQ(highlight_view->layer(), nullptr);
  EXPECT_EQ(header_view->layer(), nullptr);
  EXPECT_EQ(group_view->group_line()->layer(), nullptr);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       ExpandedGroupDragShowsHighlightSpanningGroup) {
  AppendTab();
  AppendTab();
  GetTabStripModel()->ActivateTabAt(1);
  const tab_groups::TabGroupId group_id =
      GetTabStripModel()->AddToNewGroup({1, 2});
  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();

  AcquireViewLayer(group_view);
  group_view->SetIsGroupDragging(true);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();

  const int leading_padding = TabGroupStyle::GetLeadingGroupHeaderPadding();
  EXPECT_FALSE(group_view->IsCollapsed());
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  EXPECT_TRUE(group_view->group_highlight()->GetVisible());
  EXPECT_EQ(
      group_view->group_highlight()->bounds(),
      gfx::Rect(-leading_padding, 0, group_view->width() + leading_padding,
                TabStyle::Get()->GetStandardHeight()));
  group_view->SetIsGroupDragging(false);
  ReleaseViewLayer(group_view);
}

IN_PROC_BROWSER_TEST_F(
    HorizontalTabGroupViewBrowserTest,
    ClosingDraggedGroupResetsGroupDraggingAndReleasesLayers) {
  AppendTab();
  AppendTab();
  GetTabStripModel()->ActivateTabAt(0);
  const tab_groups::TabGroupId group_id =
      GetTabStripModel()->AddToNewGroup({1, 2});
  auto* group_node = root_node()->GetNodeForHandle(GetTabStripModel()
                                                       ->group_model()
                                                       ->GetTabGroup(group_id)
                                                       ->GetCollectionHandle());
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  TabGroupHeaderView* const header_view = group_view->group_header();
  TabGroupHighlightView* const highlight_view = group_view->group_highlight();
  ASSERT_NE(header_view, nullptr);
  ASSERT_NE(highlight_view, nullptr);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();
  ResetAnimationMode();
  auto enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  AcquireViewLayer(group_view);
  group_view->SetIsGroupDragging(true);
  tab_strip_view()->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(highlight_view->GetVisible());
  ASSERT_NE(highlight_view->layer(), nullptr);
  ASSERT_NE(header_view->layer(), nullptr);

  GetTabStripModel()->RemoveFromGroup({1, 2});

  ASSERT_EQ(group_view->collection_node(), nullptr);
  EXPECT_FALSE(group_view->ShouldShowGroupHighlight());
  EXPECT_FALSE(highlight_view->GetVisible());
  EXPECT_EQ(highlight_view->layer(), nullptr);
  EXPECT_EQ(header_view->layer(), nullptr);
  EXPECT_EQ(group_view->group_line()->layer(), nullptr);
  auto* const unpinned_container = tab_strip_view()->GetUnpinnedTabsContainer();
  auto* const unpinned_layout =
      static_cast<TabCollectionAnimatingLayoutManager*>(
          unpinned_container->GetLayoutManager());
  EXPECT_TRUE(unpinned_layout->is_animating());
  EXPECT_NE(unpinned_layout->GetProposedLayout(unpinned_container->size())
                .GetLayoutFor(group_view),
            nullptr);
  ReleaseViewLayer(group_view);
}

// Verifies that in a restored window the top kTabStripPadding strip above
// TabGroupHeaderView and ungrouped tabs passes through to window caption while
// points below kTabStripPadding hit and toggle the header, and that in
// condensed fullscreen y=0 targets the header for Fitts's law
// (https://crbug.com/584340748).
IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       GroupHeaderVerticalHitTestAndWindowCaption) {
  TabGroupView* const group_view = SetUpTrailingGroup(/*ungrouped_tabs=*/1);
  ASSERT_NE(group_view, nullptr);
  const tab_groups::TabGroupId group_id = group_view->GetTabGroup().id();
  GetTabStripModel()->ChangeTabGroupVisuals(
      group_id,
      tab_groups::TabGroupVisualData(u"Saved",
                                     tab_groups::TabGroupColorId::kBlue),
      false);
  EnableCustomChromeFrameIfNeeded();

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  auto* const region_view = views::AsViewClass<BaseTabStripRegionView>(
      browser_view->tab_strip_view());
  ASSERT_NE(region_view, nullptr);
  BrowserFrameView* const frame_view =
      browser_view->browser_widget()->GetFrameView();
  ASSERT_NE(frame_view, nullptr);
  ASSERT_FALSE(frame_view->IsFrameCondensed());

  TabGroupHeaderView* const header_view = group_view->group_header();
  ASSERT_NE(header_view, nullptr);
  const int tab_strip_padding =
      GetLayoutConstant(LayoutConstant::kTabStripPadding);
  const int bottom_y = group_view->height() - 1;
  const int mid_x = header_view->width() / 2;
  const int margin = TabGroupStyle::GetHeaderHorizontalHitMargin();
  ASSERT_GT(header_view->y(), tab_strip_padding);
  ASSERT_LT(header_view->bounds().bottom(), group_view->height());

  auto* const unpinned_node =
      root_node()->GetChildNodeOfType(TabCollectionNode::Type::UNPINNED);
  ASSERT_NE(unpinned_node, nullptr);
  auto* const ungrouped_tab_view =
      views::AsViewClass<TabView>(unpinned_node->children()[0]->view());
  ASSERT_NE(ungrouped_tab_view, nullptr);
  views::Widget* const widget = header_view->GetWidget();

  // Restored window: top kTabStripPadding over both ungrouped tabs and the
  // group header must report window caption (no dead zone); below it hits the
  // header across its full horizontal margins.
  gfx::Point ungrouped_top_in_region(ungrouped_tab_view->width() / 2, 0);
  views::View::ConvertPointToTarget(ungrouped_tab_view, region_view,
                                    &ungrouped_top_in_region);
  EXPECT_TRUE(region_view->IsPositionInWindowCaption(ungrouped_top_in_region));
  ExpectHeaderHitAndCaption(header_view, region_view, mid_x, 0,
                            /*expect_hit=*/false);
  ExpectHeaderHitAndCaption(header_view, region_view, mid_x,
                            tab_strip_padding - 1, /*expect_hit=*/false);
  ExpectHeaderHitAndCaption(header_view, region_view, mid_x, tab_strip_padding,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view, mid_x, bottom_y,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view, -margin + 1, bottom_y,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view,
                            header_view->width() + margin - 1, bottom_y,
                            /*expect_hit=*/true);
  if (widget->non_client_view()) {
    EXPECT_NE(widget->non_client_view()->NonClientHitTest(ConvertHeaderPoint(
                  header_view, widget->non_client_view(), mid_x, 0)),
              HTCLIENT);
    EXPECT_EQ(
        widget->non_client_view()->NonClientHitTest(ConvertHeaderPoint(
            header_view, widget->non_client_view(), mid_x, tab_strip_padding)),
        HTCLIENT);
    EXPECT_EQ(widget->non_client_view()->NonClientHitTest(ConvertHeaderPoint(
                  header_view, widget->non_client_view(), mid_x, bottom_y)),
              HTCLIENT);
  }

  // Clicking below the chip pill collapses the group.
  ClickInRoot(widget, ConvertHeaderPoint(header_view, widget->GetRootView(),
                                         mid_x, bottom_y));
  views::test::RunScheduledLayout(widget);
  EXPECT_TRUE(group_view->IsCollapsed());

  // Condensed fullscreen: y=0 hits both ungrouped tabs and the group header
  // (including margins), and clicking at y=0 uncollapses the group.
  auto fullscreen_scope = EnterCondensedFullscreen(header_view);
  ASSERT_TRUE(frame_view->IsFrameCondensed());
  // Re-fetch widget after fullscreen because macOS moves the tab strip into a
  // TYPE_POPUP overlay widget that has no NonClientView.
  views::Widget* const fullscreen_widget = header_view->GetWidget();
  gfx::Point condensed_ungrouped_top(ungrouped_tab_view->width() / 2, 0);
  views::View::ConvertPointToTarget(ungrouped_tab_view, region_view,
                                    &condensed_ungrouped_top);
  EXPECT_FALSE(region_view->IsPositionInWindowCaption(condensed_ungrouped_top));
  ExpectHeaderHitAndCaption(header_view, region_view, mid_x, 0,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view, -margin + 1, 0,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view,
                            header_view->width() + margin - 1, 0,
                            /*expect_hit=*/true);
  if (fullscreen_widget->non_client_view()) {
    EXPECT_EQ(
        fullscreen_widget->non_client_view()->NonClientHitTest(
            ConvertHeaderPoint(header_view,
                               fullscreen_widget->non_client_view(), mid_x, 0)),
        HTCLIENT);
  }

  ClickInRoot(fullscreen_widget,
              ConvertHeaderPoint(header_view, fullscreen_widget->GetRootView(),
                                 mid_x, 0));
  EXPECT_FALSE(group_view->IsCollapsed());
}

// Verifies that in a maximized window the top edge (y=0) over and across the
// separator gap between two adjacent collapsed groups stays interactive with no
// caption dead zone, and clicking y=0 expands the group
// (https://crbug.com/584340748).
IN_PROC_BROWSER_TEST_F(
    HorizontalTabGroupViewBrowserTest,
    GroupHeaderHitTestWhenMaximizedAndBetweenCollapsedGroups) {
  AppendTab();
  AppendTab();
  AppendTab();
  AppendTab();
  GetTabStripModel()->ActivateTabAt(0);
  const tab_groups::TabGroupId group_id1 =
      GetTabStripModel()->AddToNewGroup({1, 2});
  const tab_groups::TabGroupId group_id2 =
      GetTabStripModel()->AddToNewGroup({3, 4});
  GetTabStripModel()->ChangeTabGroupVisuals(
      group_id1,
      tab_groups::TabGroupVisualData(u"One", tab_groups::TabGroupColorId::kBlue,
                                     /*is_collapsed=*/true),
      false);
  GetTabStripModel()->ChangeTabGroupVisuals(
      group_id2,
      tab_groups::TabGroupVisualData(u"Two", tab_groups::TabGroupColorId::kRed,
                                     /*is_collapsed=*/true),
      false);
  EnableCustomChromeFrameIfNeeded();

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  auto* const region_view = views::AsViewClass<BaseTabStripRegionView>(
      browser_view->tab_strip_view());
  auto* const group_view1 = views::AsViewClass<TabGroupView>(
      root_node()
          ->GetNodeForHandle(GetTabStripModel()
                                 ->group_model()
                                 ->GetTabGroup(group_id1)
                                 ->GetCollectionHandle())
          ->view());
  auto* const group_view2 = views::AsViewClass<TabGroupView>(
      root_node()
          ->GetNodeForHandle(GetTabStripModel()
                                 ->group_model()
                                 ->GetTabGroup(group_id2)
                                 ->GetCollectionHandle())
          ->view());
  ASSERT_NE(group_view1, nullptr);
  ASSERT_NE(group_view2, nullptr);
  TabGroupHeaderView* const header1 = group_view1->group_header();
  TabGroupHeaderView* const header2 = group_view2->group_header();
  views::Widget* const widget = header1->GetWidget();

  // Maximize so IsFrameCondensed() becomes true.
  widget->Maximize();
  ASSERT_TRUE(ui_test_utils::WaitForMaximized(browser()));
  views::test::RunScheduledLayout(widget);
  ASSERT_TRUE(
      browser_view->browser_widget()->GetFrameView()->IsFrameCondensed());

  // Every DIP across the inter-group separator gap at y=0 must route to one of
  // the two adjacent headers rather than falling through to window caption.
  const int gap = TabGroupStyle::GetPaddingBetweenCollapsedHeaders();
  ASSERT_EQ(group_view2->bounds().x() - group_view1->bounds().right(), gap);
  for (int dx = 0; dx < gap; ++dx) {
    SCOPED_TRACE(dx);
    const gfx::Point gap_in_region =
        ConvertHeaderPoint(header1, region_view, header1->width() + dx, 0);
    const gfx::Point gap_in_root = ConvertHeaderPoint(
        header1, widget->GetRootView(), header1->width() + dx, 0);
    EXPECT_FALSE(region_view->IsPositionInWindowCaption(gap_in_region));
    views::View* const target =
        widget->GetRootView()->GetEventHandlerForPoint(gap_in_root);
    EXPECT_TRUE(target == header1 || target == header2);
  }
  if (widget->non_client_view()) {
    EXPECT_EQ(widget->non_client_view()->NonClientHitTest(ConvertHeaderPoint(
                  header1, widget->non_client_view(), header1->width() / 2, 0)),
              HTCLIENT);
  }

  // Clicking at the top screen edge (y=0) over header1 expands the group.
  ClickInRoot(widget, ConvertHeaderPoint(header1, widget->GetRootView(),
                                         header1->width() / 2, 0));
  EXPECT_FALSE(group_view1->IsCollapsed());
}

// Verifies vertical hit-testing and focus-mode gap bridging for both
// TabGroupUnfocusButton and TabGroupHeaderView in restored and condensed
// fullscreen windows, including top-edge click to exit focus mode
// (https://crbug.com/584340748).
IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       FocusedGroupHeaderAndUnfocusButtonVerticalHitTest) {
  TabGroupView* const group_view = SetUpTrailingGroup(/*ungrouped_tabs=*/1);
  ASSERT_NE(group_view, nullptr);
  const tab_groups::TabGroupId group_id = group_view->GetTabGroup().id();
  GetTabStripModel()->ChangeTabGroupVisuals(
      group_id,
      tab_groups::TabGroupVisualData(u"Focus",
                                     tab_groups::TabGroupColorId::kGreen),
      false);
  GetTabStripModel()->EnterFocusMode(group_id);
  EnableCustomChromeFrameIfNeeded();

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  auto* const region_view = views::AsViewClass<BaseTabStripRegionView>(
      browser_view->tab_strip_view());
  TabGroupHeaderView* const header_view = group_view->group_header();
  TabGroupUnfocusButton* const unfocus_button =
      group_view->unfocus_header_for_testing();
  ASSERT_NE(header_view, nullptr);
  ASSERT_NE(unfocus_button, nullptr);
  ASSERT_TRUE(unfocus_button->GetVisible());
  ASSERT_GT(header_view->x(), unfocus_button->bounds().right());

  const int tab_strip_padding =
      GetLayoutConstant(LayoutConstant::kTabStripPadding);
  const int bottom_y = group_view->height() - 1;
  const int gap_x_in_header = -1;
  views::Widget* const widget = header_view->GetWidget();

  // Restored window: y=0 over the Unfocus button is caption; below the button
  // hits unfocus_button, and the 2 DIP gap between button and header hits
  // header_view.
  gfx::Point unfocus_top_in_region(unfocus_button->width() / 2,
                                   -unfocus_button->y());
  views::View::ConvertPointToTarget(unfocus_button, region_view,
                                    &unfocus_top_in_region);
  gfx::Point unfocus_bottom_in_root(unfocus_button->width() / 2,
                                    bottom_y - unfocus_button->y());
  views::View::ConvertPointToTarget(unfocus_button, widget->GetRootView(),
                                    &unfocus_bottom_in_root);
  EXPECT_TRUE(region_view->IsPositionInWindowCaption(unfocus_top_in_region));
  EXPECT_EQ(
      widget->GetRootView()->GetEventHandlerForPoint(unfocus_bottom_in_root),
      unfocus_button);
  ExpectHeaderHitAndCaption(header_view, region_view, gap_x_in_header,
                            tab_strip_padding, /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view, gap_x_in_header, bottom_y,
                            /*expect_hit=*/true);

  // Condensed fullscreen: y=0 hits unfocus_button and bridges the focus gap to
  // header_view; clicking y=0 over unfocus_button exits focus mode.
  auto fullscreen_scope = EnterCondensedFullscreen(header_view);
  ASSERT_TRUE(
      browser_view->browser_widget()->GetFrameView()->IsFrameCondensed());
  views::Widget* const fullscreen_widget = header_view->GetWidget();
  gfx::Point condensed_unfocus_top_in_region(unfocus_button->width() / 2,
                                             -unfocus_button->y());
  views::View::ConvertPointToTarget(unfocus_button, region_view,
                                    &condensed_unfocus_top_in_region);
  gfx::Point condensed_unfocus_top_in_root(unfocus_button->width() / 2,
                                           -unfocus_button->y());
  views::View::ConvertPointToTarget(unfocus_button,
                                    fullscreen_widget->GetRootView(),
                                    &condensed_unfocus_top_in_root);
  EXPECT_FALSE(
      region_view->IsPositionInWindowCaption(condensed_unfocus_top_in_region));
  EXPECT_EQ(fullscreen_widget->GetRootView()->GetEventHandlerForPoint(
                condensed_unfocus_top_in_root),
            unfocus_button);
  ExpectHeaderHitAndCaption(header_view, region_view, gap_x_in_header, 0,
                            /*expect_hit=*/true);

  ClickInRoot(fullscreen_widget, condensed_unfocus_top_in_root);
  EXPECT_FALSE(group_view->IsGroupFocused());
}

// Verifies that during focus-mode enter animations TabGroupView's leading hit
// margin matches the actual laid-out gap: full horizontal margin while the
// Unfocus button has zero width, and the exact narrow gap (0 and 1 DIP) once
// the button grows so the group header never steals hits from the button's
// trailing edge (https://crbug.com/584340748).
IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       FocusAnimationLeadingHitMarginTracksLaidOutGap) {
  VerifyFocusAnimationLeadingHitMargin();
}

// Verifies the same focus-animation leading hit margin and Unfocus button
// trailing-edge targeting under RTL mirroring (https://crbug.com/584340748).
IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       FocusAnimationLeadingHitMarginTracksLaidOutGapInRTL) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);
  VerifyFocusAnimationLeadingHitMargin();
}

// Verifies that horizontal group header vertical hit-testing, horizontal
// margins, and restored caption pass-through mirror correctly under RTL
// (https://crbug.com/584340748).
IN_PROC_BROWSER_TEST_F(HorizontalTabGroupViewBrowserTest,
                       GroupHeaderVerticalHitTestInRTL) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);
  TabGroupView* const group_view = SetUpTrailingGroup(/*ungrouped_tabs=*/1);
  ASSERT_NE(group_view, nullptr);
  GetTabStripModel()->ChangeTabGroupVisuals(
      group_view->GetTabGroup().id(),
      tab_groups::TabGroupVisualData(u"Saved",
                                     tab_groups::TabGroupColorId::kBlue),
      false);
  EnableCustomChromeFrameIfNeeded();

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  auto* const region_view = views::AsViewClass<BaseTabStripRegionView>(
      browser_view->tab_strip_view());
  ASSERT_NE(region_view, nullptr);
  ASSERT_FALSE(
      browser_view->browser_widget()->GetFrameView()->IsFrameCondensed());

  TabGroupHeaderView* const header_view = group_view->group_header();
  ASSERT_NE(header_view, nullptr);
  ASSERT_GT(header_view->GetMirroredX(), 0);
  const int tab_strip_padding =
      GetLayoutConstant(LayoutConstant::kTabStripPadding);
  const int bottom_y = group_view->height() - 1;
  const int mid_x = header_view->width() / 2;
  const int margin = TabGroupStyle::GetHeaderHorizontalHitMargin();

  // Restored RTL: y=0 is caption; kTabStripPadding..bottom and both mirrored
  // horizontal margins target header_view.
  ExpectHeaderHitAndCaption(header_view, region_view, mid_x, 0,
                            /*expect_hit=*/false);
  ExpectHeaderHitAndCaption(header_view, region_view, mid_x, tab_strip_padding,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view, mid_x, bottom_y,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view, -margin + 1, bottom_y,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view,
                            header_view->width() + margin - 1, bottom_y,
                            /*expect_hit=*/true);

  // Condensed RTL fullscreen: y=0 and both margins hit header_view.
  auto fullscreen_scope = EnterCondensedFullscreen(header_view);
  ASSERT_TRUE(
      browser_view->browser_widget()->GetFrameView()->IsFrameCondensed());
  ExpectHeaderHitAndCaption(header_view, region_view, mid_x, 0,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view, -margin + 1, 0,
                            /*expect_hit=*/true);
  ExpectHeaderHitAndCaption(header_view, region_view,
                            header_view->width() + margin - 1, 0,
                            /*expect_hit=*/true);
}

// TODO(crbug.com/490428062): Create Tests to Verify Focus Order of Tab Group
// Header w/ Editor Bubble Button.
