// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/views/frame/horizontal_tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view_layout.h"
#include "chrome/browser/ui/views/tabs/horizontal/horizontal_tab_strip_overflow_indicator_view.h"
#include "chrome/browser/ui/views/tabs/horizontal/tab_scroll_button_container.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_combo_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip_control_button.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/hit_test.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/compositor/layer.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/paint_info.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test_api.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/non_client_view.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

class HorizontalTabStripViewLayoutBrowserTest : public InProcessBrowserTest {
 public:
  HorizontalTabStripViewLayoutBrowserTest()
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED)) {
    feature_list_.InitAndEnableFeature(tabs::kTabStripUnification);
  }
  ~HorizontalTabStripViewLayoutBrowserTest() override = default;

 protected:
  TabStripModel* GetTabStripModel() { return browser()->GetTabStripModel(); }

  HorizontalTabStripRegionViewNew* GetTabStripRegionView() {
    return views::AsViewClass<HorizontalTabStripRegionViewNew>(
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  }

  TabStripView* GetTabStripView() {
    auto* base_region_view = GetTabStripRegionView();
    return base_region_view ? views::AsViewClass<TabStripView>(
                                  base_region_view->GetTabStripView())
                            : nullptr;
  }

  views::View* GetTabViewAt(int index) {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->tab_strip_view()
        ->GetTabAnchorView(
            GetTabStripModel()->GetTabAtIndex(index)->GetHandle());
  }

  void SetWindowWidth(int width) {
    auto* widget =
        BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
    gfx::Rect bounds = widget->GetWindowBoundsInScreen();
    bounds.set_width(width);
    widget->SetBounds(bounds);
    widget->LayoutRootViewIfNecessary();
  }

  void AppendTab() {
    chrome::AddTabAt(browser(), GURL("about:blank"), /*index=*/-1,
                     /*foreground=*/false);
  }

  void AppendPinnedTab() {
    chrome::AddTabAt(browser(), GURL("about:blank"),
                     /*index=*/-1,
                     /*foreground=*/false,
                     /*group=*/std::nullopt,
                     /*pinned=*/true);
  }

  void AddTabsUntilScrollable() {
    auto* tab_strip_view = GetTabStripView();
    ASSERT_NE(tab_strip_view, nullptr);
    auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
    ASSERT_NE(unpinned_scroll, nullptr);

    const int min_tab_step =
        std::max(1, TabStyle::Get()->GetMinimumInactiveWidth() -
                        TabStyle::Get()->GetTabOverlap());
    const int max_tabs =
        std::max(kMaxTabsToAdd, tab_strip_view->width() / min_tab_step + 15);
    while (!unpinned_scroll->GetDrawOverflowIndicator() &&
           GetTabStripModel()->count() < max_tabs) {
      AppendTab();
      tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
    }
    ASSERT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());
  }

  void AddPinnedTabsUntilScrollable() {
    auto* tab_strip_view = GetTabStripView();
    ASSERT_NE(tab_strip_view, nullptr);
    auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
    ASSERT_NE(pinned_scroll, nullptr);

    while (!pinned_scroll->GetDrawOverflowIndicator() &&
           GetTabStripModel()->count() < kMaxTabsToAdd) {
      AppendPinnedTab();
      tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
    }
  }

  static gfx::Point ConvertPoint(views::View* from,
                                 views::View* to,
                                 gfx::Point pt) {
    views::View::ConvertPointToTarget(from, to, &pt);
    return pt;
  }

  static gfx::Point TopEdgeInContainer(TabStripControlButton* button) {
    return gfx::Point(button->GetMirroredX() + button->width() / 2, 0);
  }

  static void ClickAtRootPoint(views::Widget* widget, const gfx::Point& point) {
    ui::MouseEvent press(ui::EventType::kMousePressed, point, point,
                         ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    widget->OnMouseEvent(&press);
    ui::MouseEvent release(ui::EventType::kMouseReleased, point, point,
                           ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                           ui::EF_LEFT_MOUSE_BUTTON);
    widget->OnMouseEvent(&release);
  }

  std::pair<TabStripControlButton*, TabStripControlButton*> GetScrollButtons(
      TabScrollButtonContainer* scroll_buttons) {
    const ui::ElementContext context =
        views::ElementTrackerViews::GetContextForWidget(
            scroll_buttons->GetWidget());
    auto* const start_button =
        views::ElementTrackerViews::GetInstance()
            ->GetFirstMatchingViewAs<TabStripControlButton>(
                TabScrollButtonContainer::kStartScrollButton, context);
    auto* const end_button =
        views::ElementTrackerViews::GetInstance()
            ->GetFirstMatchingViewAs<TabStripControlButton>(
                TabScrollButtonContainer::kEndScrollButton, context);
    return {start_button, end_button};
  }

  void ExpectScrollButtonsTopEdgeHitTest(
      HorizontalTabStripRegionViewNew* region_view,
      TabScrollButtonContainer* scroll_buttons,
      TabStripControlButton* start_button,
      TabStripControlButton* end_button,
      bool condensed,
      const char* phase) {
    views::Widget* const widget = scroll_buttons->GetWidget();
    TabStripView* const tab_strip_view = GetTabStripView();
    ASSERT_NE(tab_strip_view, nullptr);
    int expected_top_inset = 0;
#if BUILDFLAG(IS_MAC)
    // In macOS tabbed immersive fullscreen, ImmersiveModeControllerMac
    // reparents `region_view` into `tab_overlay_view` with a 1 DIP top border
    // inset, shifting TabStripView and its laid-out siblings down by 1 DIP.
    const views::View* const tab_overlay_view =
        BrowserView::GetBrowserViewForBrowser(browser())->tab_overlay_view();
    if (tab_overlay_view && region_view->parent() == tab_overlay_view) {
      expected_top_inset = 1;
    }
#endif
    EXPECT_EQ(region_view->GetInsets().top(), expected_top_inset);
    for (TabStripControlButton* button : {start_button, end_button}) {
      SCOPED_TRACE(testing::Message()
                   << phase << ": "
                   << (button == start_button ? "start_button" : "end_button"));
      const gfx::Point top_in_container = TopEdgeInContainer(button);
      const gfx::Point top_in_button =
          ConvertPoint(scroll_buttons, button, top_in_container);
      const gfx::Point top_in_region =
          ConvertPoint(scroll_buttons, region_view, top_in_container);
      const gfx::Point top_in_root =
          ConvertPoint(scroll_buttons, widget->GetRootView(), top_in_container);
      const gfx::Point bottom_center(button->width() / 2, button->height() - 1);

      EXPECT_EQ(button->y(), 0);
      EXPECT_EQ(ConvertPoint(button, tab_strip_view, gfx::Point(0, 0)).y(), 0);
      EXPECT_EQ(ConvertPoint(button, region_view, gfx::Point(0, 0)).y(),
                expected_top_inset);
      EXPECT_EQ(button->height(), region_view->height());
      EXPECT_FALSE(button->HitTestPoint(bottom_center));
      EXPECT_EQ(button->HitTestPoint(top_in_button), condensed);
      EXPECT_EQ(region_view->IsPositionInWindowCaption(top_in_region),
                !condensed);

      if (condensed) {
        EXPECT_TRUE(button->HitTestPoint(gfx::Point(0, 0)));
        EXPECT_TRUE(button->HitTestPoint(gfx::Point(button->width() - 1, 0)));
        EXPECT_EQ(widget->GetRootView()->GetEventHandlerForPoint(top_in_root),
                  button);
        if (widget->non_client_view()) {
          EXPECT_EQ(
              widget->non_client_view()->NonClientHitTest(ConvertPoint(
                  scroll_buttons, widget->non_client_view(), top_in_container)),
              HTCLIENT);
        }
      } else {
        const gfx::Point above_pill_in_container(top_in_container.x(),
                                                 button->GetInsets().top() - 1);
        const gfx::Point pill_center =
            button->GetContentsBounds().CenterPoint();
        EXPECT_FALSE(button->HitTestPoint(
            ConvertPoint(scroll_buttons, button, above_pill_in_container)));
        EXPECT_TRUE(region_view->IsPositionInWindowCaption(ConvertPoint(
            scroll_buttons, region_view, above_pill_in_container)));
        EXPECT_NE(widget->GetRootView()->GetEventHandlerForPoint(top_in_root),
                  button);
        if (widget->non_client_view()) {
          EXPECT_NE(
              widget->non_client_view()->NonClientHitTest(ConvertPoint(
                  scroll_buttons, widget->non_client_view(), top_in_container)),
              HTCLIENT);
        }
        EXPECT_TRUE(button->HitTestPoint(pill_center));
        EXPECT_FALSE(region_view->IsPositionInWindowCaption(
            ConvertPoint(button, region_view, pill_center)));
      }
    }
  }

  static constexpr int kMaxTabsToAdd = 100;

 private:
#if BUILDFLAG(IS_MAC)
  // Fake macOS fullscreen transitions to avoid flaky real AppKit Space
  // transitions in parallel browser_tests.
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen_;
#endif
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      animation_mode_reset_;
  base::test::ScopedFeatureList feature_list_;
};

// TODO(crbug.com/568066305): Failing on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ContainerOverlapAndZOrderOnOverflow \
  DISABLED_ContainerOverlapAndZOrderOnOverflow
#else
#define MAYBE_ContainerOverlapAndZOrderOnOverflow \
  ContainerOverlapAndZOrderOnOverflow
#endif
IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       MAYBE_ContainerOverlapAndZOrderOnOverflow) {
  AppendPinnedTab();
  SetWindowWidth(800);

  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  ASSERT_NE(pinned_scroll, nullptr);
  ASSERT_NE(unpinned_scroll, nullptr);
  // Synchronize pinned scroll offsets on the main thread (matching
  // `unpinned_scroll` via `TabScrollButtonContainer`) so programmatic
  // `ScrollToOffset()` calls after synchronous layout do not clamp against
  // stale pre-commit impl-side bounds when `UiCompositorScrollWithLayers` is
  // enabled.
  auto pinned_scroll_sync = pinned_scroll->EnableScrollSynchronization();

  auto get_scroll_view_layer = [](views::ScrollView* scroll_view) {
    return scroll_view->layer() ? scroll_view->layer()
                                : scroll_view->contents()->parent()->layer();
  };
  auto is_drawn_under = [&](views::ScrollView* bottom_scroll,
                            views::ScrollView* top_scroll) {
    const views::View::Views z_children = tab_strip_view->GetChildrenInZOrder();
    auto bottom_view_it = std::ranges::find(z_children, bottom_scroll);
    auto top_view_it = std::ranges::find(z_children, top_scroll);
    const auto& layers = tab_strip_view->layer()->children();
    auto bottom_layer_it =
        std::ranges::find(layers, get_scroll_view_layer(bottom_scroll));
    auto top_layer_it =
        std::ranges::find(layers, get_scroll_view_layer(top_scroll));
    return bottom_view_it != z_children.end() &&
           top_view_it != z_children.end() && bottom_view_it < top_view_it &&
           bottom_layer_it != layers.end() && top_layer_it != layers.end() &&
           bottom_layer_it < top_layer_it;
  };

  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  auto* pinned_right_indicator =
      tab_strip_view->GetPinnedRightOverflowIndicatorForTesting();
  auto* unpinned_left_indicator =
      tab_strip_view->GetUnpinnedLeftOverflowIndicatorForTesting();
  ASSERT_NE(pinned_right_indicator, nullptr);
  ASSERT_NE(unpinned_left_indicator, nullptr);
  auto expect_seam_hit_targets = [&]() {
    const int seam_x =
        pinned_scroll->bounds().right() - pinned_right_indicator->overlap();
    EXPECT_EQ(seam_x, unpinned_scroll->bounds().x() +
                          unpinned_left_indicator->overlap());
    EXPECT_TRUE(pinned_scroll->Contains(
        tab_strip_view->GetEventHandlerForPoint(gfx::Point(seam_x - 3, 20))));
    EXPECT_TRUE(unpinned_scroll->Contains(
        tab_strip_view->GetEventHandlerForPoint(gfx::Point(seam_x + 3, 20))));
  };

  // In non-overflowing state, the unpinned container overlaps the pinned
  // container by `tab_overlap`, and pinned is ordered before unpinned.
  EXPECT_EQ(pinned_scroll->bounds().right() - unpinned_scroll->bounds().x(),
            tab_overlap);
  EXPECT_FALSE(unpinned_scroll->GetDrawOverflowIndicator());
  EXPECT_TRUE(is_drawn_under(pinned_scroll, unpinned_scroll));
  expect_seam_hit_targets();
  EXPECT_EQ(tab_strip_view->GetScrollViewUnmaskedBounds(pinned_scroll),
            pinned_scroll->GetLocalBounds());
  EXPECT_EQ(tab_strip_view->GetScrollViewUnmaskedBounds(unpinned_scroll),
            unpinned_scroll->GetLocalBounds());

  // When the unpinned container overflows and its leading overflow indicator
  // is visible, the containers still overlap by `tab_overlap`, the overflowing
  // unpinned container is drawn under the pinned container, and its leading
  // indicator overlap spans the full `tab_overlap` so its shadow starts
  // after the last pinned tab.
  SetWindowWidth(500);
  AddTabsUntilScrollable();
  unpinned_scroll->ScrollToOffset(gfx::PointF(50, 0));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());
  EXPECT_FALSE(pinned_right_indicator->GetVisible());
  EXPECT_TRUE(unpinned_left_indicator->GetVisible());
  EXPECT_EQ(pinned_scroll->bounds().right() - unpinned_scroll->bounds().x(),
            tab_overlap);
  EXPECT_EQ(unpinned_left_indicator->overlap(), tab_overlap);
  EXPECT_EQ(pinned_right_indicator->overlap(), 0);
  EXPECT_EQ(
      views::View::ConvertRectToTarget(
          GetTabViewAt(0)->parent(), tab_strip_view, GetTabViewAt(0)->bounds())
          .right(),
      unpinned_scroll->bounds().x() + unpinned_left_indicator->overlap());
  EXPECT_TRUE(is_drawn_under(unpinned_scroll, pinned_scroll));
  expect_seam_hit_targets();
  EXPECT_EQ(tab_strip_view->GetScrollViewUnmaskedBounds(unpinned_scroll).x(),
            tab_overlap);

  const gfx::Size pinned_size = pinned_scroll->size();

  // Remove the extra unpinned tabs and restore the window width.
  while (GetTabStripModel()->count() > 2) {
    GetTabStripModel()->CloseWebContentsAt(GetTabStripModel()->count() - 1,
                                           TabCloseTypes::CLOSE_USER_GESTURE);
  }
  SetWindowWidth(800);
  EXPECT_EQ(pinned_scroll->size(), pinned_size);
  EXPECT_EQ(pinned_scroll->bounds().right() - unpinned_scroll->bounds().x(),
            tab_overlap);
  EXPECT_FALSE(unpinned_scroll->GetDrawOverflowIndicator());
  EXPECT_TRUE(is_drawn_under(pinned_scroll, unpinned_scroll));

  // When the pinned container overflows (and the unpinned container does not),
  // the containers still overlap by `tab_overlap`, the overflowing pinned
  // container is drawn under the unpinned container, and its trailing indicator
  // overlap ends at the seam centerline before the first unpinned tab.
  SetWindowWidth(500);
  AddPinnedTabsUntilScrollable();
  pinned_scroll->ScrollToOffset(gfx::PointF(0, 0));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  EXPECT_FALSE(unpinned_scroll->GetDrawOverflowIndicator());
  EXPECT_TRUE(pinned_right_indicator->GetVisible());
  EXPECT_FALSE(unpinned_left_indicator->GetVisible());
  EXPECT_EQ(pinned_scroll->bounds().right() - unpinned_scroll->bounds().x(),
            tab_overlap);
  EXPECT_EQ(pinned_right_indicator->overlap(), tab_overlap / 2);
  EXPECT_EQ(unpinned_left_indicator->overlap(), tab_overlap - tab_overlap / 2);
  const int first_unpinned_index =
      GetTabStripModel()->IndexOfFirstNonPinnedTab();
  EXPECT_EQ(views::View::ConvertRectToTarget(
                GetTabViewAt(first_unpinned_index)->parent(), tab_strip_view,
                GetTabViewAt(first_unpinned_index)->bounds())
                .x(),
            unpinned_scroll->bounds().x());
  EXPECT_TRUE(is_drawn_under(pinned_scroll, unpinned_scroll));
  expect_seam_hit_targets();
  EXPECT_EQ(tab_strip_view->GetScrollViewUnmaskedBounds(pinned_scroll).right(),
            pinned_scroll->width() - pinned_right_indicator->overlap());
  EXPECT_EQ(tab_strip_view->GetScrollViewUnmaskedBounds(unpinned_scroll).x(),
            0);

  // When both the pinned and unpinned containers are scrollable and both
  // adjacent overflow indicators are visible at the overlap seam, the
  // containers overlap by `tab_overlap`, and the two overflow gradients
  // meet flush back to back at the seam centerline.
  AddTabsUntilScrollable();
  pinned_scroll->ScrollToOffset(gfx::PointF(0, 0));
  unpinned_scroll->ScrollToOffset(gfx::PointF(50, 0));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  EXPECT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());
  EXPECT_TRUE(pinned_right_indicator->GetVisible());
  EXPECT_TRUE(unpinned_left_indicator->GetVisible());
  EXPECT_EQ(pinned_scroll->bounds().right() - unpinned_scroll->bounds().x(),
            tab_overlap);
  EXPECT_EQ(pinned_right_indicator->overlap(), tab_overlap / 2);
  EXPECT_EQ(unpinned_left_indicator->overlap(), tab_overlap - tab_overlap / 2);
  EXPECT_EQ(pinned_scroll->bounds().right() - pinned_right_indicator->overlap(),
            unpinned_scroll->bounds().x() + unpinned_left_indicator->overlap());
  EXPECT_TRUE(is_drawn_under(pinned_scroll, unpinned_scroll));
  expect_seam_hit_targets();
  EXPECT_EQ(tab_strip_view->GetScrollViewUnmaskedBounds(pinned_scroll).right(),
            pinned_scroll->width() - pinned_right_indicator->overlap());
  EXPECT_EQ(tab_strip_view->GetScrollViewUnmaskedBounds(unpinned_scroll).x(),
            unpinned_left_indicator->overlap());

  // Scrolling the unpinned container back to the start hides its left indicator
  // without moving the seam indicator.
  unpinned_scroll->ScrollToOffset(gfx::PointF(0, 0));
  EXPECT_TRUE(pinned_right_indicator->GetVisible());
  EXPECT_FALSE(unpinned_left_indicator->GetVisible());
  EXPECT_EQ(pinned_right_indicator->overlap(), tab_overlap / 2);
  EXPECT_EQ(unpinned_left_indicator->overlap(), tab_overlap - tab_overlap / 2);
  EXPECT_EQ(views::View::ConvertRectToTarget(
                GetTabViewAt(first_unpinned_index)->parent(), tab_strip_view,
                GetTabViewAt(first_unpinned_index)->bounds())
                .x(),
            unpinned_scroll->bounds().x());
  expect_seam_hit_targets();

  // Scrolling the pinned container to the end while the unpinned container is
  // scrolled keeps the last pinned tab clear of the unpinned left indicator's
  // shadow and orders pinned above unpinned.
  unpinned_scroll->ScrollToOffset(gfx::PointF(50, 0));
  pinned_scroll->ScrollToOffset(gfx::PointF(
      pinned_scroll->contents()->width() - pinned_scroll->width(), 0));
  EXPECT_FALSE(pinned_right_indicator->GetVisible());
  EXPECT_TRUE(unpinned_left_indicator->GetVisible());
  EXPECT_EQ(pinned_right_indicator->overlap(), 0);
  EXPECT_EQ(unpinned_left_indicator->overlap(), tab_overlap);
  const int last_pinned_index = first_unpinned_index - 1;
  EXPECT_EQ(views::View::ConvertRectToTarget(
                GetTabViewAt(last_pinned_index)->parent(), tab_strip_view,
                GetTabViewAt(last_pinned_index)->bounds())
                .right(),
            unpinned_scroll->bounds().x() + unpinned_left_indicator->overlap());
  EXPECT_TRUE(is_drawn_under(unpinned_scroll, pinned_scroll));
  expect_seam_hit_targets();

  // Restore mid-scroll on both containers and verify RTL unmasked bounds and
  // hit targets.
  pinned_scroll->ScrollToOffset(gfx::PointF(0, 0));
  unpinned_scroll->ScrollToOffset(gfx::PointF(50, 0));
  {
    base::i18n::ScopedRTLForTesting rtl(true);
    tab_strip_view->InvalidateLayout();
    tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

    EXPECT_EQ(tab_strip_view->GetScrollViewUnmaskedBounds(pinned_scroll).x(),
              pinned_right_indicator->overlap());
    const int rtl_seam_x = tab_strip_view->GetMirroredXInView(
        pinned_scroll->bounds().right() - pinned_right_indicator->overlap());
    EXPECT_TRUE(pinned_scroll->Contains(tab_strip_view->GetEventHandlerForPoint(
        gfx::Point(rtl_seam_x + 3, 20))));
    EXPECT_TRUE(
        unpinned_scroll->Contains(tab_strip_view->GetEventHandlerForPoint(
            gfx::Point(rtl_seam_x - 3, 20))));
  }
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       UnpinnedContainerLeadingPaddingOnOverflow) {
  SetWindowWidth(800);

  auto* region_view = GetTabStripRegionView();
  ASSERT_NE(region_view, nullptr);
  auto* combo_button = region_view->combo_button();
  ASSERT_NE(combo_button, nullptr);
  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  ASSERT_NE(pinned_scroll, nullptr);
  ASSERT_NE(unpinned_scroll, nullptr);

  // In non-overflowing state without pinned tabs, the unpinned container starts
  // at x = 0.
  EXPECT_EQ(unpinned_scroll->bounds().x(), 0);
  EXPECT_FALSE(unpinned_scroll->GetDrawOverflowIndicator());

  SetWindowWidth(500);
  AddTabsUntilScrollable();

  // When overflowing without pinned tabs, the unpinned container remains at
  // x = 0 while its left overflow indicator uses an overlap equal to the
  // bottom extension width so its shadow starts past the tab search button.
  EXPECT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());
  auto* unpinned_left_indicator =
      tab_strip_view->GetUnpinnedLeftOverflowIndicatorForTesting();
  ASSERT_NE(unpinned_left_indicator, nullptr);
  EXPECT_EQ(unpinned_scroll->bounds().x(), 0);
  EXPECT_EQ(unpinned_left_indicator->overlap(),
            TabStyle::Get()->GetBottomExtensionWidth());
  EXPECT_LE(combo_button->GetBoundsInScreen().right(),
            unpinned_scroll->GetBoundsInScreen().x() +
                unpinned_left_indicator->overlap());

  const gfx::Size pinned_size = pinned_scroll->size();

  // Remove the extra unpinned tabs and restore the window width.
  while (GetTabStripModel()->count() > 1) {
    GetTabStripModel()->CloseWebContentsAt(GetTabStripModel()->count() - 1,
                                           TabCloseTypes::CLOSE_USER_GESTURE);
  }
  SetWindowWidth(800);
  EXPECT_EQ(pinned_scroll->size(), pinned_size);

  // Verify container remains at x = 0 once no longer overflowing.
  EXPECT_EQ(unpinned_scroll->bounds().x(), 0);
  EXPECT_FALSE(unpinned_scroll->GetDrawOverflowIndicator());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       PinnedContainerLeadingPaddingOnOverflow) {
  AppendPinnedTab();
  SetWindowWidth(800);

  auto* region_view = GetTabStripRegionView();
  ASSERT_NE(region_view, nullptr);
  auto* combo_button = region_view->combo_button();
  ASSERT_NE(combo_button, nullptr);
  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
  ASSERT_NE(pinned_scroll, nullptr);

  // In non-overflowing state, the pinned container starts at x = 0.
  EXPECT_EQ(pinned_scroll->bounds().x(), 0);
  EXPECT_FALSE(pinned_scroll->GetDrawOverflowIndicator());

  SetWindowWidth(500);
  AddPinnedTabsUntilScrollable();

  // When overflowing, the pinned container remains at x = 0 while its left
  // overflow indicator uses an overlap equal to the bottom extension
  // width so its shadow starts past the tab search button.
  EXPECT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  auto* pinned_left_indicator =
      tab_strip_view->GetPinnedLeftOverflowIndicatorForTesting();
  ASSERT_NE(pinned_left_indicator, nullptr);
  EXPECT_EQ(pinned_scroll->bounds().x(), 0);
  EXPECT_EQ(pinned_left_indicator->overlap(),
            TabStyle::Get()->GetBottomExtensionWidth());
  EXPECT_LE(combo_button->GetBoundsInScreen().right(),
            pinned_scroll->GetBoundsInScreen().x() +
                pinned_left_indicator->overlap());
  const int last_pinned_with_unpinned =
      GetTabStripModel()->IndexOfFirstNonPinnedTab() - 1;
  EXPECT_EQ(pinned_scroll->contents()->width(),
            GetTabViewAt(last_pinned_with_unpinned)->bounds().right());

  GetTabStripModel()->SetTabPinned(GetTabStripModel()->count() - 1, true);
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(pinned_scroll->contents()->width(),
            GetTabViewAt(GetTabStripModel()->count() - 1)->bounds().right());
  GetTabStripModel()->SetTabPinned(GetTabStripModel()->count() - 1, false);
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  // Remove the extra pinned tabs and restore the window width.
  while (GetTabStripModel()->IndexOfFirstNonPinnedTab() > 1) {
    GetTabStripModel()->CloseWebContentsAt(0,
                                           TabCloseTypes::CLOSE_USER_GESTURE);
  }
  SetWindowWidth(800);

  // Verify container remains at x = 0 once no longer overflowing.
  EXPECT_EQ(pinned_scroll->bounds().x(), 0);
  EXPECT_FALSE(pinned_scroll->GetDrawOverflowIndicator());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       NoLeadingPaddingOnOverflowWithoutLeadingButtons) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kTabSearchPinnedToTabstrip, false);
  SetWindowWidth(800);

  auto* region_view = GetTabStripRegionView();
  ASSERT_NE(region_view, nullptr);
  EXPECT_FALSE(region_view->HasLeadingButtons());
  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  ASSERT_NE(pinned_scroll, nullptr);
  ASSERT_NE(unpinned_scroll, nullptr);
  auto* pinned_left_indicator =
      tab_strip_view->GetPinnedLeftOverflowIndicatorForTesting();
  auto* unpinned_left_indicator =
      tab_strip_view->GetUnpinnedLeftOverflowIndicatorForTesting();
  ASSERT_NE(pinned_left_indicator, nullptr);
  ASSERT_NE(unpinned_left_indicator, nullptr);

  // Without leading buttons, the unpinned container remains at x = 0 with zero
  // leading overlap even when overflowing.
  EXPECT_EQ(unpinned_scroll->bounds().x(), 0);
  EXPECT_FALSE(unpinned_scroll->GetDrawOverflowIndicator());

  SetWindowWidth(500);
  AddTabsUntilScrollable();

  EXPECT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());
  EXPECT_EQ(unpinned_scroll->bounds().x(), 0);
  EXPECT_EQ(unpinned_left_indicator->overlap(), 0);

  while (GetTabStripModel()->count() > 1) {
    GetTabStripModel()->CloseWebContentsAt(GetTabStripModel()->count() - 1,
                                           TabCloseTypes::CLOSE_USER_GESTURE);
  }
  SetWindowWidth(800);
  EXPECT_EQ(unpinned_scroll->bounds().x(), 0);
  EXPECT_FALSE(unpinned_scroll->GetDrawOverflowIndicator());

  // With pinned tabs and no leading buttons, the pinned container also remains
  // at x = 0 with zero leading overlap when overflowing.
  AppendPinnedTab();
  SetWindowWidth(800);
  EXPECT_EQ(pinned_scroll->bounds().x(), 0);
  EXPECT_FALSE(pinned_scroll->GetDrawOverflowIndicator());

  SetWindowWidth(500);
  AddPinnedTabsUntilScrollable();

  EXPECT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  EXPECT_EQ(pinned_scroll->bounds().x(), 0);
  EXPECT_EQ(pinned_left_indicator->overlap(), 0);

  while (GetTabStripModel()->IndexOfFirstNonPinnedTab() > 1) {
    GetTabStripModel()->CloseWebContentsAt(0,
                                           TabCloseTypes::CLOSE_USER_GESTURE);
  }
  SetWindowWidth(800);
  EXPECT_EQ(pinned_scroll->bounds().x(), 0);
  EXPECT_FALSE(pinned_scroll->GetDrawOverflowIndicator());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       SplitTabCrossoverWidthConsistentAcrossActiveTabChanges) {
  // Create a split tab from the first two tabs (model indices 0 and 1) and add
  // 4 regular tabs (model indices 2..5).
  for (int i = 0; i < 5; ++i) {
    AppendTab();
  }
  GetTabStripModel()->ActivateTabAt(0);
  GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);
  SetWindowWidth(800);

  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  ASSERT_EQ(GetTabStripModel()->count(), 6);

  const int standard_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false);
  const int min_active_width =
      TabStyle::Get()->GetMinimumActiveWidth(/*is_split=*/false);
  const int split_standard_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/true);
  const int split_min_active_width =
      TabStyle::Get()->GetMinimumActiveWidth(/*is_split=*/true);

  // Verify both split halves and regular tabs are strictly in the
  // above-crossover proportional domain.
  GetTabStripModel()->ActivateTabAt(0);
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_NE(GetTabViewAt(0), nullptr);
  ASSERT_NE(GetTabViewAt(2), nullptr);
  ASSERT_GT(GetTabViewAt(0)->width(), split_min_active_width);
  ASSERT_LT(GetTabViewAt(0)->width(), split_standard_width);
  ASSERT_GT(GetTabViewAt(2)->width(), min_active_width);
  ASSERT_LT(GetTabViewAt(2)->width(), standard_width);

  std::vector<int> widths_when_split_active;
  for (int i = 0; i < GetTabStripModel()->count(); ++i) {
    ASSERT_NE(GetTabViewAt(i), nullptr);
    widths_when_split_active.push_back(GetTabViewAt(i)->width());
  }

  // Switching active tab from the split tab (index 0) to a regular tab
  // (index 2) above crossover must keep every tab's width identical.
  GetTabStripModel()->ActivateTabAt(2);
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  for (int i = 0; i < GetTabStripModel()->count(); ++i) {
    EXPECT_EQ(GetTabViewAt(i)->width(), widths_when_split_active[i])
        << "tab index=" << i;
  }

  // Group the split tab (indices 0, 1) and one regular tab (index 2) into an
  // expanded tab group and verify widths remain identical above crossover
  // whether the grouped split tab, grouped regular tab, or an ungrouped
  // regular tab is active.
  GetTabStripModel()->AddToNewGroup({0, 1, 2});
  GetTabStripModel()->ActivateTabAt(0);
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_GT(GetTabViewAt(0)->width(), split_min_active_width);
  ASSERT_LT(GetTabViewAt(0)->width(), split_standard_width);
  ASSERT_GT(GetTabViewAt(2)->width(), min_active_width);
  ASSERT_LT(GetTabViewAt(2)->width(), standard_width);

  std::vector<int> grouped_widths_reference;
  for (int i = 0; i < GetTabStripModel()->count(); ++i) {
    grouped_widths_reference.push_back(GetTabViewAt(i)->width());
  }

  for (int active_index : {2, 3}) {
    SCOPED_TRACE(testing::Message() << "active_index=" << active_index);
    GetTabStripModel()->ActivateTabAt(active_index);
    tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
    for (int i = 0; i < GetTabStripModel()->count(); ++i) {
      EXPECT_EQ(GetTabViewAt(i)->width(), grouped_widths_reference[i])
          << "tab index=" << i;
    }
  }
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       NewTabButtonSpacingMatchesTabStripPadding) {
  SetWindowWidth(800);
  AppendTab();
  auto* region_view = GetTabStripRegionView();
  auto* last_tab = GetTabViewAt(1);
  ASSERT_TRUE(region_view && region_view->new_tab_button_for_testing() &&
              last_tab);

  GetTabStripModel()->ActivateTabAt(1);
  region_view->GetWidget()->LayoutRootViewIfNecessary();

  const int padding = GetLayoutConstant(LayoutConstant::kTabStripPadding);
  const int last_tab_visual_right = last_tab->GetBoundsInScreen().right() -
                                    TabStyle::Get()->GetBottomExtensionWidth();
  EXPECT_EQ(region_view->new_tab_button_for_testing()->GetBoundsInScreen().x() -
                last_tab_visual_right,
            padding);
  EXPECT_EQ(region_view->new_tab_button_for_testing()->bounds().y() +
                region_view->new_tab_button_for_testing()->GetInsets().top(),
            padding);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       NewTabButtonTrailingPaddingOnOverflowWithScrollButtons) {
  SetWindowWidth(500);
  auto* region_view = GetTabStripRegionView();
  auto* scroll_buttons = GetTabStripView()
                             ? GetTabStripView()->GetScrollButtonContainer()
                             : nullptr;
  ASSERT_TRUE(region_view && region_view->new_tab_button_for_testing() &&
              scroll_buttons);

  AddTabsUntilScrollable();

  EXPECT_TRUE(scroll_buttons->GetVisible());
  EXPECT_EQ(region_view->new_tab_button_for_testing()->GetBoundsInScreen().x() -
                scroll_buttons->GetBoundsInScreen().right(),
            GetLayoutConstant(LayoutConstant::kTabStripPadding));
}

IN_PROC_BROWSER_TEST_F(
    HorizontalTabStripViewLayoutBrowserTest,
    NewTabButtonTrailingPaddingOnOverflowWithoutScrollButtons) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kTabScrollButtonsPinnedToTabstrip, false);
  SetWindowWidth(500);
  auto* region_view = GetTabStripRegionView();
  auto* unpinned_scroll = GetTabStripView()
                              ? GetTabStripView()->unpinned_tabs_scroll_view()
                              : nullptr;
  ASSERT_TRUE(region_view && region_view->new_tab_button_for_testing() &&
              unpinned_scroll);

  AddTabsUntilScrollable();

  EXPECT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());
  EXPECT_EQ(region_view->new_tab_button_for_testing()->GetBoundsInScreen().x() -
                unpinned_scroll->GetBoundsInScreen().right(),
            GetLayoutConstant(LayoutConstant::kTabStripPadding));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       NewTabButtonTrailingPaddingOnPinnedOnlyOverflow) {
  SetWindowWidth(500);
  GetTabStripModel()->SetTabPinned(0, true);
  auto* region_view = GetTabStripRegionView();
  auto* pinned_scroll = GetTabStripView()
                            ? GetTabStripView()->pinned_tabs_scroll_view()
                            : nullptr;
  ASSERT_TRUE(region_view && region_view->new_tab_button_for_testing() &&
              pinned_scroll);

  AddPinnedTabsUntilScrollable();

  EXPECT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  EXPECT_EQ(region_view->new_tab_button_for_testing()->GetBoundsInScreen().x() -
                pinned_scroll->GetBoundsInScreen().right(),
            GetLayoutConstant(LayoutConstant::kTabStripPadding));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       ScrollToFitViewsAccountsForPostScrollOverflowIndicator) {
  AppendPinnedTab();
  SetWindowWidth(500);
  AddTabsUntilScrollable();
  AppendTab();
  AppendTab();

  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  ASSERT_NE(unpinned_scroll, nullptr);
  auto* unpinned_left_indicator =
      tab_strip_view->GetUnpinnedLeftOverflowIndicatorForTesting();
  ASSERT_NE(unpinned_left_indicator, nullptr);

  const int first_unpinned_index =
      GetTabStripModel()->IndexOfFirstNonPinnedTab();
  GetTabStripModel()->ActivateTabAt(first_unpinned_index + 1);
  unpinned_scroll->ScrollToOffset(gfx::PointF(0, 0));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(unpinned_left_indicator->GetVisible());

  views::View* primary_tab = GetTabViewAt(first_unpinned_index + 1);
  ASSERT_NE(primary_tab, nullptr);
  int secondary_tab_index = -1;
  views::View* secondary_tab = nullptr;
  const int right_unoccluded_edge =
      unpinned_scroll->width() -
      HorizontalTabStripOverflowIndicatorView::kShadowThickness;
  for (int i = first_unpinned_index + 2; i < GetTabStripModel()->count(); ++i) {
    views::View* candidate = GetTabViewAt(i);
    if (candidate->bounds().right() > right_unoccluded_edge) {
      secondary_tab_index = i;
      secondary_tab = candidate;
      break;
    }
  }
  ASSERT_NE(secondary_tab, nullptr);

  tab_strip_view->OnChildrenAdded(
      {GetTabStripModel()->GetTabAtIndex(secondary_tab_index)->GetHandle()});
  unpinned_scroll->InvalidateLayout();
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_EQ(unpinned_scroll->GetVisibleRect().x(), 0);
  EXPECT_FALSE(unpinned_left_indicator->GetVisible());

  GetTabStripModel()->ActivateTabAt(secondary_tab_index);
  tab_strip_view->OnChildrenAdded({GetTabStripModel()
                                       ->GetTabAtIndex(first_unpinned_index + 1)
                                       ->GetHandle()});
  unpinned_scroll->InvalidateLayout();
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_GT(unpinned_scroll->GetVisibleRect().x(), 0);
  EXPECT_TRUE(unpinned_left_indicator->GetVisible());
  EXPECT_LE(secondary_tab->bounds().right(),
            unpinned_scroll->GetVisibleRect().right() -
                HorizontalTabStripOverflowIndicatorView::kShadowThickness);

  GetTabStripModel()->ActivateTabAt(secondary_tab_index - 1);
  tab_strip_view->OnChildrenAdded(
      {GetTabStripModel()->GetTabAtIndex(first_unpinned_index)->GetHandle()});
  unpinned_scroll->InvalidateLayout();
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_EQ(unpinned_scroll->GetVisibleRect().x(), 0);
  EXPECT_FALSE(unpinned_left_indicator->GetVisible());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       OverflowViewportClipAndTransparentIndicatorSeam) {
  SetWindowWidth(560);
  AddTabsUntilScrollable();
  auto* region_view = GetTabStripRegionView();
  auto* tab_strip_view = GetTabStripView();
  auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  auto* unpinned_left_indicator =
      tab_strip_view->GetUnpinnedLeftOverflowIndicatorForTesting();
  ui::Layer* pinned_viewport_layer =
      pinned_scroll->contents()->parent()->layer();
  ui::Layer* unpinned_viewport_layer =
      unpinned_scroll->contents()->parent()->layer();

  unpinned_scroll->ScrollToOffset(gfx::PointF(50, 0));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  const gfx::Rect initial_region_bounds = region_view->bounds();
  const int leading_overlap = tab_strip_view->leading_overlap();
  ASSERT_GT(leading_overlap, 0);
  gfx::Rect narrow_region_bounds = initial_region_bounds;
  narrow_region_bounds.set_width(
      initial_region_bounds.width() -
      (unpinned_scroll->width() - leading_overlap / 2));
  region_view->SetBoundsRect(narrow_region_bounds);

  ASSERT_GT(unpinned_scroll->width(), 0);
  ASSERT_LE(unpinned_scroll->width(), leading_overlap);
  EXPECT_FALSE(unpinned_viewport_layer->clip_rect().IsEmpty());
  EXPECT_TRUE(gfx::IntersectRects(unpinned_scroll->GetLocalBounds(),
                                  unpinned_viewport_layer->clip_rect())
                  .IsEmpty());

  region_view->SetBoundsRect(initial_region_bounds);
  AppendPinnedTab();
  AppendPinnedTab();
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  unpinned_scroll->ScrollToOffset(gfx::PointF(50, 0));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  SkBitmap indicator_bitmap;
  {
    ui::CanvasPainter painter(&indicator_bitmap,
                              unpinned_left_indicator->size(), 1.0f,
                              SK_ColorTRANSPARENT, /*is_pixel_canvas=*/true);
    unpinned_left_indicator->Paint(views::PaintInfo::CreateRootPaintInfo(
        painter.context(), unpinned_left_indicator->size()));
  }

  const int seam_width = TabStyle::Get()->GetTabOverlap();
  ASSERT_TRUE(unpinned_left_indicator->GetVisible());
  ASSERT_EQ(unpinned_left_indicator->overlap(), seam_width);
  const int y = unpinned_left_indicator->GetContentsBounds().CenterPoint().y();
  for (int x = 0; x < seam_width; ++x) {
    EXPECT_EQ(SkColorGetA(indicator_bitmap.getColor(x, y)),
              SK_AlphaTRANSPARENT);
  }
  EXPECT_GT(SkColorGetA(indicator_bitmap.getColor(seam_width, y)),
            SK_AlphaTRANSPARENT);
  EXPECT_EQ(unpinned_viewport_layer->clip_rect(),
            gfx::Rect(seam_width, 0, unpinned_scroll->width() - seam_width,
                      unpinned_scroll->height()));
  EXPECT_TRUE(pinned_viewport_layer->clip_rect().IsEmpty());

  unpinned_scroll->ScrollToOffset(gfx::PointF(0, 0));
  EXPECT_TRUE(unpinned_viewport_layer->clip_rect().IsEmpty());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       PinnedOverflowViewportClipMatchesUnmaskedBoundsInRTL) {
  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  ASSERT_TRUE(pinned_scroll && unpinned_scroll);
  auto pinned_scroll_sync = pinned_scroll->EnableScrollSynchronization();

  SetWindowWidth(560);
  AddTabsUntilScrollable();
  AddPinnedTabsUntilScrollable();
  AppendPinnedTab();
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  const int pinned_max_scroll =
      pinned_scroll->contents()->width() - pinned_scroll->width();
  ASSERT_GT(pinned_max_scroll, 1);
  ui::Layer* pinned_viewport_layer =
      pinned_scroll->contents()->parent()->layer();
  ui::Layer* unpinned_viewport_layer =
      unpinned_scroll->contents()->parent()->layer();

  base::i18n::ScopedRTLForTesting rtl(true);
  pinned_scroll->ScrollToOffset(gfx::PointF(pinned_max_scroll / 2, 0));
  unpinned_scroll->ScrollToOffset(gfx::PointF(50, 0));
  pinned_scroll->InvalidateLayout();
  unpinned_scroll->InvalidateLayout();
  tab_strip_view->InvalidateLayout();
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  ASSERT_TRUE(
      tab_strip_view->GetPinnedLeftOverflowIndicatorForTesting()->GetVisible());
  ASSERT_TRUE(tab_strip_view->GetPinnedRightOverflowIndicatorForTesting()
                  ->GetVisible());
  ASSERT_TRUE(tab_strip_view->GetUnpinnedLeftOverflowIndicatorForTesting()
                  ->GetVisible());
  const int leading_inset = TabStyle::Get()->GetBottomExtensionWidth();
  const int trailing_inset = TabStyle::Get()->GetTabOverlap() / 2;
  const int seam_unpinned_inset =
      TabStyle::Get()->GetTabOverlap() - trailing_inset;
  EXPECT_EQ(pinned_viewport_layer->clip_rect(),
            gfx::Rect(leading_inset, 0,
                      pinned_scroll->width() - leading_inset - trailing_inset,
                      pinned_scroll->height()));
  EXPECT_EQ(gfx::ToRoundedRect(pinned_viewport_layer->transform().MapRect(
                gfx::RectF(pinned_viewport_layer->clip_rect()))),
            tab_strip_view->GetScrollViewUnmaskedBounds(pinned_scroll));
  EXPECT_EQ(unpinned_viewport_layer->clip_rect(),
            gfx::Rect(seam_unpinned_inset, 0,
                      unpinned_scroll->width() - seam_unpinned_inset,
                      unpinned_scroll->height()));
  EXPECT_EQ(gfx::ToRoundedRect(unpinned_viewport_layer->transform().MapRect(
                gfx::RectF(unpinned_viewport_layer->clip_rect()))),
            tab_strip_view->GetScrollViewUnmaskedBounds(unpinned_scroll));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       PinnedOverflowScrolledToEndMaintainsSeamOverlap) {
  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  ASSERT_TRUE(pinned_scroll && unpinned_scroll);
  auto pinned_scroll_sync = pinned_scroll->EnableScrollSynchronization();

  SetWindowWidth(600);
  AppendTab();
  AddPinnedTabsUntilScrollable();
  AppendPinnedTab();
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  auto* pinned_left_indicator =
      tab_strip_view->GetPinnedLeftOverflowIndicatorForTesting();
  auto* pinned_right_indicator =
      tab_strip_view->GetPinnedRightOverflowIndicatorForTesting();
  auto* unpinned_left_indicator =
      tab_strip_view->GetUnpinnedLeftOverflowIndicatorForTesting();
  ASSERT_TRUE(pinned_scroll && unpinned_scroll && pinned_left_indicator &&
              pinned_right_indicator && unpinned_left_indicator);
  ASSERT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  const int pinned_max_scroll =
      pinned_scroll->contents()->width() - pinned_scroll->width();
  ASSERT_GT(pinned_max_scroll, 1);
  const int first_unpinned_index =
      GetTabStripModel()->IndexOfFirstNonPinnedTab();
  ASSERT_GT(first_unpinned_index, 0);
  const int last_pinned_index = first_unpinned_index - 1;

  auto* pinned_viewport_layer = pinned_scroll->contents()->parent()->layer();
  ASSERT_NE(pinned_viewport_layer, nullptr);

  pinned_scroll->ScrollToOffset(gfx::PointF(pinned_max_scroll, 0));
  unpinned_scroll->ScrollToOffset(gfx::PointF(0, 0));

  ASSERT_GT(pinned_scroll->GetVisibleRect().x(), 0);
  EXPECT_TRUE(pinned_left_indicator->GetVisible());
  EXPECT_FALSE(pinned_right_indicator->GetVisible());
  EXPECT_FALSE(unpinned_left_indicator->GetVisible());
  const gfx::Rect last_pinned_bounds = views::View::ConvertRectToTarget(
      GetTabViewAt(last_pinned_index)->parent(), tab_strip_view,
      GetTabViewAt(last_pinned_index)->bounds());
  const gfx::Rect first_unpinned_bounds = views::View::ConvertRectToTarget(
      GetTabViewAt(first_unpinned_index)->parent(), tab_strip_view,
      GetTabViewAt(first_unpinned_index)->bounds());
  EXPECT_EQ(last_pinned_bounds.right() - first_unpinned_bounds.x(),
            TabStyle::Get()->GetTabOverlap());
  const gfx::Rect unmasked_at_end =
      tab_strip_view->GetScrollViewUnmaskedBounds(pinned_scroll);
  EXPECT_EQ(unmasked_at_end.right(), pinned_scroll->width());
  EXPECT_EQ(pinned_viewport_layer->clip_rect(),
            unmasked_at_end == pinned_scroll->GetLocalBounds()
                ? gfx::Rect()
                : unmasked_at_end);

  pinned_scroll->ScrollToOffset(gfx::PointF(pinned_max_scroll / 2, 0));
  ASSERT_TRUE(pinned_left_indicator->GetVisible());
  ASSERT_TRUE(pinned_right_indicator->GetVisible());
  const gfx::Rect expected_mid_scroll_clip =
      tab_strip_view->GetScrollViewUnmaskedBounds(pinned_scroll);
  ASSERT_EQ(pinned_viewport_layer->clip_rect(), expected_mid_scroll_clip);

  tab_strip_view->GetPreferredSize(views::SizeBounds(
      pinned_scroll->contents()->width() * 3, pinned_scroll->height()));

  EXPECT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  EXPECT_TRUE(pinned_left_indicator->GetVisible());
  EXPECT_TRUE(pinned_right_indicator->GetVisible());
  EXPECT_EQ(pinned_viewport_layer->clip_rect(), expected_mid_scroll_clip);

  while (GetTabStripModel()->IndexOfFirstNonPinnedTab() > 0) {
    GetTabStripModel()->SetTabPinned(0, false);
  }
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(pinned_scroll->width(), 0);
  EXPECT_FALSE(pinned_left_indicator->GetVisible());
  EXPECT_FALSE(pinned_right_indicator->GetVisible());
  EXPECT_TRUE(pinned_viewport_layer->clip_rect().IsEmpty());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       PinnedShrinkMidLayoutScrollToFitClearsSeamOverlap) {
  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  ASSERT_TRUE(pinned_scroll && unpinned_scroll);
  auto pinned_scroll_sync = pinned_scroll->EnableScrollSynchronization();

  SetWindowWidth(800);
  AppendTab();
  AddPinnedTabsUntilScrollable();
  for (int i = 0; i < 4; ++i) {
    AppendPinnedTab();
  }
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  const int wide_pinned_width = pinned_scroll->width();
  const int wide_max_scroll =
      pinned_scroll->contents()->width() - wide_pinned_width;
  ASSERT_GT(wide_max_scroll, 60);

  SetWindowWidth(600);
  const int shrunk_pinned_width = pinned_scroll->width();
  ASSERT_GE(wide_pinned_width,
            shrunk_pinned_width + TabStyle::Get()->GetTabOverlap());
  const int first_unpinned_index =
      GetTabStripModel()->IndexOfFirstNonPinnedTab();
  int target_index = -1;
  views::View* target_tab = nullptr;
  for (int i = 0; i < first_unpinned_index - 1; ++i) {
    views::View* candidate = GetTabViewAt(i);
    if (candidate->bounds().right() >= shrunk_pinned_width) {
      target_index = i;
      target_tab = candidate;
      break;
    }
  }
  ASSERT_NE(target_tab, nullptr);
  const int scroll_x = target_tab->bounds().right() - shrunk_pinned_width;
  ASSERT_LE(scroll_x, wide_max_scroll);

  GetTabStripModel()->ActivateTabAt(first_unpinned_index);
  SetWindowWidth(800);
  pinned_scroll->ScrollToOffset(gfx::PointF(scroll_x, 0));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  ASSERT_EQ(pinned_scroll->GetVisibleRect().x(), scroll_x);

  tab_strip_view->OnActiveTabChanged(
      GetTabStripModel()->GetTabAtIndex(target_index));
  SetWindowWidth(600);

  ASSERT_EQ(pinned_scroll->width(), shrunk_pinned_width);
  ASSERT_TRUE(tab_strip_view->GetPinnedRightOverflowIndicatorForTesting()
                  ->GetVisible());
  const int expected_right_inset =
      TabStyle::Get()->GetTabOverlap() / 2 +
      HorizontalTabStripOverflowIndicatorView::kShadowThickness;
  EXPECT_LE(target_tab->bounds().right(),
            pinned_scroll->GetVisibleRect().right() - expected_right_inset);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       ScrollButtonsReappearAfterSwitchingFromVerticalTabs) {
  SetWindowWidth(500);
  AddTabsUntilScrollable();

  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  ASSERT_NE(tab_strip_view->GetScrollButtonContainer(), nullptr);
  EXPECT_TRUE(tab_strip_view->GetScrollButtonContainer()->GetVisible());

  auto* vertical_tabs_controller =
      tabs::VerticalTabStripStateController::From(browser());
  ASSERT_NE(vertical_tabs_controller, nullptr);

  vertical_tabs_controller->SetVerticalTabsEnabled(true);
  RunScheduledLayouts();
  EXPECT_EQ(GetTabStripView(), nullptr);

  vertical_tabs_controller->SetVerticalTabsEnabled(false);
  RunScheduledLayouts();

  tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* scroll_buttons = tab_strip_view->GetScrollButtonContainer();
  ASSERT_NE(scroll_buttons, nullptr);
  EXPECT_TRUE(scroll_buttons->IsDrawn());
  EXPECT_TRUE(scroll_buttons->GetVisible());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       SpeculativeSizeQueriesDoNotMutateOverflowIndicators) {
  AppendPinnedTab();
  SetWindowWidth(800);

  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  auto* pinned_scroll = tab_strip_view->pinned_tabs_scroll_view();
  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  ASSERT_NE(pinned_scroll, nullptr);
  ASSERT_NE(unpinned_scroll, nullptr);

  // Neither container is overflowing at 800px. Speculative size queries at
  // narrower or zero widths must not enable overflow indicators.
  ASSERT_FALSE(pinned_scroll->GetDrawOverflowIndicator());
  ASSERT_FALSE(unpinned_scroll->GetDrawOverflowIndicator());

  tab_strip_view->GetPreferredSize(views::SizeBounds(100, {}));
  tab_strip_view->GetPreferredSize(views::SizeBounds(0, {}));
  tab_strip_view->GetMinimumSize();
  EXPECT_FALSE(pinned_scroll->GetDrawOverflowIndicator());
  EXPECT_FALSE(unpinned_scroll->GetDrawOverflowIndicator());

  // Make both containers overflow at 500px.
  SetWindowWidth(500);
  AddPinnedTabsUntilScrollable();
  AddTabsUntilScrollable();
  ASSERT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  ASSERT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());

  // Speculative size queries at wider or zero widths must not disable overflow
  // indicators.
  tab_strip_view->GetPreferredSize(views::SizeBounds(5000, {}));
  tab_strip_view->GetPreferredSize(views::SizeBounds(0, {}));
  tab_strip_view->GetMinimumSize();
  EXPECT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  EXPECT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());

  // Even when a speculative query runs between caching a layout and applying
  // it, BeforeApplyLayout() must still apply the overflow state for the actual
  // laid-out bounds.
  pinned_scroll->SetDrawOverflowIndicator(false);
  unpinned_scroll->SetDrawOverflowIndicator(false);
  tab_strip_view->InvalidateLayout();
  tab_strip_view->GetPreferredSize(views::SizeBounds(tab_strip_view->size()));
  tab_strip_view->GetPreferredSize(views::SizeBounds(5000, {}));
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_TRUE(pinned_scroll->GetDrawOverflowIndicator());
  EXPECT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       ScrollViewToVisibleClearsOverflowIndicatorsForGroups) {
  AppendPinnedTab();
  SetWindowWidth(500);
  AddTabsUntilScrollable();
  AppendTab();
  AppendTab();

  auto* model = GetTabStripModel();
  const int first_unpinned = model->IndexOfFirstNonPinnedTab();
  model->AddToNewGroup({first_unpinned});
  const tab_groups::TabGroupId last_group =
      model->AddToNewGroup({model->count() - 1});
  model->ChangeTabGroupVisuals(
      last_group,
      tab_groups::TabGroupVisualData(u"", tab_groups::TabGroupColorId::kGrey,
                                     /*is_collapsed=*/true),
      /*is_customized=*/false);

  auto* tab_strip_view = GetTabStripView();
  ASSERT_NE(tab_strip_view, nullptr);
  tab_strip_view->GetWidget()->LayoutRootViewIfNecessary();

  auto* unpinned_scroll = tab_strip_view->unpinned_tabs_scroll_view();
  auto* left_indicator =
      tab_strip_view->GetUnpinnedLeftOverflowIndicatorForTesting();
  ui::Layer* viewport_layer = unpinned_scroll->contents()->parent()->layer();
  ASSERT_FALSE(
      tab_strip_view->pinned_tabs_scroll_view()->GetDrawOverflowIndicator());
  ASSERT_TRUE(unpinned_scroll->GetDrawOverflowIndicator());

  auto get_header = [&](int tab_index) {
    auto* group =
        views::AsViewClass<TabGroupView>(GetTabViewAt(tab_index)->parent());
    return group->group_header();
  };
  auto bounds_in_contents = [&](views::View* view) {
    return views::View::ConvertRectToTarget(view, unpinned_scroll->contents(),
                                            view->GetLocalBounds());
  };

  // Leading group header right at its leading padding offset must scroll to 0
  // so the indicator hides and clears the viewport clip.
  views::View* first_header = get_header(first_unpinned);
  const gfx::Rect first_bounds = bounds_in_contents(first_header);
  ASSERT_EQ(first_bounds.x(), TabGroupStyle::GetLeadingGroupHeaderPadding());
  unpinned_scroll->ScrollToOffset(gfx::PointF(first_bounds.x(), 0));
  ASSERT_TRUE(left_indicator->GetVisible());
  ASSERT_FALSE(viewport_layer->clip_rect().IsEmpty());
  first_header->ScrollViewToVisible();
  EXPECT_EQ(unpinned_scroll->GetVisibleRect().x(), 0);
  EXPECT_FALSE(left_indicator->GetVisible());
  EXPECT_TRUE(viewport_layer->clip_rect().IsEmpty());

  // Non-leading view scrolled past must clear the seam overlap and left shadow.
  views::View* middle_tab = GetTabViewAt(first_unpinned + 2);
  const gfx::Rect middle_bounds = bounds_in_contents(middle_tab);
  const int left_margin =
      TabStyle::Get()->GetTabOverlap() +
      HorizontalTabStripOverflowIndicatorView::kShadowThickness;
  ASSERT_GT(middle_bounds.x(), left_margin);
  unpinned_scroll->ScrollToOffset(gfx::PointF(middle_bounds.x() + 20, 0));
  middle_tab->ScrollViewToVisible();
  EXPECT_GE(middle_bounds.x(),
            unpinned_scroll->GetVisibleRect().x() + left_margin);

  // Trailing collapsed group header must clear the right shadow over its
  // trailing padding.
  views::View* last_header = get_header(model->count() - 1);
  const gfx::Rect last_bounds = bounds_in_contents(last_header);
  ASSERT_LT(last_bounds.right(), unpinned_scroll->contents()->width());
  unpinned_scroll->ScrollToOffset(gfx::PointF(0, 0));
  last_header->ScrollViewToVisible();
  EXPECT_LE(last_bounds.right(),
            unpinned_scroll->GetVisibleRect().right() -
                HorizontalTabStripOverflowIndicatorView::kShadowThickness);
}

// Verifies that TabScrollButtonContainer's scroll buttons pass top-edge clicks
// through to the window caption when restored, extend hit-testing to y=0 for
// Fitts's law (including click-to-scroll in both directions) when maximized or
// fullscreen, and mirror properly under RTL (https://crbug.com/584340829).
IN_PROC_BROWSER_TEST_F(HorizontalTabStripViewLayoutBrowserTest,
                       ScrollButtonsTopEdgeHitTestFittsLaw) {
#if BUILDFLAG(IS_LINUX)
  // System titlebars on Linux make IsFrameCondensed() true even when restored.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUseCustomChromeFrame,
                                                  true);
#endif
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  views::Widget* const browser_widget = browser_view->GetWidget();
  {
    gfx::Rect bounds = browser_widget->GetWindowBoundsInScreen();
    bounds.set_width(500);
    ui_test_utils::SetAndWaitForBounds(*browser(), bounds);
    browser_widget->LayoutRootViewIfNecessary();
  }
  AddTabsUntilScrollable();

  HorizontalTabStripRegionViewNew* const region_view = GetTabStripRegionView();
  TabStripView* const tab_strip_view = GetTabStripView();
  ASSERT_NE(region_view, nullptr);
  ASSERT_NE(tab_strip_view, nullptr);
  TabScrollButtonContainer* const scroll_buttons =
      tab_strip_view->GetScrollButtonContainer();
  ASSERT_NE(scroll_buttons, nullptr);
  ASSERT_TRUE(scroll_buttons->GetVisible());
  BrowserFrameView* const frame_view =
      browser_view->browser_widget()->GetFrameView();
  ASSERT_NE(frame_view, nullptr);
  ASSERT_FALSE(frame_view->IsFrameCondensed());

  auto [start_button, end_button] = GetScrollButtons(scroll_buttons);
  ASSERT_NE(start_button, nullptr);
  ASSERT_NE(end_button, nullptr);

  // Restored window: top vertical border insets (y=0..5) must fall through to
  // the window caption rather than hitting the scroll buttons.
  ExpectScrollButtonsTopEdgeHitTest(region_view, scroll_buttons, start_button,
                                    end_button, /*condensed=*/false,
                                    "restored");

  // Maximized window (IsFrameCondensed()): wait for async Wayland/X11 bounds
  // configure to settle, keep the strip overflowing, and verify top-edge
  // hit-testing and click-to-scroll in both directions.
  {
    auto widget_waiter =
        ui_test_utils::CreateAsyncWidgetRequestWaiter(*browser());
    browser_widget->Maximize();
    EXPECT_TRUE(ui_test_utils::WaitForMaximized(browser()));
    widget_waiter.Wait();
  }
  ASSERT_TRUE(browser_widget->IsMaximized());
  views::test::RunScheduledLayout(browser_widget);
  // Maximizing widens the window, so ensure the tab strip still overflows.
  AddTabsUntilScrollable();
  ASSERT_TRUE(frame_view->IsFrameCondensed());
  ASSERT_TRUE(scroll_buttons->GetVisible());
  ASSERT_FALSE(start_button->GetEnabled());
  ASSERT_TRUE(end_button->GetEnabled());

  ExpectScrollButtonsTopEdgeHitTest(region_view, scroll_buttons, start_button,
                                    end_button, /*condensed=*/true,
                                    "maximized");

  // Click at y=0 above end_button to scroll forward, then at y=0 above
  // start_button to scroll back.
  views::ScrollView* const unpinned_scroll =
      tab_strip_view->unpinned_tabs_scroll_view();
  ASSERT_EQ(unpinned_scroll->CurrentOffset().x(), 0.0f);
  ClickAtRootPoint(browser_widget,
                   ConvertPoint(scroll_buttons, browser_widget->GetRootView(),
                                TopEdgeInContainer(end_button)));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return unpinned_scroll->CurrentOffset().x() > 0.0f; }));
  ASSERT_TRUE(start_button->GetEnabled());

  const float scrolled_x = unpinned_scroll->CurrentOffset().x();
  ClickAtRootPoint(browser_widget,
                   ConvertPoint(scroll_buttons, browser_widget->GetRootView(),
                                TopEdgeInContainer(start_button)));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return unpinned_scroll->CurrentOffset().x() < scrolled_x; }));

  // Condensed fullscreen: verify top-edge hit-testing still targets the scroll
  // buttons (including macOS overlay widget reparenting).
  BrowserWindowFullscreenController::From(browser())
      ->set_should_hide_ui_for_fullscreen_for_testing(false);
  {
    auto widget_waiter =
        ui_test_utils::CreateAsyncWidgetRequestWaiter(*browser());
    ui_test_utils::ToggleFullscreenModeAndWait(browser());
    widget_waiter.Wait();
  }
#if BUILDFLAG(IS_CHROMEOS)
  // Prevent TopContainerView from sliding out in ChromeOS immersive mode.
  std::unique_ptr<ImmersiveRevealedLock> revealed_lock =
      ImmersiveModeController::From(browser())->GetRevealedLock(
          ImmersiveModeController::ANIMATE_REVEAL_NO);
#endif
  // Re-fetch widget and flush layout on both BrowserView and the tab strip's
  // widget because macOS fullscreen moves the tab strip into an overlay.
  views::Widget* const fullscreen_widget = scroll_buttons->GetWidget();
  views::test::RunScheduledLayout(browser_view);
  views::test::RunScheduledLayout(fullscreen_widget);
  AddTabsUntilScrollable();
  ASSERT_TRUE(frame_view->IsFrameCondensed());
  ASSERT_TRUE(scroll_buttons->GetVisible());

  ExpectScrollButtonsTopEdgeHitTest(region_view, scroll_buttons, start_button,
                                    end_button, /*condensed=*/true,
                                    "fullscreen");

  // Condensed RTL: verify mirrored button positions keep top-edge hit-testing.
  {
    base::i18n::ScopedRTLForTesting scoped_rtl(true);
    tab_strip_view->InvalidateLayout();
    views::test::RunScheduledLayout(fullscreen_widget);
    ASSERT_NE(scroll_buttons->GetMirroredX(), scroll_buttons->x());
    ExpectScrollButtonsTopEdgeHitTest(region_view, scroll_buttons, start_button,
                                      end_button, /*condensed=*/true,
                                      "condensed RTL");
  }
}
