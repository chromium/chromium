// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"

#include <memory>

#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

#if defined(USE_AURA)
#include "ui/aura/test/test_cursor_client.h"
#include "ui/aura/window.h"
#endif

TEST(TabStripUtilsTest, ViewLayerLivesWhileAnyReferenceIsHeld) {
  views::View view;
  ASSERT_EQ(view.layer(), nullptr);

  AcquireViewLayer(&view);
  EXPECT_NE(view.layer(), nullptr);

  // A second holder does not create a second layer.
  ui::Layer* const layer = view.layer();
  AcquireViewLayer(&view);
  EXPECT_EQ(view.layer(), layer);

  // Releasing one of two references keeps the layer.
  ReleaseViewLayer(&view);
  EXPECT_EQ(view.layer(), layer);

  // Releasing the last reference destroys it.
  ReleaseViewLayer(&view);
  EXPECT_EQ(view.layer(), nullptr);

  // The count starts over once it reaches zero.
  AcquireViewLayer(&view);
  EXPECT_NE(view.layer(), nullptr);
  ReleaseViewLayer(&view);
  EXPECT_EQ(view.layer(), nullptr);
}

class TabStripUtilsHoverTest : public views::ViewsTestBase {
 public:
  void SetUp() override {
    views::ViewsTestBase::SetUp();
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    view_ = widget_->SetContentsView(std::make_unique<views::View>());
    widget_->SetBounds(gfx::Rect(0, 0, 100, 40));
    view_->SetBounds(0, 0, 100, 40);
    widget_->Show();
  }

  void TearDown() override {
    view_ = nullptr;
    widget_.reset();
    views::ViewsTestBase::TearDown();
  }

 protected:
  views::Widget* widget() { return widget_.get(); }
  views::View* view() { return view_; }

 private:
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::View> view_ = nullptr;
};

TEST_F(TabStripUtilsHoverTest, IgnoresTouchSynthesizedEvents) {
  const gfx::Point center(50, 20);
  const ui::MouseEvent touch_event(ui::EventType::kMouseMoved, center, center,
                                   ui::EventTimeForNow(), ui::EF_FROM_TOUCH, 0);
  const ui::MouseEvent mouse_event(ui::EventType::kMouseMoved, center, center,
                                   ui::EventTimeForNow(), 0, 0);

  EXPECT_TRUE(ShouldIgnoreTabHoverEvent(
      *view(), TabStripOrientation::kHorizontal, touch_event));
  EXPECT_TRUE(ShouldIgnoreTabHoverEvent(*view(), TabStripOrientation::kVertical,
                                        touch_event));
  EXPECT_FALSE(ShouldIgnoreTabHoverEvent(
      *view(), TabStripOrientation::kHorizontal, mouse_event));
}

#if defined(USE_AURA)
TEST_F(TabStripUtilsHoverTest, IgnoresWhenWidgetMouseEventsDisabled) {
  aura::test::TestCursorClient cursor_client(
      widget()->GetNativeWindow()->GetRootWindow());
  const gfx::Point center(50, 20);
  const ui::MouseEvent mouse_event(ui::EventType::kMouseMoved, center, center,
                                   ui::EventTimeForNow(), 0, 0);

  cursor_client.DisableMouseEvents();
  ASSERT_FALSE(widget()->IsMouseEventsEnabled());

  EXPECT_TRUE(ShouldIgnoreTabHoverEvent(
      *view(), TabStripOrientation::kHorizontal, mouse_event));

  cursor_client.EnableMouseEvents();
  ASSERT_TRUE(widget()->IsMouseEventsEnabled());

  EXPECT_FALSE(ShouldIgnoreTabHoverEvent(
      *view(), TabStripOrientation::kHorizontal, mouse_event));
}
#endif  // defined(USE_AURA)

TEST_F(TabStripUtilsHoverTest, HorizontalBottomDeadzoneMatchesPlatform) {
  constexpr int kHoverCardOverlap = 6;
  const gfx::Point above_deadzone(50, view()->height() - kHoverCardOverlap - 1);
  const gfx::Point deadzone_top(50, view()->height() - kHoverCardOverlap);
  const gfx::Point bottom_edge(50, view()->height() - 1);
  auto make_move = [](const gfx::Point& point) {
    return ui::MouseEvent(ui::EventType::kMouseMoved, point, point,
                          ui::EventTimeForNow(), 0, 0);
  };

  EXPECT_FALSE(ShouldIgnoreTabHoverEvent(
      *view(), TabStripOrientation::kHorizontal, make_move(above_deadzone)));
  EXPECT_FALSE(ShouldIgnoreTabHoverEvent(
      *view(), TabStripOrientation::kVertical, make_move(bottom_edge)));

  constexpr bool kExpectDeadzone =
      BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS);
  EXPECT_EQ(kExpectDeadzone,
            ShouldIgnoreTabHoverEvent(*view(), TabStripOrientation::kHorizontal,
                                      make_move(deadzone_top)));
  EXPECT_EQ(kExpectDeadzone,
            ShouldIgnoreTabHoverEvent(*view(), TabStripOrientation::kHorizontal,
                                      make_move(bottom_edge)));
}
