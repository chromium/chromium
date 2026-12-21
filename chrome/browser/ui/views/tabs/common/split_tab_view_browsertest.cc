// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/split_tab_view.h"

#include "base/check.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_line_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab/tab_close_button.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "chrome/browser/ui/views/test/tab_strip_browser_test_mixin.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/split_tabs/split_update_type.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/compositor/layer.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/paint_info.h"
#include "ui/views/view_utils.h"

namespace {

struct ScopedEnableAnimations {
  gfx::AnimationTestApi::RenderModeResetter rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode{
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION};
};

}  // namespace

class SplitTabViewTestBase
    : public TabStripBrowserTestMixin<InProcessBrowserTest> {
 protected:
  SplitTabView* CreateActivePinnedSplitTab() {
    AppendPinnedTab();
    AppendPinnedTab();
    tab_strip_model()->ActivateTabAt(0);
    tab_strip_model()->AddToNewSplit(
        {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
    FinishAnimationsAndLayout();
    TabCollectionNode* split_node =
        pinned_collection_node()->GetChildNodeOfType(
            TabCollectionNode::Type::SPLIT);
    return split_node ? views::AsViewClass<SplitTabView>(split_node->view())
                      : nullptr;
  }

  SkBitmap PaintView(views::View* view) {
    CHECK(view);
    CHECK(!view->size().IsEmpty());
    CHECK(view->layer() || view->GetMirroredPosition().IsOrigin());
    SkBitmap bitmap;
    {
      ui::CanvasPainter painter(&bitmap, view->size(), 1.0f,
                                SK_ColorTRANSPARENT, true);
      view->Paint(views::PaintInfo::CreateRootPaintInfo(painter.context(),
                                                        view->size()));
    }
    return bitmap;
  }
};

class SplitTabViewTest
    : public SplitTabViewTestBase,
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

IN_PROC_BROWSER_TEST_P(SplitTabViewTest, SplitTabsInGroup_LineViewPaint) {
  // Create a split tab (2 tabs) and an additional tab grouped together.
  AppendSplitTab();
  AppendTab();

  TabStripModel* model = tab_strip_model();
  model->AddToNewGroup({1, 2, 3});

  auto* unpinned_node = unpinned_collection_node();
  auto* group_node =
      unpinned_node->GetChildNodeOfType(TabCollectionNode::Type::GROUP);
  ASSERT_TRUE(group_node);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_TRUE(group_view);
  ASSERT_TRUE(group_view->group_line());

  SkBitmap bitmap;
  const gfx::Size size = group_view->group_line()->size();
  ui::CanvasPainter canvas_painter(&bitmap, size, 1.0f, SK_ColorTRANSPARENT,
                                   false);

  model->ActivateTabAt(1, TabStripUserGestureDetails(
                              TabStripUserGestureDetails::GestureType::kOther));
  RunScheduledLayouts();
  EXPECT_EQ(model->active_index(), 1);
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  group_view->group_line()->Paint(views::PaintInfo::CreateRootPaintInfo(
      canvas_painter.context(), group_view->group_line()->size()));

  model->ActivateTabAt(2, TabStripUserGestureDetails(
                              TabStripUserGestureDetails::GestureType::kOther));
  RunScheduledLayouts();
  EXPECT_EQ(model->active_index(), 2);
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  group_view->group_line()->Paint(views::PaintInfo::CreateRootPaintInfo(
      canvas_painter.context(), group_view->group_line()->size()));

  model->ActivateTabAt(3, TabStripUserGestureDetails(
                              TabStripUserGestureDetails::GestureType::kOther));
  RunScheduledLayouts();
  EXPECT_EQ(model->active_index(), 3);
  EXPECT_TRUE(group_view->group_line()->GetVisible());
  group_view->group_line()->Paint(views::PaintInfo::CreateRootPaintInfo(
      canvas_painter.context(), group_view->group_line()->size()));
}

IN_PROC_BROWSER_TEST_P(SplitTabViewTest, CreateSplitWithCollapsedTabGroup) {
  // Append two tabs that will form the split, then group and collapse the
  // initial tab.
  AppendTab();
  AppendTab();
  tab_strip_model()->AddToNewGroup({0});
  auto* group_node = unpinned_collection_node()->GetChildNodeOfType(
      TabCollectionNode::Type::GROUP);
  ASSERT_TRUE(group_node);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_TRUE(group_view);
  group_view->ToggleCollapsedState(
      ToggleTabGroupCollapsedStateOrigin::kMenuAction);
  RunScheduledLayouts();
  ASSERT_TRUE(group_view->IsCollapsed());

  // Create a split tab from the two ungrouped tabs.
  tab_strip_model()->AddToNewSplit(
      {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  RunScheduledLayouts();

  auto* split_node = unpinned_collection_node()->GetChildNodeOfType(
      TabCollectionNode::Type::SPLIT);
  ASSERT_TRUE(split_node);
  auto* split_view = views::AsViewClass<SplitTabView>(split_node->view());
  ASSERT_TRUE(split_view);
  EXPECT_LE(split_view->GetMinimumSize().width(),
            split_view->GetPreferredSize().width());
}

IN_PROC_BROWSER_TEST_P(SplitTabViewTest,
                       AdjacentTabsTargetableInHorizontalOverlapRegion) {
  if (!is_horizontal()) {
    GTEST_SKIP();
  }

  const auto animation_mode_reset =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  // Tabs layout:
  // Tab 0: Leading unsplit tab
  // Tab 1, 2: Split tab (active so SplitTabView has highest Z-order)
  // Tab 3: Trailing unsplit tab
  AppendSplitTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  RunScheduledLayouts();

  auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 3u);
  auto* unpinned_container =
      views::AsViewClass<UnpinnedTabContainerView>(unpinned_node->view());

  auto* leading_tab =
      views::AsViewClass<TabView>(unpinned_node->children()[0]->view());
  auto* split_view =
      views::AsViewClass<SplitTabView>(unpinned_node->children()[1]->view());
  auto* trailing_tab =
      views::AsViewClass<TabView>(unpinned_node->children()[2]->view());

  split_view->GetWidget()->LayoutRootViewIfNecessary();

  auto* leading_split_tab =
      views::AsViewClass<TabView>(split_view->children()[0]);
  auto* trailing_split_tab =
      views::AsViewClass<TabView>(split_view->children()[1]);

  gfx::RectF leading_hit_bounds = gfx::SkRectToRectF(
      leading_split_tab->tab_styling()
          ->GetPath(TabStyle::PathType::kHitTest, /*scale=*/1.0f,
                    {.render_units = TabStyle::RenderUnits::kDips})
          .getBounds());
  views::View::ConvertRectToTarget(leading_split_tab, unpinned_container,
                                   &leading_hit_bounds);
  const int leading_threshold_x = gfx::ToEnclosingRect(leading_hit_bounds).x();

  gfx::RectF trailing_hit_bounds = gfx::SkRectToRectF(
      trailing_split_tab->tab_styling()
          ->GetPath(TabStyle::PathType::kHitTest, /*scale=*/1.0f,
                    {.render_units = TabStyle::RenderUnits::kDips})
          .getBounds());
  views::View::ConvertRectToTarget(trailing_split_tab, unpinned_container,
                                   &trailing_hit_bounds);
  const int trailing_threshold_x =
      gfx::ToEnclosingRect(trailing_hit_bounds).right();

  // Points 1 DIP outside the leading and trailing hit-test thresholds of the
  // split tabs (still within `split_view->bounds()`) should target the adjacent
  // tabs rather than `split_view`.
  const gfx::Point point_in_leading_overlap(leading_threshold_x - 1,
                                            split_view->height() / 2);
  ASSERT_TRUE(split_view->bounds().Contains(point_in_leading_overlap));
  EXPECT_EQ(
      unpinned_container->GetEventHandlerForPoint(point_in_leading_overlap),
      leading_tab);

  const gfx::Point point_in_trailing_overlap(trailing_threshold_x + 1,
                                             split_view->height() / 2);
  ASSERT_TRUE(split_view->bounds().Contains(point_in_trailing_overlap));
  EXPECT_EQ(
      unpinned_container->GetEventHandlerForPoint(point_in_trailing_overlap),
      trailing_tab);

  // Points 1 DIP inside the left and right split tabs' hit-test thresholds
  // should still target the respective child TabViews.
  const gfx::Point point_in_leading_split_tab(leading_threshold_x + 1,
                                              split_view->height() / 2);
  EXPECT_EQ(
      unpinned_container->GetEventHandlerForPoint(point_in_leading_split_tab),
      leading_split_tab);

  const gfx::Point point_in_trailing_split_tab(trailing_threshold_x - 1,
                                               split_view->height() / 2);
  EXPECT_EQ(
      unpinned_container->GetEventHandlerForPoint(point_in_trailing_split_tab),
      trailing_split_tab);
}

IN_PROC_BROWSER_TEST_P(SplitTabViewTest, HoverSynchronizesAcrossSplitTabs) {
  AppendSplitTab();
  RunScheduledLayouts();

  auto* split_node = unpinned_collection_node()->GetChildNodeOfType(
      TabCollectionNode::Type::SPLIT);
  ASSERT_TRUE(split_node);
  auto* split_view = views::AsViewClass<SplitTabView>(split_node->view());
  ASSERT_TRUE(split_view);
  ASSERT_EQ(split_view->children().size(), 2u);

  auto* tab1 = views::AsViewClass<TabView>(split_view->children()[0]);
  auto* tab2 = views::AsViewClass<TabView>(split_view->children()[1]);
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(tab2);

  EXPECT_FALSE(split_view->IsHovering());
  EXPECT_FALSE(tab1->IsHovering());
  EXPECT_FALSE(tab2->IsHovering());
  EXPECT_FALSE(tab1->IsHoverAnimationActive());
  EXPECT_FALSE(tab2->IsHoverAnimationActive());

  ui::MouseEvent enter_event(ui::EventType::kMouseEntered, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  split_view->OnMouseEntered(enter_event);
  EXPECT_TRUE(split_view->IsHovering());
  EXPECT_TRUE(tab1->IsHovering());
  EXPECT_TRUE(tab2->IsHovering());
  EXPECT_TRUE(tab1->IsHoverAnimationActive());
  EXPECT_TRUE(tab2->IsHoverAnimationActive());

  ui::MouseEvent exit_event(ui::EventType::kMouseExited, gfx::Point(),
                            gfx::Point(), ui::EventTimeForNow(), 0, 0);
  split_view->OnMouseExited(exit_event);
  EXPECT_FALSE(split_view->IsHovering());
  EXPECT_FALSE(tab1->IsHovering());
  EXPECT_FALSE(tab2->IsHovering());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !tab1->IsHoverAnimationActive() && !tab2->IsHoverAnimationActive();
  }));

  // Updating hover directly on a child TabView should synchronize across the
  // entire split.
  tab1->UpdateHovered(true);
  EXPECT_TRUE(split_view->IsHovering());
  EXPECT_TRUE(tab1->IsHovering());
  EXPECT_TRUE(tab2->IsHovering());
  EXPECT_TRUE(tab1->IsHoverAnimationActive());
  EXPECT_TRUE(tab2->IsHoverAnimationActive());

  tab2->UpdateHovered(false);
  EXPECT_FALSE(split_view->IsHovering());
  EXPECT_FALSE(tab1->IsHovering());
  EXPECT_FALSE(tab2->IsHovering());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !tab1->IsHoverAnimationActive() && !tab2->IsHoverAnimationActive();
  }));
}

IN_PROC_BROWSER_TEST_P(SplitTabViewTest,
                       RemoveTabFromSplitReparentsRemainingTab) {
  AppendSplitTab();
  RunScheduledLayouts();

  auto* split_node = unpinned_collection_node()->GetChildNodeOfType(
      TabCollectionNode::Type::SPLIT);
  ASSERT_TRUE(split_node);
  std::optional<split_tabs::SplitTabId> split_id =
      tab_strip_model()->GetSplitForTab(1);
  ASSERT_TRUE(split_id.has_value());

  tab_strip_model()->RemoveSplit(split_id.value());
  RunScheduledLayouts();

  EXPECT_EQ(unpinned_collection_node()->GetChildNodeOfType(
                TabCollectionNode::Type::SPLIT),
            nullptr);
  EXPECT_EQ(tab_strip_model()->count(), 3);
}

IN_PROC_BROWSER_TEST_P(SplitTabViewTest, CreateSplitUKMLogged) {
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder =
      std::make_unique<ukm::TestAutoSetUkmRecorder>();

  // Create two tabs with the first two being split.
  GURL a_url = GURL("https://a.com");
  GURL b_url = GURL("https://b.com");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), a_url));
  AppendTab();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), b_url));
  tab_strip_model()->ActivateTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Ensure UKM is recorded.
  auto entries = ukm_recorder->GetEntriesByName(
      ukm::builders::SplitView_Created::kEntryName);
  EXPECT_EQ(2u, entries.size());
  ukm_recorder->ExpectEntrySourceHasUrl(entries[0], a_url);
  ukm_recorder->ExpectEntrySourceHasUrl(entries[1], b_url);
  EXPECT_EQ(
      *ukm_recorder->GetEntryMetric(
          entries[0], ukm::builders::SplitView_Created::kSplitEventIdName),
      *ukm_recorder->GetEntryMetric(
          entries[1], ukm::builders::SplitView_Created::kSplitEventIdName));
}

IN_PROC_BROWSER_TEST_P(SplitTabViewTest, SwapTabIntoSplitUKMLogged) {
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder =
      std::make_unique<ukm::TestAutoSetUkmRecorder>();

  // Create three tabs with the first two being split.
  GURL a_url = GURL("https://a.com");
  GURL b_url = GURL("https://b.com");
  GURL c_url = GURL("https://c.com");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), a_url));
  AppendTab();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), b_url));
  AppendTab();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), c_url));
  tab_strip_model()->ActivateTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Swap the first tab with the last.
  tab_strip_model()->UpdateTabInSplit(
      tab_strip_model()->GetTabAtIndex(0)->GetHandle(),
      tab_strip_model()->GetTabAtIndex(2)->GetHandle(),
      split_tabs::SplitUpdateType::kSwap);

  // Ensure UKM is recorded.
  auto entries = ukm_recorder->GetEntriesByName(
      ukm::builders::SplitView_Updated::kEntryName);
  EXPECT_EQ(2u, entries.size());
  ukm_recorder->ExpectEntrySourceHasUrl(entries[0], c_url);
  ukm_recorder->ExpectEntrySourceHasUrl(entries[1], b_url);
  EXPECT_EQ(
      *ukm_recorder->GetEntryMetric(
          entries[0], ukm::builders::SplitView_Updated::kSplitEventIdName),
      *ukm_recorder->GetEntryMetric(
          entries[1], ukm::builders::SplitView_Updated::kSplitEventIdName));
}

IN_PROC_BROWSER_TEST_P(SplitTabViewTest, NavigateSplitTabUKMLogged) {
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder =
      std::make_unique<ukm::TestAutoSetUkmRecorder>();

  // Create two tabs with the first two being split.
  GURL a_url = GURL("https://a.com");
  GURL b_url = GURL("https://b.com");
  GURL c_url = GURL("https://c.com");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), a_url));
  AppendTab();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), b_url));
  tab_strip_model()->ActivateTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Navigate the first tab to a new URL.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), c_url));

  // Ensure UKM is recorded.
  auto entries = ukm_recorder->GetEntriesByName(
      ukm::builders::SplitView_Updated::kEntryName);
  EXPECT_EQ(2u, entries.size());
  ukm_recorder->ExpectEntrySourceHasUrl(entries[0], c_url);
  ukm_recorder->ExpectEntrySourceHasUrl(entries[1], b_url);
  EXPECT_EQ(
      *ukm_recorder->GetEntryMetric(
          entries[0], ukm::builders::SplitView_Updated::kSplitEventIdName),
      *ukm_recorder->GetEntryMetric(
          entries[1], ukm::builders::SplitView_Updated::kSplitEventIdName));
}

INSTANTIATE_TEST_SUITE_P(All,
                         SplitTabViewTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

class VerticalSplitTabViewBrowserTest : public SplitTabViewTestBase {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return TabStripOrientation::kVertical;
  }
};

IN_PROC_BROWSER_TEST_F(VerticalSplitTabViewBrowserTest,
                       ProposedLayout_Unbounded) {
  AppendSplitTab();
  auto* split = unpinned_collection_node()
                    ->GetChildNodeOfType(TabCollectionNode::Type::SPLIT)
                    ->view();
  EXPECT_TRUE(views::IsViewClass<SplitTabView>(split));
  SplitTabView* split_tab_view = views::AsViewClass<SplitTabView>(split);

  auto children = split_tab_view->children();
  EXPECT_EQ(children.size(), 2u);
  auto child1 = children[0];
  auto child2 = children[1];

  auto proposed_layout =
      split_tab_view->CalculateProposedLayout(views::SizeBounds());
  auto* child1_layout = proposed_layout.GetLayoutFor(child1);
  auto* child2_layout = proposed_layout.GetLayoutFor(child2);
  // Expect children to be on the same row.
  EXPECT_EQ(child1_layout->bounds.y(), child2_layout->bounds.y());
  // Expect children to be next to each other with set gap.
  EXPECT_EQ(child1_layout->bounds.right() + SplitTabView::kSplitViewGap,
            child2_layout->bounds.x());
  // Expect total width to just hold the two children
  EXPECT_EQ(proposed_layout.host_size.width(), child2_layout->bounds.right());
  EXPECT_EQ(proposed_layout.host_size.width(),
            child1_layout->bounds.width() + SplitTabView::kSplitViewGap +
                child2_layout->bounds.width());
}

IN_PROC_BROWSER_TEST_F(VerticalSplitTabViewBrowserTest,
                       ProposedLayout_LargeBounds) {
  AppendSplitTab();
  auto* split = unpinned_collection_node()
                    ->GetChildNodeOfType(TabCollectionNode::Type::SPLIT)
                    ->view();
  EXPECT_TRUE(views::IsViewClass<SplitTabView>(split));
  SplitTabView* split_tab_view = views::AsViewClass<SplitTabView>(split);

  auto children = split_tab_view->children();
  EXPECT_EQ(children.size(), 2u);
  auto child1 = children[0];
  auto child2 = children[1];

  // Needs to be larger than 2 * kVerticalTabExpandedMinWidth.
  int available_width = 200;
  auto proposed_layout = split_tab_view->CalculateProposedLayout(
      views::SizeBounds(available_width, {}));
  auto* child1_layout = proposed_layout.GetLayoutFor(child1);
  auto* child2_layout = proposed_layout.GetLayoutFor(child2);
  // Expect children to be on the same row.
  EXPECT_EQ(child1_layout->bounds.y(), child2_layout->bounds.y());
  // Expect children to be next to each other with set gap.
  EXPECT_EQ(child1_layout->bounds.right() + SplitTabView::kSplitViewGap,
            child2_layout->bounds.x());
  // Expect total width to just hold the two children.
  EXPECT_EQ(proposed_layout.host_size.width(), child2_layout->bounds.right());
  EXPECT_EQ(proposed_layout.host_size.width(),
            child1_layout->bounds.width() + SplitTabView::kSplitViewGap +
                child2_layout->bounds.width());
  // Expect children to share total width.
  EXPECT_EQ((available_width - SplitTabView::kSplitViewGap) / 2,
            child1_layout->bounds.width());
  EXPECT_EQ((available_width - SplitTabView::kSplitViewGap) / 2,
            child2_layout->bounds.width());
}

IN_PROC_BROWSER_TEST_F(VerticalSplitTabViewBrowserTest,
                       ProposedLayout_LimitedBounds) {
  AppendSplitTab();
  auto* split = unpinned_collection_node()
                    ->GetChildNodeOfType(TabCollectionNode::Type::SPLIT)
                    ->view();
  EXPECT_TRUE(views::IsViewClass<SplitTabView>(split));
  SplitTabView* split_tab_view = views::AsViewClass<SplitTabView>(split);

  auto children = split_tab_view->children();
  EXPECT_EQ(children.size(), 2u);
  auto child1 = children[0];
  auto child2 = children[1];

  // Needs to be smaller than the minimum size of a split view.
  int available_width = 60;
  auto proposed_layout = split_tab_view->CalculateProposedLayout(
      views::SizeBounds(available_width, {}));
  auto* child1_layout = proposed_layout.GetLayoutFor(child1);
  auto* child2_layout = proposed_layout.GetLayoutFor(child2);
  // Expect children to be on different rows.
  EXPECT_NE(child1_layout->bounds.y(), child2_layout->bounds.y());
  // Expect children to be next to each other vertically with set gap.
  EXPECT_EQ(child1_layout->bounds.bottom() + SplitTabView::kSplitViewGap,
            child2_layout->bounds.y());
  // Expect total height to just hold the two children.
  EXPECT_EQ(proposed_layout.host_size.height(), child2_layout->bounds.bottom());
  EXPECT_EQ(proposed_layout.host_size.height(),
            child1_layout->bounds.height() + SplitTabView::kSplitViewGap +
                child2_layout->bounds.height());
  // Expect children to fill width.
  EXPECT_EQ(available_width, child1_layout->bounds.width());
  EXPECT_EQ(available_width, child2_layout->bounds.width());
}

IN_PROC_BROWSER_TEST_F(VerticalSplitTabViewBrowserTest,
                       PinnedSplitTabPaintsMergedBackgroundAndBorder) {
  SplitTabView* split_view = CreateActivePinnedSplitTab();
  ASSERT_TRUE(split_view);
  ASSERT_EQ(split_view->children().size(), 2u);
  auto* tab_0 = views::AsViewClass<TabView>(split_view->children()[0]);
  ASSERT_TRUE(tab_0);
  ASSERT_TRUE(tab_0->IsActive());
  ASSERT_TRUE(tab_0->GetBackgroundColor().has_value());
  const SkColor active_bg = tab_0->GetBackgroundColor().value();

  const SkBitmap tab_0_bitmap = PaintView(tab_0);
  const SkBitmap split_bitmap = PaintView(split_view);

  EXPECT_NE(split_view->GetBorder(), nullptr);
  EXPECT_EQ(tab_0_bitmap.getColor(2, tab_0->height() / 2), SK_ColorTRANSPARENT);
  EXPECT_EQ(
      split_bitmap.getColor(split_view->width() / 2, split_view->height() / 2),
      active_bg);
}

// Closing either the top or bottom tab of a vertically stacked (collapsed)
// split collapses the closing tab vertically upward (`kEndToStart`) while
// preserving its width.
IN_PROC_BROWSER_TEST_F(VerticalSplitTabViewBrowserTest,
                       ClosingStackedSplitTabCollapsesVertically) {
  {
    auto disable_animations = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
    vertical_tab_strip_state_controller()->RequestCollapse(true);
    RunScheduledLayouts();
    ASSERT_TRUE(vertical_tab_strip_state_controller()->IsCollapsed());
  }

  ScopedEnableAnimations enable_animations;
  for (int close_index : {0, 1}) {
    SCOPED_TRACE(close_index);
    AppendTab();
    tab_strip_model()->ActivateTabAt(0);
    tab_strip_model()->AddToNewSplit(
        {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
    FinishAnimationsAndLayout();

    TabCollectionNode* unpinned = unpinned_collection_node();
    ASSERT_EQ(unpinned->children().size(), 1u);
    views::View* top_tab = unpinned->children()[0]->children()[0]->view();
    views::View* bottom_tab = unpinned->children()[0]->children()[1]->view();
    ASSERT_LT(top_tab->y(), bottom_tab->y());

    views::View* closing_tab = close_index == 0 ? top_tab : bottom_tab;
    const gfx::Rect initial_bounds = closing_tab->GetBoundsInScreen();

    tab_strip_model()->CloseWebContentsAt(close_index,
                                          TabCloseTypes::CLOSE_USER_GESTURE);
    ASSERT_TRUE(
        TabCollectionAnimatingLayoutManager::IsViewAnimating(unpinned->view()));
    RunScheduledLayouts();

    gfx::SlideAnimation progress(nullptr);
    int prev_height = initial_bounds.height();
    for (double value : {0.25, 0.5, 0.75}) {
      progress.Reset(value);
      tab_strip_collection_controller()
          ->animation_coordinator()
          .AnimationProgressed(&progress);
      RunScheduledLayouts();

      const gfx::Rect current_bounds = closing_tab->GetBoundsInScreen();
      EXPECT_EQ(current_bounds.x(), initial_bounds.x())
          << "at progress " << value;
      EXPECT_EQ(current_bounds.width(), initial_bounds.width())
          << "at progress " << value;
      EXPECT_EQ(current_bounds.y(), initial_bounds.y())
          << "at progress " << value;
      EXPECT_LT(current_bounds.height(), prev_height)
          << "at progress " << value;
      EXPECT_GT(current_bounds.height(), 0) << "at progress " << value;
      prev_height = current_bounds.height();
    }
    FinishAnimationsAndLayout();
  }
}

IN_PROC_BROWSER_TEST_F(VerticalSplitTabViewBrowserTest,
                       CreatingSplitTabAnimatesFromInitialTabBounds) {
  ScopedEnableAnimations enable_animations;

  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  ASSERT_EQ(unpinned->children().size(), 3u);
  const gfx::Rect initial_tab0_screen =
      unpinned->children()[0]->view()->GetBoundsInScreen();
  const gfx::Rect initial_tab2_screen =
      unpinned->children()[2]->view()->GetBoundsInScreen();
  ASSERT_GT(initial_tab2_screen.y(), initial_tab0_screen.bottom());

  tab_strip_model()->AddToNewSplit(
      {2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  EXPECT_TRUE(
      TabCollectionAnimatingLayoutManager::IsViewAnimating(unpinned->view()));
  auto* split_view =
      views::AsViewClass<SplitTabView>(unpinned->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(split_view));
  ASSERT_EQ(split_view->children().size(), 2u);

  const gfx::Rect target_split_bounds = GetTabStripViewTargetBounds(split_view);
  const gfx::Rect target_tab0_bounds =
      GetTabStripViewTargetBounds(split_view->children()[0]);
  const gfx::Rect target_tab1_bounds =
      GetTabStripViewTargetBounds(split_view->children()[1]);

  RunScheduledLayouts();
  EXPECT_EQ(split_view->children()[0]->GetBoundsInScreen(),
            initial_tab0_screen);
  EXPECT_EQ(split_view->children()[1]->GetBoundsInScreen(),
            initial_tab2_screen);

  FinishAnimationsAndLayout();
  EXPECT_EQ(split_view->bounds(), target_split_bounds);
  EXPECT_EQ(split_view->children()[0]->bounds(), target_tab0_bounds);
  EXPECT_EQ(split_view->children()[1]->bounds(), target_tab1_bounds);
}

IN_PROC_BROWSER_TEST_F(VerticalSplitTabViewBrowserTest,
                       CreatingPinnedSplitTabAnimatesFromInitialTabBounds) {
  ScopedEnableAnimations enable_animations;

  AppendPinnedTab();
  AppendPinnedTab();
  tab_strip_model()->ActivateTabAt(0);
  FinishAnimationsAndLayout();

  TabCollectionNode* pinned = pinned_collection_node();
  ASSERT_EQ(pinned->children().size(), 2u);
  const gfx::Rect initial_tab0_screen =
      pinned->children()[0]->view()->GetBoundsInScreen();
  const gfx::Rect initial_tab1_screen =
      pinned->children()[1]->view()->GetBoundsInScreen();

  tab_strip_model()->AddToNewSplit(
      {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  EXPECT_TRUE(
      TabCollectionAnimatingLayoutManager::IsViewAnimating(pinned->view()));
  auto* split_view =
      views::AsViewClass<SplitTabView>(pinned->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(split_view));
  ASSERT_EQ(split_view->children().size(), 2u);

  const gfx::Rect target_split_bounds = GetTabStripViewTargetBounds(split_view);
  const gfx::Rect target_tab0_bounds =
      GetTabStripViewTargetBounds(split_view->children()[0]);
  const gfx::Rect target_tab1_bounds =
      GetTabStripViewTargetBounds(split_view->children()[1]);

  RunScheduledLayouts();
  EXPECT_EQ(split_view->children()[0]->GetBoundsInScreen(),
            initial_tab0_screen);
  EXPECT_EQ(split_view->children()[1]->GetBoundsInScreen(),
            initial_tab1_screen);

  FinishAnimationsAndLayout();
  EXPECT_EQ(split_view->bounds(), target_split_bounds);
  EXPECT_EQ(split_view->children()[0]->bounds(), target_tab0_bounds);
  EXPECT_EQ(split_view->children()[1]->bounds(), target_tab1_bounds);
}

// Creating a new vertical split tab via `chrome::NewSplitTab` in an expanded
// vertical tab strip animates the new tab horizontally from a zero-width edge
// flush with the existing tab rather than growing vertically on top of it, in
// both LTR and RTL.
IN_PROC_BROWSER_TEST_F(VerticalSplitTabViewBrowserTest,
                       NewSplitTabAnimatesHorizontallyWithoutOverlap) {
  ScopedEnableAnimations enable_animations;

  auto verify_new_split_tab = [&](bool is_rtl) {
    base::i18n::ScopedRTLForTesting rtl_scope(is_rtl);
    AppendTab();
    tab_strip_model()->ActivateTabAt(tab_strip_model()->count() - 1);
    FinishAnimationsAndLayout();

    TabCollectionNode* unpinned = unpinned_collection_node();
    views::View* existing_tab = unpinned->children().back()->view();
    const gfx::Rect initial_existing_screen = existing_tab->GetBoundsInScreen();

    chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                        split_tabs::SplitTabCreatedSource::kTabContextMenu);

    auto* split_view =
        views::AsViewClass<SplitTabView>(unpinned->children().back()->view());
    ASSERT_NE(split_view, nullptr);
    ASSERT_TRUE(
        TabCollectionAnimatingLayoutManager::IsViewAnimating(split_view));
    ASSERT_EQ(split_view->children().size(), 2u);
    views::View* split_existing = split_view->children()[0];
    views::View* split_new = split_view->children()[1];

    RunScheduledLayouts();
    EXPECT_EQ(split_existing->GetBoundsInScreen(), initial_existing_screen);
    EXPECT_EQ(split_new->width(), 0);
    EXPECT_EQ(split_new->height(), initial_existing_screen.height());
    ASSERT_NE(split_new->layer(), nullptr);
    EXPECT_FLOAT_EQ(split_new->layer()->opacity(), 1.0f);

    gfx::SlideAnimation progress(nullptr);
    for (double value : {0.25, 0.5, 0.75}) {
      progress.Reset(value);
      tab_strip_collection_controller()
          ->animation_coordinator()
          .AnimationProgressed(&progress);
      RunScheduledLayouts();

      const gfx::Rect existing_screen = split_existing->GetBoundsInScreen();
      const gfx::Rect new_screen = split_new->GetBoundsInScreen();
      EXPECT_EQ(existing_screen.height(), initial_existing_screen.height())
          << "rtl=" << is_rtl << " progress=" << value;
      EXPECT_EQ(new_screen.height(), initial_existing_screen.height())
          << "rtl=" << is_rtl << " progress=" << value;
      EXPECT_GT(new_screen.width(), 0)
          << "rtl=" << is_rtl << " progress=" << value;
      EXPECT_TRUE(gfx::IntersectRects(existing_screen, new_screen).IsEmpty())
          << "rtl=" << is_rtl << " progress=" << value
          << " existing=" << existing_screen.ToString()
          << " new=" << new_screen.ToString();
    }

    FinishAnimationsAndLayout();
    EXPECT_EQ(split_existing->y(), split_new->y());
    EXPECT_GT(split_new->width(), 0);
  };

  verify_new_split_tab(/*is_rtl=*/false);
  verify_new_split_tab(/*is_rtl=*/true);
}

// Creating a new vertical split tab via `chrome::NewSplitTab` in a collapsed
// (stacked) vertical tab strip keeps the vertical expand animation below the
// existing tab.
IN_PROC_BROWSER_TEST_F(
    VerticalSplitTabViewBrowserTest,
    NewSplitTabInCollapsedVerticalTabStripAnimatesVertically) {
  {
    auto disable_animations = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
    vertical_tab_strip_state_controller()->RequestCollapse(true);
    RunScheduledLayouts();
    ASSERT_TRUE(vertical_tab_strip_state_controller()->IsCollapsed());
  }

  ScopedEnableAnimations enable_animations;

  TabCollectionNode* unpinned = unpinned_collection_node();
  const gfx::Rect initial_tab_screen =
      unpinned->children()[0]->view()->GetBoundsInScreen();

  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view =
      views::AsViewClass<SplitTabView>(unpinned->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  ASSERT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(split_view));
  ASSERT_EQ(split_view->children().size(), 2u);
  views::View* split_existing = split_view->children()[0];
  views::View* split_new = split_view->children()[1];

  RunScheduledLayouts();
  EXPECT_EQ(split_existing->GetBoundsInScreen(), initial_tab_screen);
  EXPECT_EQ(split_new->width(), initial_tab_screen.width());
  EXPECT_EQ(split_new->height(), 0);
  EXPECT_GT(split_new->y(), split_existing->y());

  gfx::SlideAnimation progress(nullptr);
  progress.Reset(0.5);
  tab_strip_collection_controller()
      ->animation_coordinator()
      .AnimationProgressed(&progress);
  RunScheduledLayouts();
  EXPECT_EQ(split_new->width(), initial_tab_screen.width());
  EXPECT_GT(split_new->height(), 0);
  EXPECT_LT(split_new->height(), initial_tab_screen.height());

  FinishAnimationsAndLayout();
  EXPECT_EQ(split_new->height(), initial_tab_screen.height());
  EXPECT_GT(split_new->y(), split_existing->bounds().bottom());
}

// Splitting non-adjacent vertical pinned tabs keeps each split tab painting
// its own background and border until the merge animation completes, avoiding
// painting a merged background/border across intervening pinned tabs.
IN_PROC_BROWSER_TEST_F(
    VerticalSplitTabViewBrowserTest,
    CreatingNonAdjacentPinnedSplitTabPaintsIndividualTabsWhileAnimating) {
  ScopedEnableAnimations enable_animations;

  AppendPinnedTab();
  AppendPinnedTab();
  AppendPinnedTab();
  tab_strip_model()->ActivateTabAt(0);
  FinishAnimationsAndLayout();

  TabCollectionNode* pinned = pinned_collection_node();
  ASSERT_EQ(pinned->children().size(), 3u);
  const gfx::Rect initial_tab0_bounds = pinned->children()[0]->view()->bounds();
  const gfx::Rect initial_tab2_bounds = pinned->children()[2]->view()->bounds();
  ASSERT_GT(initial_tab2_bounds.x(), initial_tab0_bounds.right());

  tab_strip_model()->AddToNewSplit(
      {2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view =
      views::AsViewClass<SplitTabView>(pinned->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  ASSERT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(split_view));
  ASSERT_EQ(split_view->children().size(), 2u);
  auto* tab_0 = views::AsViewClass<TabView>(split_view->children()[0]);
  auto* tab_2 = views::AsViewClass<TabView>(split_view->children()[1]);
  ASSERT_TRUE(tab_0);
  ASSERT_TRUE(tab_2);
  ASSERT_TRUE(tab_0->GetBackgroundColor().has_value());
  const SkColor active_bg = tab_0->GetBackgroundColor().value();

  RunScheduledLayouts();

  // While animating together, `split_view` uses an empty border of matching
  // thickness and omits its merged background so intervening pinned tabs aren't
  // covered and its contents bounds stay steady, while each child tab paints
  // its own background and unsplit corner radius without clipping its border.
  EXPECT_FALSE(split_view->ShouldPaintMergedPinnedBackground());
  ASSERT_NE(split_view->GetBorder(), nullptr);
  EXPECT_EQ(split_view->GetInsets(),
            gfx::Insets(GetLayoutConstant(
                LayoutConstant::kVerticalTabPinnedBorderThickness)));
  EXPECT_NE(tab_0->GetBorder(), nullptr);
  EXPECT_NE(tab_2->GetBorder(), nullptr);
  const gfx::RoundedCornersF unsplit_radii(
      GetLayoutConstant(LayoutConstant::kVerticalTabCornerRadius));
  ASSERT_NE(tab_0->layer(), nullptr);
  ASSERT_NE(tab_2->layer(), nullptr);
  EXPECT_EQ(tab_0->layer()->rounded_corner_radii(), unsplit_radii);
  EXPECT_EQ(tab_2->layer()->rounded_corner_radii(), unsplit_radii);

  const SkBitmap animating_tab0_bitmap = PaintView(tab_0);
  EXPECT_EQ(animating_tab0_bitmap.getColor(2, tab_0->height() / 2), active_bg);

  const SkBitmap animating_split_bitmap = PaintView(split_view);
  const int gap_midpoint_x =
      (tab_0->bounds().right() + tab_2->bounds().x()) / 2;
  EXPECT_EQ(animating_split_bitmap.getColor(gap_midpoint_x, 0),
            SK_ColorTRANSPARENT);
  EXPECT_EQ(
      animating_split_bitmap.getColor(gap_midpoint_x, split_view->height() / 2),
      SK_ColorTRANSPARENT);

  // Once the merge animation ends, `split_view` paints the single merged
  // background and border and `tab_0` defers background painting to it.
  FinishAnimationsAndLayout();
  EXPECT_TRUE(split_view->ShouldPaintMergedPinnedBackground());
  EXPECT_NE(split_view->GetBorder(), nullptr);

  const SkBitmap merged_tab0_bitmap = PaintView(tab_0);
  const SkBitmap merged_split_bitmap = PaintView(split_view);
  EXPECT_EQ(merged_tab0_bitmap.getColor(2, tab_0->height() / 2),
            SK_ColorTRANSPARENT);
  EXPECT_EQ(merged_split_bitmap.getColor(split_view->width() / 2,
                                         split_view->height() / 2),
            active_bg);
}

// Creating a new vertical split from a pinned tab via `chrome::NewSplitTab`
// keeps the single merged pinned background/border intact while animating the
// new tab horizontally without overlapping the existing tab.
IN_PROC_BROWSER_TEST_F(
    VerticalSplitTabViewBrowserTest,
    NewSplitTabOnPinnedTabKeepsMergedBackgroundAndAnimatesHorizontally) {
  ScopedEnableAnimations enable_animations;

  AppendPinnedTab();
  AppendPinnedTab();
  tab_strip_model()->ActivateTabAt(0);
  FinishAnimationsAndLayout();

  TabCollectionNode* pinned = pinned_collection_node();
  ASSERT_EQ(pinned->children().size(), 2u);
  const gfx::Rect initial_tab0_screen =
      pinned->children()[0]->view()->GetBoundsInScreen();

  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view =
      views::AsViewClass<SplitTabView>(pinned->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  ASSERT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(split_view));
  ASSERT_EQ(split_view->children().size(), 2u);
  views::View* split_existing = split_view->children()[0];
  views::View* split_new = split_view->children()[1];

  RunScheduledLayouts();
  EXPECT_TRUE(split_view->ShouldPaintMergedPinnedBackground());
  EXPECT_NE(split_view->GetBorder(), nullptr);
  EXPECT_EQ(split_existing->GetBoundsInScreen(), initial_tab0_screen);
  EXPECT_EQ(split_new->width(), 0);
  EXPECT_EQ(split_new->height(), initial_tab0_screen.height());

  gfx::SlideAnimation progress(nullptr);
  progress.Reset(0.5);
  tab_strip_collection_controller()
      ->animation_coordinator()
      .AnimationProgressed(&progress);
  RunScheduledLayouts();
  EXPECT_TRUE(split_view->ShouldPaintMergedPinnedBackground());
  EXPECT_GT(split_new->width(), 0);
  EXPECT_EQ(split_new->height(), initial_tab0_screen.height());
  EXPECT_TRUE(gfx::IntersectRects(split_existing->GetBoundsInScreen(),
                                  split_new->GetBoundsInScreen())
                  .IsEmpty());

  FinishAnimationsAndLayout();
  EXPECT_TRUE(split_view->ShouldPaintMergedPinnedBackground());
  EXPECT_EQ(split_existing->y(), split_new->y());
}

class HorizontalSplitTabViewBrowserTest : public SplitTabViewTestBase {
 protected:
  void VerifyClosingRightSplitTabTracksSurvivingTab(views::View* container,
                                                    views::View* surviving_tab,
                                                    views::View* closing_tab,
                                                    views::View* trailing_tab) {
    const int tab_overlap = TabStyle::Get()->GetTabOverlap();
    ASSERT_TRUE(
        TabCollectionAnimatingLayoutManager::IsViewAnimating(container));
    const gfx::Rect target_surviving =
        static_cast<TabCollectionAnimatingLayoutManager*>(
            container->GetLayoutManager())
            ->target_layout()
            .GetLayoutFor(surviving_tab)
            ->bounds;

    RunScheduledLayouts();
    gfx::SlideAnimation progress(nullptr);
    for (double value : {0.0, 0.25, 0.5, 0.75, 0.9}) {
      if (value > 0.0) {
        progress.Reset(value);
        tab_strip_collection_controller()
            ->animation_coordinator()
            .AnimationProgressed(&progress);
        RunScheduledLayouts();
      }
      // The closing right tab's leading edge stays joined to the surviving
      // tab's trailing edge (minus overlap) and never overshoots into
      // `trailing_tab`.
      EXPECT_NEAR(closing_tab->bounds().x(),
                  surviving_tab->bounds().right() - tab_overlap, 1)
          << "at progress " << value;
      EXPECT_LE(closing_tab->bounds().x(),
                target_surviving.right() - tab_overlap + 1)
          << "at progress " << value;
      if (trailing_tab) {
        EXPECT_LE(closing_tab->bounds().right(),
                  trailing_tab->bounds().x() + tab_overlap + 1)
            << "at progress " << value;
      }
    }
    FinishAnimationsAndLayout();
  }
};

IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       ProposedLayout_Unbounded) {
  AppendSplitTab();
  auto* split = unpinned_collection_node()
                    ->GetChildNodeOfType(TabCollectionNode::Type::SPLIT)
                    ->view();
  ASSERT_TRUE(views::IsViewClass<SplitTabView>(split));
  SplitTabView* split_tab_view = views::AsViewClass<SplitTabView>(split);

  auto children = split_tab_view->children();
  ASSERT_EQ(children.size(), 2u);
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();

  auto proposed_layout =
      split_tab_view->CalculateProposedLayout(views::SizeBounds());
  auto* child1_layout = proposed_layout.GetLayoutFor(children[0]);
  auto* child2_layout = proposed_layout.GetLayoutFor(children[1]);

  EXPECT_EQ(child1_layout->bounds.y(), child2_layout->bounds.y());
  EXPECT_EQ(child1_layout->bounds.right() - tab_overlap,
            child2_layout->bounds.x());
  EXPECT_EQ(proposed_layout.host_size.width(), child2_layout->bounds.right());
  EXPECT_EQ(proposed_layout.host_size.width(),
            child1_layout->bounds.width() + child2_layout->bounds.width() -
                tab_overlap);
  EXPECT_EQ(proposed_layout.host_size.height(),
            TabStyle::Get()->GetStandardHeight());
}

IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       ProposedLayout_Bounded) {
  AppendSplitTab();
  auto* split = unpinned_collection_node()
                    ->GetChildNodeOfType(TabCollectionNode::Type::SPLIT)
                    ->view();
  ASSERT_TRUE(views::IsViewClass<SplitTabView>(split));
  SplitTabView* split_tab_view = views::AsViewClass<SplitTabView>(split);

  auto children = split_tab_view->children();
  ASSERT_EQ(children.size(), 2u);
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  const int available_width = 200;

  auto proposed_layout = split_tab_view->CalculateProposedLayout(
      views::SizeBounds(available_width, {}));
  auto* child1_layout = proposed_layout.GetLayoutFor(children[0]);
  auto* child2_layout = proposed_layout.GetLayoutFor(children[1]);

  EXPECT_EQ(child1_layout->bounds.y(), child2_layout->bounds.y());
  EXPECT_EQ(child1_layout->bounds.right() - tab_overlap,
            child2_layout->bounds.x());
  EXPECT_EQ(proposed_layout.host_size.width(), available_width);
  EXPECT_EQ(child1_layout->bounds.width() + child2_layout->bounds.width() -
                tab_overlap,
            available_width);
}

IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest, PinnedSplitTabWidth) {
  AppendTab();
  AppendTab();
  tab_strip_model()->SetTabPinned(1, true);
  tab_strip_model()->SetTabPinned(2, true);
  tab_strip_model()->AddToNewSplit(
      {1, 2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  FinishAnimationsAndLayout();

  auto* split = pinned_collection_node()
                    ->GetChildNodeOfType(TabCollectionNode::Type::SPLIT)
                    ->view();
  ASSERT_TRUE(views::IsViewClass<SplitTabView>(split));
  SplitTabView* split_tab_view = views::AsViewClass<SplitTabView>(split);

  const int expected_child_width =
      TabStyle::Get()->GetPinnedWidth(/*is_split=*/true);
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  EXPECT_EQ(split_tab_view->GetPreferredSize().width(),
            2 * expected_child_width - tab_overlap);
  ASSERT_EQ(split_tab_view->children().size(), 2u);
  EXPECT_EQ(split_tab_view->children()[0]->width(), expected_child_width);
  EXPECT_EQ(split_tab_view->children()[1]->width(), expected_child_width);
}

IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       MinimumAndCrossoverWidth) {
  AppendSplitTab();
  RunScheduledLayouts();

  auto* split = unpinned_collection_node()
                    ->GetChildNodeOfType(TabCollectionNode::Type::SPLIT)
                    ->view();
  ASSERT_TRUE(views::IsViewClass<SplitTabView>(split));
  SplitTabView* split_tab_view = views::AsViewClass<SplitTabView>(split);
  ASSERT_EQ(split_tab_view->children().size(), 2u);

  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  const int child_min_width =
      split_tab_view->children()[0]->GetMinimumSize().width();
  EXPECT_EQ(split_tab_view->GetMinimumSize().width(),
            2 * child_min_width - tab_overlap);
  EXPECT_EQ(split_tab_view->GetCrossoverWidth(),
            2 * TabStyle::Get()->GetMinimumActiveWidth(/*is_split=*/true) -
                tab_overlap);
}

// Creating a split tab from two tabs that are far apart animates SplitTabView
// from the combined pre-split bounds of the two tabs toward its target split
// bounds, while each child TabView inside SplitTabView animates from its own
// starting bounds to its final split bounds without clamping its internal
// layout or painting the empty space between the two tabs.
IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       CreatingSplitTabAnimatesFromInitialTabBounds) {
  ScopedEnableAnimations enable_animations;

  for (int i = 0; i < 3; ++i) {
    AppendTab();
  }
  tab_strip_model()->ActivateTabAt(0);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  ASSERT_EQ(unpinned->children().size(), 4u);

  const gfx::Rect initial_tab0_bounds =
      unpinned->children()[0]->view()->bounds();
  const gfx::Rect initial_tab3_bounds =
      unpinned->children()[3]->view()->bounds();
  const int initial_tab3_close_x =
      views::AsViewClass<TabView>(unpinned->children()[3]->view())
          ->close_button_for_testing()
          ->x();
  const gfx::Rect initial_combined_bounds =
      gfx::UnionRects(initial_tab0_bounds, initial_tab3_bounds);
  ASSERT_GT(initial_tab3_bounds.x(), initial_tab0_bounds.right());

  tab_strip_model()->AddToNewSplit(
      {3}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  EXPECT_TRUE(
      TabCollectionAnimatingLayoutManager::IsViewAnimating(unpinned->view()));
  auto* split_view =
      views::AsViewClass<SplitTabView>(unpinned->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(split_view));
  ASSERT_EQ(split_view->children().size(), 2u);
  auto* split_tab_0 = views::AsViewClass<TabView>(split_view->children()[0]);
  auto* split_tab_1 = views::AsViewClass<TabView>(split_view->children()[1]);
  ASSERT_NE(split_tab_0, nullptr);
  ASSERT_NE(split_tab_1, nullptr);

  const gfx::Rect target_split_bounds = GetTabStripViewTargetBounds(split_view);
  EXPECT_LT(target_split_bounds.width(), initial_combined_bounds.width());
  const gfx::Rect target_split_tab_0_bounds =
      GetTabStripViewTargetBounds(split_tab_0);
  const gfx::Rect target_split_tab_1_bounds =
      GetTabStripViewTargetBounds(split_tab_1);

  RunScheduledLayouts();

  EXPECT_EQ(split_view->bounds(), initial_combined_bounds);
  EXPECT_EQ(split_tab_0->bounds(),
            initial_tab0_bounds - initial_combined_bounds.OffsetFromOrigin());
  EXPECT_EQ(split_tab_1->bounds(),
            initial_tab3_bounds - initial_combined_bounds.OffsetFromOrigin());
  EXPECT_LT(split_tab_0->bounds().right(), split_tab_1->bounds().x());

  // Each child tab's internal layout uses its live animating width rather than
  // clamping immediately to the narrower split width.
  EXPECT_GT(split_tab_0->close_button_for_testing()->bounds().right(),
            target_split_tab_0_bounds.width());
  EXPECT_EQ(split_tab_1->close_button_for_testing()->x(), initial_tab3_close_x);

  // The empty space between the two separated child tabs is not painted.
  const SkBitmap split_bitmap = PaintView(split_view);
  const int gap_midpoint_x =
      (split_tab_0->bounds().right() + split_tab_1->bounds().x()) / 2;
  EXPECT_EQ(split_bitmap.getColor(gap_midpoint_x, split_view->height() / 2),
            SK_ColorTRANSPARENT);

  gfx::SlideAnimation progress(nullptr);
  progress.Reset(0.5);
  tab_strip_collection_controller()
      ->animation_coordinator()
      .AnimationProgressed(&progress);
  RunScheduledLayouts();
  EXPECT_GT(split_view->width(), target_split_bounds.width());
  EXPECT_LT(split_view->width(), initial_combined_bounds.width());
  EXPECT_GT(split_tab_0->width(), target_split_tab_0_bounds.width());
  EXPECT_LT(split_tab_0->width(), initial_tab0_bounds.width());
  EXPECT_GT(split_tab_1->x(), target_split_tab_1_bounds.x());
  EXPECT_LT(split_tab_1->x(),
            initial_tab3_bounds.x() - initial_combined_bounds.x());

  FinishAnimationsAndLayout();
  EXPECT_EQ(split_view->bounds(), target_split_bounds);
  EXPECT_EQ(split_tab_0->bounds(), target_split_tab_0_bounds);
  EXPECT_EQ(split_tab_1->bounds(), target_split_tab_1_bounds);
}

// Creating a split from an active grouped tab and a trailing ungrouped tab
// starts both tabs at their exact pre-split screen bounds without teleporting.
IN_PROC_BROWSER_TEST_F(
    HorizontalSplitTabViewBrowserTest,
    CreatingSplitWithGroupedAndTrailingUngroupedTabAnimatesFromInitialBounds) {
  ScopedEnableAnimations enable_animations;

  for (int i = 0; i < 4; ++i) {
    AppendTab();
  }
  TabStripModel* model = tab_strip_model();
  model->AddToNewGroup({1});
  model->ActivateTabAt(1);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  ASSERT_EQ(unpinned->children().size(), 5u);
  const gfx::Rect initial_grouped_screen =
      unpinned->children()[1]->children()[0]->view()->GetBoundsInScreen();
  const gfx::Rect initial_trailing_screen =
      unpinned->children()[4]->view()->GetBoundsInScreen();

  model->AddToNewSplit({4}, {},
                       split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view = views::AsViewClass<SplitTabView>(
      unpinned->children()[1]->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  ASSERT_EQ(split_view->children().size(), 2u);

  RunScheduledLayouts();
  EXPECT_EQ(split_view->children()[0]->GetBoundsInScreen(),
            initial_grouped_screen);
  EXPECT_EQ(split_view->children()[1]->GetBoundsInScreen(),
            initial_trailing_screen);
  FinishAnimationsAndLayout();
}

// Creating a split from an active grouped tab and a leading ungrouped tab
// starts both tabs at their exact pre-split screen bounds while the group
// shifts left and the split animates inside it.
IN_PROC_BROWSER_TEST_F(
    HorizontalSplitTabViewBrowserTest,
    CreatingSplitWithGroupedAndLeadingUngroupedTabAnimatesFromInitialBounds) {
  ScopedEnableAnimations enable_animations;

  for (int i = 0; i < 3; ++i) {
    AppendTab();
  }
  TabStripModel* model = tab_strip_model();
  model->AddToNewGroup({3});
  model->ActivateTabAt(3);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  ASSERT_EQ(unpinned->children().size(), 4u);
  const gfx::Rect initial_leading_screen =
      unpinned->children()[0]->view()->GetBoundsInScreen();
  const gfx::Rect initial_grouped_screen =
      unpinned->children()[3]->children()[0]->view()->GetBoundsInScreen();

  model->AddToNewSplit({0}, {},
                       split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view = views::AsViewClass<SplitTabView>(
      unpinned->children()[2]->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  ASSERT_EQ(split_view->children().size(), 2u);

  RunScheduledLayouts();
  EXPECT_EQ(split_view->children()[0]->GetBoundsInScreen(),
            initial_leading_screen);
  EXPECT_EQ(split_view->children()[1]->GetBoundsInScreen(),
            initial_grouped_screen);
  FinishAnimationsAndLayout();
}

// Creating a split from an active ungrouped tab and a grouped tab (moving the
// grouped tab out of its group into the split in the same turn) starts both
// tabs at their exact pre-split screen bounds without teleporting.
IN_PROC_BROWSER_TEST_F(
    HorizontalSplitTabViewBrowserTest,
    CreatingSplitWithUngroupedAndGroupedTabAnimatesFromInitialBounds) {
  ScopedEnableAnimations enable_animations;

  AppendTab();
  AppendTab();
  TabStripModel* model = tab_strip_model();
  model->AddToNewGroup({2});
  model->ActivateTabAt(1);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  ASSERT_EQ(unpinned->children().size(), 3u);
  const gfx::Rect initial_ungrouped_screen =
      unpinned->children()[1]->view()->GetBoundsInScreen();
  const gfx::Rect initial_grouped_screen =
      unpinned->children()[2]->children()[0]->view()->GetBoundsInScreen();

  model->AddToNewSplit({2}, {},
                       split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view =
      views::AsViewClass<SplitTabView>(unpinned->children().back()->view());
  ASSERT_NE(split_view, nullptr);
  ASSERT_EQ(split_view->children().size(), 2u);

  RunScheduledLayouts();
  EXPECT_EQ(split_view->children()[0]->GetBoundsInScreen(),
            initial_ungrouped_screen);
  EXPECT_EQ(split_view->children()[1]->GetBoundsInScreen(),
            initial_grouped_screen);
  FinishAnimationsAndLayout();
}

// Creating a split with a newly added tab via `chrome::NewSplitTab` animates
// the existing tab from its pre-split width and expands the new tab from the
// existing tab's trailing edge (minus overlap) without being clipped.
IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       NewSplitTabAnimatesNewTabFromExistingTabTrailingEdge) {
  ScopedEnableAnimations enable_animations;

  AppendTab();
  tab_strip_model()->ActivateTabAt(1);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  ASSERT_EQ(unpinned->children().size(), 2u);
  const gfx::Rect initial_tab1_bounds =
      unpinned->children()[1]->view()->bounds();
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();

  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view =
      views::AsViewClass<SplitTabView>(unpinned->children()[1]->view());
  ASSERT_NE(split_view, nullptr);
  EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(split_view));
  ASSERT_EQ(split_view->children().size(), 2u);

  const gfx::Rect target_split_bounds = GetTabStripViewTargetBounds(split_view);
  const gfx::Rect target_tab0_bounds =
      GetTabStripViewTargetBounds(split_view->children()[0]);
  const gfx::Rect target_tab1_bounds =
      GetTabStripViewTargetBounds(split_view->children()[1]);

  RunScheduledLayouts();
  EXPECT_EQ(split_view->bounds(), initial_tab1_bounds);
  EXPECT_EQ(split_view->children()[0]->bounds(),
            gfx::Rect(initial_tab1_bounds.size()));
  EXPECT_EQ(split_view->children()[1]->bounds(),
            gfx::Rect(initial_tab1_bounds.width() - tab_overlap, 0, tab_overlap,
                      initial_tab1_bounds.height()));
  EXPECT_EQ(split_view->children()[0]->layer(), nullptr);
  EXPECT_EQ(split_view->children()[1]->layer(), nullptr);

  gfx::SlideAnimation progress(nullptr);
  progress.Reset(0.5);
  tab_strip_collection_controller()
      ->animation_coordinator()
      .AnimationProgressed(&progress);
  RunScheduledLayouts();
  EXPECT_GT(split_view->children()[1]->width(), tab_overlap);
  EXPECT_LE(split_view->children()[1]->bounds().right(), split_view->width());
  EXPECT_NEAR(split_view->children()[1]->bounds().right(),
              initial_tab1_bounds.width(), 1);

  FinishAnimationsAndLayout();
  EXPECT_EQ(split_view->bounds(), target_split_bounds);
  EXPECT_EQ(split_view->children()[0]->bounds(), target_tab0_bounds);
  EXPECT_EQ(split_view->children()[1]->bounds(), target_tab1_bounds);
}

// Creating a split tab in RTL preserves each tab's initial screen position and
// animates them without reversing visual order (tab 0 stays right of tab 2).
IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       CreatingSplitTabAnimatesInRTLOrder) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);
  ScopedEnableAnimations enable_animations;

  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  ASSERT_EQ(unpinned->children().size(), 3u);
  const gfx::Rect initial_tab0_screen =
      unpinned->children()[0]->view()->GetBoundsInScreen();
  const gfx::Rect initial_tab2_screen =
      unpinned->children()[2]->view()->GetBoundsInScreen();
  ASSERT_GT(initial_tab0_screen.x(), initial_tab2_screen.right());

  tab_strip_model()->AddToNewSplit(
      {2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view =
      views::AsViewClass<SplitTabView>(unpinned->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  ASSERT_EQ(split_view->children().size(), 2u);
  views::View* split_tab_0 = split_view->children()[0];
  views::View* split_tab_1 = split_view->children()[1];

  RunScheduledLayouts();
  EXPECT_EQ(split_tab_0->GetBoundsInScreen(), initial_tab0_screen);
  EXPECT_EQ(split_tab_1->GetBoundsInScreen(), initial_tab2_screen);

  gfx::SlideAnimation progress(nullptr);
  for (double value : {0.25, 0.5, 0.75}) {
    progress.Reset(value);
    tab_strip_collection_controller()
        ->animation_coordinator()
        .AnimationProgressed(&progress);
    RunScheduledLayouts();
    EXPECT_GT(split_tab_0->GetBoundsInScreen().x(),
              split_tab_1->GetBoundsInScreen().x())
        << "at progress " << value;
  }

  FinishAnimationsAndLayout();
  EXPECT_GT(split_tab_0->GetBoundsInScreen().x(),
            split_tab_1->GetBoundsInScreen().x());
}

class HorizontalSplitTabViewPinnedStylingTest
    : public HorizontalSplitTabViewBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  bool IsNewPinnedTabStylingEnabled() const { return GetParam(); }

  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled = HorizontalSplitTabViewBrowserTest::GetEnabledFeatures();
    if (IsNewPinnedTabStylingEnabled()) {
      enabled.push_back({tabs::kNewHorizontalPinnedTabStyling, {}});
    }
    return enabled;
  }

  const std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    auto disabled = HorizontalSplitTabViewBrowserTest::GetDisabledFeatures();
    if (!IsNewPinnedTabStylingEnabled()) {
      disabled.push_back(tabs::kNewHorizontalPinnedTabStyling);
    }
    return disabled;
  }
};

IN_PROC_BROWSER_TEST_P(HorizontalSplitTabViewPinnedStylingTest,
                       ActivePinnedSplitTabPaintsTabSilhouette) {
  SplitTabView* split_view = CreateActivePinnedSplitTab();
  ASSERT_TRUE(split_view);
  ASSERT_EQ(split_view->children().size(), 2u);
  auto* tab_0 = views::AsViewClass<TabView>(split_view->children()[0]);
  ASSERT_TRUE(tab_0);
  ASSERT_TRUE(tab_0->IsActive());
  ASSERT_TRUE(tab_0->GetBackgroundColor().has_value());
  const SkColor active_bg = tab_0->GetBackgroundColor().value();

  const SkBitmap tab_0_bitmap = PaintView(tab_0);
  const SkBitmap split_bitmap = PaintView(split_view);

  EXPECT_EQ(split_view->GetBorder(), nullptr);
  EXPECT_EQ(tab_0_bitmap.getColor(tab_0->width() / 2, tab_0->height() - 2),
            active_bg);
  EXPECT_EQ(split_bitmap.getColor(split_view->width() / 2, 2),
            SK_ColorTRANSPARENT);
  EXPECT_EQ(split_bitmap.getColor(4, split_view->height() / 2),
            SK_ColorTRANSPARENT);
  EXPECT_EQ(split_bitmap.getColor(4, split_view->height() - 1), active_bg);
  EXPECT_EQ(
      split_bitmap.getColor(split_view->width() - 4, split_view->height() - 1),
      active_bg);
}

IN_PROC_BROWSER_TEST_P(HorizontalSplitTabViewPinnedStylingTest,
                       InactivePinnedSplitTabOmitsVerticalBorder) {
  SplitTabView* split_view = CreateActivePinnedSplitTab();
  ASSERT_TRUE(split_view);
  ASSERT_EQ(split_view->children().size(), 2u);
  auto* tab_0 = views::AsViewClass<TabView>(split_view->children()[0]);
  ASSERT_TRUE(tab_0);
  ASSERT_TRUE(tab_0->IsActive());

  tab_strip_model()->ActivateTabAt(2);
  RunScheduledLayouts();
  const SkBitmap tab_0_bitmap = PaintView(tab_0);
  const SkBitmap split_bitmap = PaintView(split_view);

  EXPECT_FALSE(tab_0->IsActive());
  EXPECT_EQ(split_view->GetBorder(), nullptr);
  EXPECT_EQ(tab_0->tab_styling()->GetStrokeThickness(),
            IsNewPinnedTabStylingEnabled() ? 1 : 0);
  EXPECT_EQ(tab_0->tab_styling()
                ->GetPath(TabStyle::PathType::kActiveTab, 1.0f, {})
                .isRRect(nullptr),
            IsNewPinnedTabStylingEnabled());
  EXPECT_EQ(tab_0_bitmap.getColor(14, tab_0->height() / 2),
            !tab_0->tab_styling()->delegate()->IsGlassFrame() &&
                    (IsNewPinnedTabStylingEnabled() ||
                     tab_0->tab_styling()
                         ->delegate()
                         ->ShouldPaintTabBackgroundColor())
                ? tab_0->tab_styling()->CalculateTargetColors().background_color
                : SK_ColorTRANSPARENT);
  EXPECT_EQ(split_bitmap.getColor(split_view->width() / 2, 0),
            SK_ColorTRANSPARENT);
  EXPECT_EQ(split_bitmap.getColor(4, split_view->height() / 2),
            SK_ColorTRANSPARENT);
}

namespace {

bool HasOpaquePixelInColumn(const SkBitmap& bitmap,
                            int x,
                            int y_min,
                            int y_max) {
  for (int y = y_min; y < y_max; ++y) {
    if (SkColorGetA(bitmap.getColor(x, y)) > 0) {
      return true;
    }
  }
  return false;
}

bool BitmapsEqual(const SkBitmap& a, const SkBitmap& b) {
  if (a.dimensions() != b.dimensions()) {
    return false;
  }
  for (int y = 0; y < a.height(); ++y) {
    for (int x = 0; x < a.width(); ++x) {
      if (a.getColor(x, y) != b.getColor(x, y)) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace

// Adding a new split tab to a grouped tab via `chrome::NewSplitTab` keeps both
// split tabs unlayered inside the stationary `SplitTabView`, clips the split
// children to the combined active silhouette, and keeps `TabGroupLineView`
// pixel-identical to its pre-split and post-split states on every frame.
class HorizontalNewSplitGroupLineBrowserTest
    : public HorizontalSplitTabViewBrowserTest,
      public testing::WithParamInterface<bool> {};

IN_PROC_BROWSER_TEST_P(HorizontalNewSplitGroupLineBrowserTest,
                       GroupLineUnchangedDuringNewSplitAnimation) {
  const bool is_rtl = GetParam();
  base::i18n::ScopedRTLForTesting scoped_rtl(is_rtl);
  ScopedEnableAnimations enable_animations;

  // Ensure the window is wide enough that tabs stay at standard width (where a
  // split tab has the exact same width as an unsplit tab) on all platforms.
  browser()->GetWindow()->SetBounds(gfx::Rect(0, 0, 1000, 600));
  AppendTab();
  tab_strip_model()->AddToNewGroup({0, 1});
  tab_strip_model()->ActivateTabAt(0);
  FinishAnimationsAndLayout();

  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  TabGroupLineView* group_line = group_view->group_line();
  ASSERT_NE(group_line, nullptr);
  views::View* trailing_tab = group_node->children()[1]->view();
  const int initial_tab0_width = group_node->children()[0]->view()->width();
  ASSERT_EQ(initial_tab0_width,
            TabStyle::Get()->GetStandardWidth(/*is_split=*/false));
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  const SkBitmap initial_line_bmp = PaintView(group_line);

  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view =
      views::AsViewClass<SplitTabView>(group_node->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  ASSERT_EQ(split_view->children().size(), 2u);
  ASSERT_EQ(GetTabStripViewTargetBounds(split_view).width(),
            initial_tab0_width);

  RunScheduledLayouts();
  EXPECT_EQ(split_view->children()[0]->layer(), nullptr);
  EXPECT_EQ(split_view->children()[1]->layer(), nullptr);
  EXPECT_EQ(split_view->children()[1]->width(), tab_overlap);
  EXPECT_EQ(split_view->children()[1]->bounds().right(), initial_tab0_width);

  const int trailing_mid_x =
      group_line->GetMirroredXInView(trailing_tab->bounds().CenterPoint().x());
  const int split_mid_x =
      group_line->GetMirroredXInView(split_view->bounds().CenterPoint().x());
  const int mid_y = group_line->height() / 2;
  ASSERT_TRUE(HasOpaquePixelInColumn(initial_line_bmp, split_mid_x, 0, mid_y));
  ASSERT_FALSE(
      HasOpaquePixelInColumn(initial_line_bmp, trailing_mid_x, 0, mid_y));
  ASSERT_TRUE(HasOpaquePixelInColumn(initial_line_bmp, trailing_mid_x, mid_y,
                                     group_line->height()));

  // Verify `SplitTabView::PaintChildren` clips the existing tab's square inner
  // seam while the new tab still covers the outer bottom flare at t = 0.
  {
    const gfx::Rect mirrored_bounds = split_view->GetMirroredBounds();
    const gfx::Size canvas_size(mirrored_bounds.right(),
                                mirrored_bounds.bottom());
    SkBitmap split_bmp;
    {
      ui::CanvasPainter painter(&split_bmp, canvas_size, 1.0f,
                                SK_ColorTRANSPARENT, true);
      split_view->Paint(views::PaintInfo::CreateRootPaintInfo(painter.context(),
                                                              canvas_size));
    }
    const int outer_margin_x =
        mirrored_bounds.x() + (is_rtl ? 4 : split_view->width() - 4);
    EXPECT_EQ(split_bmp.getColor(outer_margin_x, mirrored_bounds.y() +
                                                     split_view->height() / 2),
              SK_ColorTRANSPARENT);
    EXPECT_EQ(
        SkColorGetA(split_bmp.getColor(
            outer_margin_x, mirrored_bounds.y() + split_view->height() - 1)),
        255u);
  }

  // On every frame of the animation, the group line must remain pixel-identical
  // to its initial pre-split state.
  for (double value : {0.0, 0.15, 0.5}) {
    if (value > 0.0) {
      gfx::SlideAnimation progress(nullptr);
      progress.Reset(value);
      tab_strip_collection_controller()
          ->animation_coordinator()
          .AnimationProgressed(&progress);
      RunScheduledLayouts();
      EXPECT_NEAR(split_view->children()[1]->bounds().right(),
                  initial_tab0_width, 1);
    }
    const SkBitmap line_bmp = PaintView(group_line);
    EXPECT_TRUE(BitmapsEqual(line_bmp, initial_line_bmp))
        << "group line deviated at progress " << value;
  }

  FinishAnimationsAndLayout();
  EXPECT_EQ(split_view->children()[0]->layer(), nullptr);
  EXPECT_EQ(split_view->children()[1]->layer(), nullptr);
  const SkBitmap final_bmp = PaintView(group_line);
  EXPECT_TRUE(BitmapsEqual(final_bmp, initial_line_bmp));
}

INSTANTIATE_TEST_SUITE_P(All,
                         HorizontalNewSplitGroupLineBrowserTest,
                         testing::Bool());

// Splitting two non-adjacent tabs within a group neither bridges the group line
// across the top of the intervening inactive tab nor overhangs past the
// trailingmost visible tab while the group shrinks.
IN_PROC_BROWSER_TEST_F(
    HorizontalSplitTabViewBrowserTest,
    AddToNewSplitNonAdjacentInGroupDoesNotBridgeOrOverhangGroupLine) {
  ScopedEnableAnimations enable_animations;

  AppendTab();
  AppendTab();
  tab_strip_model()->AddToNewGroup({0, 1, 2});
  tab_strip_model()->ActivateTabAt(0);
  FinishAnimationsAndLayout();

  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  TabGroupLineView* group_line = group_view->group_line();
  ASSERT_NE(group_line, nullptr);
  views::View* middle_tab = group_node->children()[1]->view();

  tab_strip_model()->AddToNewSplit(
      {2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* split_view =
      views::AsViewClass<SplitTabView>(group_node->children()[0]->view());
  ASSERT_NE(split_view, nullptr);
  ASSERT_EQ(split_view->children().size(), 2u);

  RunScheduledLayouts();
  EXPECT_NE(split_view->children()[0]->layer(), nullptr);
  EXPECT_NE(split_view->children()[1]->layer(), nullptr);

  const int mid_y = group_line->height() / 2;
  const int middle_x = middle_tab->bounds().CenterPoint().x();
  {
    const SkBitmap start_bmp = PaintView(group_line);
    EXPECT_FALSE(HasOpaquePixelInColumn(start_bmp, middle_x, 0, mid_y));
    EXPECT_TRUE(HasOpaquePixelInColumn(start_bmp, middle_x, mid_y,
                                       group_line->height()));
  }

  gfx::SlideAnimation progress(nullptr);
  progress.Reset(0.5);
  tab_strip_collection_controller()
      ->animation_coordinator()
      .AnimationProgressed(&progress);
  RunScheduledLayouts();
  const int trailing_edge =
      std::max(middle_tab->bounds().right(), split_view->bounds().right());
  ASSERT_GT(group_line->width(),
            trailing_edge + TabStyle::Get()->GetTabOverlap());
  {
    const SkBitmap mid_bmp = PaintView(group_line);
    const int gap_x = (split_view->children()[0]->bounds().right() +
                       split_view->children()[1]->bounds().x()) /
                          2 +
                      split_view->x();
    EXPECT_FALSE(HasOpaquePixelInColumn(mid_bmp, gap_x, 0, mid_y));
    EXPECT_TRUE(
        HasOpaquePixelInColumn(mid_bmp, gap_x, mid_y, group_line->height()));
    EXPECT_FALSE(HasOpaquePixelInColumn(mid_bmp, trailing_edge + 4, 0,
                                        group_line->height()));
  }

  FinishAnimationsAndLayout();
  const SkBitmap final_bmp = PaintView(group_line);
  EXPECT_TRUE(HasOpaquePixelInColumn(
      final_bmp, split_view->bounds().CenterPoint().x(), 0, mid_y));
  EXPECT_FALSE(HasOpaquePixelInColumn(final_bmp, middle_x, 0, mid_y));
  EXPECT_TRUE(
      HasOpaquePixelInColumn(final_bmp, middle_x, mid_y, group_line->height()));
}

// `TabGroupLineView` computes an active split's overline from the combined
// `SplitTabView` bounds so narrowing one split child does not break the
// overline or lift the trailing underline, and falls back cleanly to a flat
// bottom underline once `SplitTabView` itself shrinks below the minimum
// overline width.
IN_PROC_BROWSER_TEST_F(
    HorizontalSplitTabViewBrowserTest,
    GroupLineFollowsSplitContainerAndFallsBackWhenTooNarrow) {
  AppendSplitTab();
  AppendTab();
  tab_strip_model()->AddToNewGroup({1, 2, 3});
  tab_strip_model()->ActivateTabAt(1);
  FinishAnimationsAndLayout();

  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_NE(group_node, nullptr);
  auto* group_view = views::AsViewClass<TabGroupView>(group_node->view());
  ASSERT_NE(group_view, nullptr);
  TabGroupLineView* group_line = group_view->group_line();
  auto* split_view =
      views::AsViewClass<SplitTabView>(group_node->children()[0]->view());
  views::View* trailing_tab = group_node->children()[1]->view();
  ASSERT_NE(split_view, nullptr);
  ASSERT_EQ(split_view->children().size(), 2u);
  ASSERT_EQ(split_view->children()[0]->layer(), nullptr);
  ASSERT_EQ(split_view->children()[1]->layer(), nullptr);

  const int split_x = split_view->bounds().CenterPoint().x();
  const int trailing_x = trailing_tab->bounds().CenterPoint().x();
  const int mid_y = group_line->height() / 2;

  // Shrinking only one split child below `min_overline_width` (26 DIP) keeps
  // the combined overline over `split_view` and the underline along the bottom
  // of `trailing_tab`.
  {
    gfx::Rect narrow_child = split_view->children()[1]->bounds();
    narrow_child.set_width(10);
    split_view->children()[1]->SetBoundsRect(narrow_child);

    const SkBitmap line_bmp = PaintView(group_line);
    EXPECT_TRUE(HasOpaquePixelInColumn(line_bmp, split_x, 0, mid_y));
    EXPECT_FALSE(HasOpaquePixelInColumn(line_bmp, trailing_x, 0, mid_y));
    EXPECT_TRUE(HasOpaquePixelInColumn(line_bmp, trailing_x, mid_y,
                                       group_line->height()));
  }

  // Shrinking `split_view` itself below `min_overline_width` falls back to the
  // flat bottom underline.
  {
    gfx::Rect narrow_split = split_view->bounds();
    narrow_split.set_width(10);
    split_view->SetBoundsRect(narrow_split);

    const SkBitmap line_bmp = PaintView(group_line);
    EXPECT_FALSE(HasOpaquePixelInColumn(line_bmp, split_x, 0, mid_y));
    EXPECT_FALSE(HasOpaquePixelInColumn(line_bmp, trailing_x, 0, mid_y));
    EXPECT_TRUE(HasOpaquePixelInColumn(line_bmp, trailing_x, mid_y,
                                       group_line->height()));
  }
}

// Closing the right tab of a standard-width horizontal split anchors the
// closing tab's target bounds to the surviving left tab's target trailing edge
// (minus overlap) so it never overshoots into the trailing tab.
IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       ClosingRightSplitTabTracksSurvivingTab_StandardWidth) {
  ScopedEnableAnimations enable_animations;

  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  ASSERT_EQ(unpinned->children().size(), 2u);
  views::View* split_left = unpinned->children()[0]->children()[0]->view();
  views::View* split_right = unpinned->children()[0]->children()[1]->view();
  views::View* trailing_tab = unpinned->children()[1]->view();

  tab_strip_model()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);
  VerifyClosingRightSplitTabTracksSurvivingTab(unpinned->view(), split_left,
                                               split_right, trailing_tab);
}

// Same as above on a shrunk tabstrip where the unsplit surviving tab is
// narrower than the pre-close split.
IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       ClosingRightSplitTabTracksSurvivingTab_ShrunkTabStrip) {
  ScopedEnableAnimations enable_animations;

  for (int i = 0; i < 9; ++i) {
    AppendTab();
  }
  tab_strip_model()->ActivateTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  views::View* split_left = unpinned->children()[0]->children()[0]->view();
  views::View* split_right = unpinned->children()[0]->children()[1]->view();
  views::View* trailing_tab = unpinned->children()[1]->view();
  const int pre_close_split_right =
      unpinned->children()[0]->view()->bounds().right();

  tab_strip_model()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);
  const gfx::Rect target_left =
      static_cast<TabCollectionAnimatingLayoutManager*>(
          unpinned->view()->GetLayoutManager())
          ->target_layout()
          .GetLayoutFor(split_left)
          ->bounds;
  EXPECT_LT(target_left.right(), pre_close_split_right);
  VerifyClosingRightSplitTabTracksSurvivingTab(unpinned->view(), split_left,
                                               split_right, trailing_tab);
}

// Same as above for a pinned horizontal split followed by another pinned tab.
IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       ClosingRightSplitTabTracksSurvivingTab_Pinned) {
  ScopedEnableAnimations enable_animations;

  AppendPinnedTab();
  AppendPinnedTab();
  AppendPinnedTab();
  tab_strip_model()->ActivateTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  FinishAnimationsAndLayout();

  TabCollectionNode* pinned = pinned_collection_node();
  ASSERT_EQ(pinned->children().size(), 2u);
  views::View* pin_left = pinned->children()[0]->children()[0]->view();
  views::View* pin_right = pinned->children()[0]->children()[1]->view();
  views::View* trailing_pin = pinned->children()[1]->view();

  tab_strip_model()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);
  VerifyClosingRightSplitTabTracksSurvivingTab(pinned->view(), pin_left,
                                               pin_right, trailing_pin);
}

// Closing the left tab of a horizontal split keeps the closing tab's trailing
// edge joined to the surviving right tab's leading edge (plus overlap).
IN_PROC_BROWSER_TEST_F(HorizontalSplitTabViewBrowserTest,
                       ClosingLeftSplitTabTracksSurvivingTabOverlap) {
  ScopedEnableAnimations enable_animations;
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();

  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  FinishAnimationsAndLayout();

  TabCollectionNode* unpinned = unpinned_collection_node();
  views::View* split_left = unpinned->children()[0]->children()[0]->view();
  views::View* split_right = unpinned->children()[0]->children()[1]->view();

  tab_strip_model()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  RunScheduledLayouts();

  gfx::SlideAnimation progress(nullptr);
  for (double value : {0.0, 0.25, 0.5, 0.75, 0.9}) {
    if (value > 0.0) {
      progress.Reset(value);
      tab_strip_collection_controller()
          ->animation_coordinator()
          .AnimationProgressed(&progress);
      RunScheduledLayouts();
    }
    EXPECT_NEAR(split_left->bounds().right(),
                split_right->bounds().x() + tab_overlap, 1)
        << "at progress " << value;
  }
  FinishAnimationsAndLayout();
}

INSTANTIATE_TEST_SUITE_P(All,
                         HorizontalSplitTabViewPinnedStylingTest,
                         testing::Bool());
