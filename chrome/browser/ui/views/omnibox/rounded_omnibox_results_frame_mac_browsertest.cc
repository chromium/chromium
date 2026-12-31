// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/rounded_omnibox_results_frame.h"

#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_handler.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace {

// Records mouse press events dispatched to a widget's RootView and stops
// propagation so synthetic test events do not mutate browser state.
class ScopedMousePressRecorder : public ui::EventHandler {
 public:
  explicit ScopedMousePressRecorder(views::Widget* widget)
      : root_view_(widget->GetRootView()) {
    root_view_->AddPreTargetHandler(this);
  }
  ScopedMousePressRecorder(const ScopedMousePressRecorder&) = delete;
  ScopedMousePressRecorder& operator=(const ScopedMousePressRecorder&) = delete;
  ~ScopedMousePressRecorder() override {
    root_view_->RemovePreTargetHandler(this);
  }

  void OnMouseEvent(ui::MouseEvent* event) override {
    if (event->type() == ui::EventType::kMousePressed) {
      ++press_count_;
    }
    event->StopPropagation();
  }

  int press_count() const { return press_count_; }

 private:
  raw_ptr<views::View> root_view_;
  int press_count_ = 0;
};

// Temporarily adds a full-bounds child view to an overlay widget's contents
// view so OverlayViewTargeterDelegate hit-tests events within the overlay, and
// hides the overlay widget on destruction.
class ScopedOverlayHitTarget {
 public:
  explicit ScopedOverlayHitTarget(views::Widget* overlay_widget)
      : overlay_widget_(overlay_widget),
        contents_view_(overlay_widget->GetContentsView()) {
    hit_target_ = contents_view_->AddChildView(std::make_unique<views::View>());
    hit_target_->SetBoundsRect(gfx::Rect(contents_view_->size()));
  }
  ScopedOverlayHitTarget(const ScopedOverlayHitTarget&) = delete;
  ScopedOverlayHitTarget& operator=(const ScopedOverlayHitTarget&) = delete;
  ~ScopedOverlayHitTarget() {
    contents_view_->RemoveChildViewT(hit_target_.ExtractAsDangling());
    overlay_widget_->Hide();
  }

 private:
  raw_ptr<views::Widget> overlay_widget_;
  raw_ptr<views::View> contents_view_;
  raw_ptr<views::View> hit_target_;
};

class RoundedOmniboxResultsFrameMacBrowserTest : public InProcessBrowserTest {
 protected:
  struct PopupHarness {
    PopupHarness() = default;
    PopupHarness(PopupHarness&&) = default;
    PopupHarness& operator=(PopupHarness&&) = default;
    ~PopupHarness() {
      frame = nullptr;
      if (widget && !widget->IsClosed()) {
        widget->CloseNow();
      }
    }

    std::unique_ptr<views::Widget> widget;
    raw_ptr<RoundedOmniboxResultsFrame> frame = nullptr;
  };

  PopupHarness CreatePopupAttachedToOverlay(BrowserView* browser_view,
                                            const gfx::Rect& bounds) {
    PopupHarness harness;
    harness.widget = std::make_unique<views::Widget>();
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_POPUP);
    params.parent = browser_view->overlay_widget()->GetNativeView();
    params.bounds = bounds;
    RoundedOmniboxResultsFrame::OnBeforeWidgetInit(&params,
                                                   harness.widget.get());
    harness.widget->Init(std::move(params));
    harness.frame = harness.widget->SetContentsView(
        std::make_unique<RoundedOmniboxResultsFrame>(
            new views::View(), browser_view->GetLocationBar(),
            /*forward_mouse_events=*/true));
    harness.widget->SetBounds(bounds);
    harness.widget->ShowInactive();
    harness.widget->LayoutRootViewIfNecessary();
    return harness;
  }

  void DispatchMouseClickAtScreenPoint(RoundedOmniboxResultsFrame* frame,
                                       const gfx::Point& screen_point) {
    gfx::Point local_point = screen_point;
    views::View::ConvertPointFromScreen(frame, &local_point);
    const gfx::PointF location(local_point);
    ui::MouseEvent press(ui::EventType::kMousePressed, location, location,
                         base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    frame->OnMouseEvent(&press);
    ui::MouseEvent release(ui::EventType::kMouseReleased, location, location,
                           base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                           ui::EF_LEFT_MOUSE_BUTTON);
    frame->OnMouseEvent(&release);
  }
};

// Verifies that shadow-area mouse events only route to `tab_overlay_widget()`
// when it is visible, and otherwise fall through to `overlay_widget()` (e.g.
// when vertical tabs are active and `tab_overlay_widget()` is hidden).
IN_PROC_BROWSER_TEST_F(RoundedOmniboxResultsFrameMacBrowserTest,
                       ShadowEventsRouteToOverlayWhenTabOverlayIsHidden) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::Widget* overlay_widget = browser_view->overlay_widget();
  views::Widget* tab_overlay_widget = browser_view->tab_overlay_widget();
  ASSERT_TRUE(overlay_widget);
  ASSERT_TRUE(tab_overlay_widget);

  const gfx::Rect browser_bounds = browser_view->GetBoundsInScreen();
  const gfx::Rect overlay_bounds(browser_bounds.origin(), gfx::Size(100, 20));
  const gfx::Point shadow_point = overlay_bounds.CenterPoint();
  ASSERT_FALSE(
      browser_view->GetLocationBar()->BoundsInScreen().Contains(shadow_point));
  gfx::Point contents_point = shadow_point;
  views::View::ConvertPointFromScreen(browser_view->contents_container(),
                                      &contents_point);
  ASSERT_FALSE(
      browser_view->contents_container()->HitTestPoint(contents_point));

  overlay_widget->SetBounds(overlay_bounds);
  overlay_widget->Show();
  overlay_widget->LayoutRootViewIfNecessary();
  ASSERT_EQ(overlay_widget->GetContentsView()->size(), overlay_bounds.size());

  tab_overlay_widget->SetBounds(overlay_bounds);
  tab_overlay_widget->Show();
  tab_overlay_widget->LayoutRootViewIfNecessary();
  ASSERT_TRUE(tab_overlay_widget->IsVisible());
  ASSERT_EQ(tab_overlay_widget->GetContentsView()->size(),
            overlay_bounds.size());

  ScopedOverlayHitTarget overlay_hit_target(overlay_widget);
  ScopedOverlayHitTarget tab_overlay_hit_target(tab_overlay_widget);
  ScopedMousePressRecorder overlay_recorder(overlay_widget);
  ScopedMousePressRecorder tab_overlay_recorder(tab_overlay_widget);
  ScopedMousePressRecorder browser_recorder(browser_view->GetWidget());
  PopupHarness popup =
      CreatePopupAttachedToOverlay(browser_view, browser_bounds);

  DispatchMouseClickAtScreenPoint(popup.frame, shadow_point);

  EXPECT_EQ(1, tab_overlay_recorder.press_count());
  EXPECT_EQ(0, overlay_recorder.press_count());
  EXPECT_EQ(0, browser_recorder.press_count());

  tab_overlay_widget->Hide();
  ASSERT_FALSE(tab_overlay_widget->IsVisible());

  DispatchMouseClickAtScreenPoint(popup.frame, shadow_point);

  EXPECT_EQ(1, tab_overlay_recorder.press_count());
  EXPECT_EQ(1, overlay_recorder.press_count());
  EXPECT_EQ(0, browser_recorder.press_count());
}

IN_PROC_BROWSER_TEST_F(RoundedOmniboxResultsFrameMacBrowserTest,
                       LocationBarAndContentsEventsRouteToExpectedWidgets) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::Widget* overlay_widget = browser_view->overlay_widget();
  views::Widget* tab_overlay_widget = browser_view->tab_overlay_widget();
  ASSERT_TRUE(overlay_widget);
  ASSERT_TRUE(tab_overlay_widget);

  const gfx::Rect browser_bounds = browser_view->GetBoundsInScreen();
  const gfx::Rect location_bar_bounds =
      browser_view->GetLocationBar()->BoundsInScreen();
  const gfx::Rect contents_bounds =
      browser_view->contents_container()->GetBoundsInScreen();
  ASSERT_FALSE(location_bar_bounds.IsEmpty());
  ASSERT_FALSE(contents_bounds.IsEmpty());
  const gfx::Point location_bar_point = location_bar_bounds.CenterPoint();
  const gfx::Point contents_point = contents_bounds.CenterPoint();

  overlay_widget->SetBounds(location_bar_bounds);
  overlay_widget->Show();
  overlay_widget->LayoutRootViewIfNecessary();
  ASSERT_EQ(overlay_widget->GetContentsView()->size(),
            location_bar_bounds.size());

  tab_overlay_widget->SetBounds(location_bar_bounds);
  tab_overlay_widget->Show();
  tab_overlay_widget->LayoutRootViewIfNecessary();
  ASSERT_TRUE(tab_overlay_widget->IsVisible());
  ASSERT_EQ(tab_overlay_widget->GetContentsView()->size(),
            location_bar_bounds.size());

  ScopedOverlayHitTarget overlay_hit_target(overlay_widget);
  ScopedOverlayHitTarget tab_overlay_hit_target(tab_overlay_widget);
  ScopedMousePressRecorder overlay_recorder(overlay_widget);
  ScopedMousePressRecorder tab_overlay_recorder(tab_overlay_widget);
  ScopedMousePressRecorder browser_recorder(browser_view->GetWidget());
  PopupHarness popup =
      CreatePopupAttachedToOverlay(browser_view, browser_bounds);

  DispatchMouseClickAtScreenPoint(popup.frame, location_bar_point);
  DispatchMouseClickAtScreenPoint(popup.frame, contents_point);

  EXPECT_EQ(1, overlay_recorder.press_count());
  EXPECT_EQ(0, tab_overlay_recorder.press_count());
  EXPECT_EQ(1, browser_recorder.press_count());
}

// Verifies that when vertical tabs are active and `tab_overlay_widget()` is
// hidden, shadow events over the vertical tab strip below `overlay_widget()`
// route to the browser widget, while events within `overlay_widget()` (e.g.
// when the overlay hovers over the vertical tab strip in autohide mode) stay
// routed to `overlay_widget()`.
IN_PROC_BROWSER_TEST_F(
    RoundedOmniboxResultsFrameMacBrowserTest,
    VerticalTabStripShadowEventsRouteToBrowserWidgetBelowOverlay) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::Widget* overlay_widget = browser_view->overlay_widget();
  views::Widget* tab_overlay_widget = browser_view->tab_overlay_widget();
  ASSERT_TRUE(overlay_widget);
  ASSERT_TRUE(tab_overlay_widget);

  auto* state_controller =
      tabs::VerticalTabStripStateController::From(browser());
  ASSERT_TRUE(state_controller);
  state_controller->SetVerticalTabsEnabled(true);
  RunScheduledLayouts();
  ASSERT_TRUE(browser_view->ShouldDrawVerticalTabStrip());

  views::View* vertical_tab_strip = browser_view->tab_strip_view();
  ASSERT_TRUE(vertical_tab_strip);
  ASSERT_TRUE(vertical_tab_strip->IsDrawn());
  ASSERT_EQ(vertical_tab_strip->GetWidget(), browser_view->GetWidget());
  const gfx::Rect vts_bounds = vertical_tab_strip->GetBoundsInScreen();
  ASSERT_GT(vts_bounds.width(), 0);
  ASSERT_GT(vts_bounds.height(), 80);

  const gfx::Rect overlay_bounds(vts_bounds.x(), vts_bounds.y(),
                                 vts_bounds.width(), 40);
  const gfx::Point below_overlay_point(vts_bounds.CenterPoint().x(),
                                       overlay_bounds.bottom());
  const gfx::Point inside_overlay_point(vts_bounds.CenterPoint().x(),
                                        overlay_bounds.bottom() - 1);
  ASSERT_TRUE(vts_bounds.Contains(below_overlay_point));
  ASSERT_TRUE(overlay_bounds.Contains(inside_overlay_point));
  ASSERT_FALSE(browser_view->GetLocationBar()->BoundsInScreen().Contains(
      below_overlay_point));
  ASSERT_FALSE(browser_view->GetLocationBar()->BoundsInScreen().Contains(
      inside_overlay_point));

  gfx::Point contents_check = below_overlay_point;
  views::View::ConvertPointFromScreen(browser_view->contents_container(),
                                      &contents_check);
  ASSERT_FALSE(
      browser_view->contents_container()->HitTestPoint(contents_check));
  contents_check = inside_overlay_point;
  views::View::ConvertPointFromScreen(browser_view->contents_container(),
                                      &contents_check);
  ASSERT_FALSE(
      browser_view->contents_container()->HitTestPoint(contents_check));

  overlay_widget->SetBounds(overlay_bounds);
  overlay_widget->Show();
  overlay_widget->LayoutRootViewIfNecessary();
  ASSERT_TRUE(overlay_widget->IsVisible());
  ASSERT_EQ(overlay_widget->GetWindowBoundsInScreen(), overlay_bounds);
  ASSERT_EQ(overlay_widget->GetContentsView()->size(), overlay_bounds.size());
  ASSERT_FALSE(tab_overlay_widget->IsVisible());

  ScopedOverlayHitTarget overlay_hit_target(overlay_widget);
  ScopedMousePressRecorder overlay_recorder(overlay_widget);
  ScopedMousePressRecorder tab_overlay_recorder(tab_overlay_widget);
  ScopedMousePressRecorder browser_recorder(browser_view->GetWidget());
  PopupHarness popup = CreatePopupAttachedToOverlay(
      browser_view, browser_view->GetBoundsInScreen());

  DispatchMouseClickAtScreenPoint(popup.frame, below_overlay_point);

  EXPECT_EQ(1, browser_recorder.press_count());
  EXPECT_EQ(0, overlay_recorder.press_count());
  EXPECT_EQ(0, tab_overlay_recorder.press_count());

  DispatchMouseClickAtScreenPoint(popup.frame, inside_overlay_point);

  EXPECT_EQ(1, browser_recorder.press_count());
  EXPECT_EQ(1, overlay_recorder.press_count());
  EXPECT_EQ(0, tab_overlay_recorder.press_count());
}

}  // namespace
