// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_event_source.h"

#include <linux/input.h>

#include <algorithm>

#include "base/memory/raw_ptr.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/ozone/common/features.h"
#include "ui/ozone/platform/wayland/host/wayland_seat.h"
#include "ui/ozone/platform/wayland/test/mock_pointer.h"
#include "ui/ozone/platform/wayland/test/mock_surface.h"
#include "ui/ozone/platform/wayland/test/test_keyboard.h"
#include "ui/ozone/platform/wayland/test/test_touch.h"
#include "ui/ozone/platform/wayland/test/wayland_test.h"
#include "ui/ozone/test/mock_platform_window_delegate.h"
#include "ui/platform_window/extensions/wayland_extension.h"

using ::testing::_;
using ::testing::Values;

namespace ui {

namespace {

constexpr gfx::Rect kDefaultBounds(0, 0, 100, 100);

namespace {

struct FeatureState {
  bool dispatch_mouse_events_on_frame_event = false;
  bool dispatch_touch_events_on_frame_event = false;
};

}  // namespace

}  // namespace

class WaylandEventSourceTest
    : public ::testing::WithParamInterface<FeatureState>,
      public WaylandTestSimple {
 public:
  void SetUp() override {
    CHECK(!std::ranges::contains(
        enabled_features_,
        base::test::FeatureRef(kDispatchPointerEventsOnFrameEvent)));
    CHECK(!std::ranges::contains(
        disabled_features_,
        base::test::FeatureRef(kDispatchPointerEventsOnFrameEvent)));
    if (GetParam().dispatch_mouse_events_on_frame_event) {
      enabled_features_.push_back(kDispatchPointerEventsOnFrameEvent);
    } else {
      disabled_features_.push_back(kDispatchPointerEventsOnFrameEvent);
    }

    if (GetParam().dispatch_touch_events_on_frame_event) {
      enabled_features_.push_back(kDispatchTouchEventsOnFrameEvent);
    } else {
      disabled_features_.push_back(kDispatchTouchEventsOnFrameEvent);
    }

    WaylandTestSimple::SetUp();

    pointer_delegate_ = connection_->event_source();
    ASSERT_TRUE(pointer_delegate_);
  }

  void TearDown() override {
    if (GetParam().dispatch_touch_events_on_frame_event) {
      CHECK(enabled_features_.back() == kDispatchTouchEventsOnFrameEvent);
      enabled_features_.pop_back();
    } else {
      CHECK(disabled_features_.back() == kDispatchTouchEventsOnFrameEvent);
      disabled_features_.pop_back();
    }

    if (GetParam().dispatch_mouse_events_on_frame_event) {
      CHECK(enabled_features_.back() == kDispatchPointerEventsOnFrameEvent);
      enabled_features_.pop_back();
    } else {
      CHECK(disabled_features_.back() == kDispatchPointerEventsOnFrameEvent);
      disabled_features_.pop_back();
    }
  }

 protected:
  base::test::ScopedFeatureList features_;
  raw_ptr<WaylandPointer::Delegate> pointer_delegate_ = nullptr;
};

// Verify WaylandEventSource properly manages its internal state as pointer
// button events are sent. More specifically - pointer flags.
TEST_P(WaylandEventSourceTest, CheckPointerButtonHandling) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });
  ASSERT_TRUE(connection_->seat()->pointer());

  EXPECT_FALSE(pointer_delegate_->IsPointerButtonPressed(EF_LEFT_MOUSE_BUTTON));
  EXPECT_FALSE(
      pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));
  EXPECT_FALSE(
      pointer_delegate_->IsPointerButtonPressed(EF_MIDDLE_MOUSE_BUTTON));
  EXPECT_FALSE(pointer_delegate_->IsPointerButtonPressed(EF_BACK_MOUSE_BUTTON));
  EXPECT_FALSE(
      pointer_delegate_->IsPointerButtonPressed(EF_FORWARD_MOUSE_BUTTON));

  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(2);

  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface, 0, 0);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_LEFT_MOUSE_BUTTON));

  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(1);

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_RIGHT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));

  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(2);
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_RELEASED);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_RIGHT,
                           WL_POINTER_BUTTON_STATE_RELEASED);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_FALSE(pointer_delegate_->IsPointerButtonPressed(EF_LEFT_MOUSE_BUTTON));
  EXPECT_FALSE(
      pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));
}

// Verify WaylandEventSource properly manages its internal state as pointer
// button events are sent. More specifically - pointer flags.
TEST_P(WaylandEventSourceTest, DeleteBeforeTouchFrame) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_TOUCH);
  });
  ASSERT_TRUE(connection_->seat()->touch());

  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window1 = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                               kDefaultBounds, &delegate);

  PostToServerAndWait([surface_id = window1->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const touch = server->seat()->touch()->resource();

    wl_touch_send_down(touch, server->GetNextSerial(), server->GetNextTime(),
                       surface, /*id=*/0, 0, 0);
    wl_touch_send_down(touch, server->GetNextSerial(), server->GetNextTime(),
                       surface, /*id=*/1, 0, 0);
  });

  // Removing the target during touch event sequence should not cause crash.
  window1.reset();

  EXPECT_CALL(delegate, DispatchEvent(_)).Times(0);

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* const touch = server->seat()->touch()->resource();

    wl_touch_send_frame(touch);
  });
}

// Verify WaylandEventSource ignores release events for mouse buttons that
// aren't pressed. Regression test for crbug.com/1376393.
TEST_P(WaylandEventSourceTest, IgnoreReleaseWithoutPress) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });
  ASSERT_TRUE(connection_->seat()->pointer());

  // The only event the delegate should capture is when the pointer enters the
  // surface.
  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(1);
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface, 0, 0);
    wl_pointer_send_frame(pointer);

    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_RELEASED);
    wl_pointer_send_frame(pointer);
  });
}

TEST_P(WaylandEventSourceTest, ReleasesAllPressedPointerButtons) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });
  ASSERT_TRUE(connection_->seat()->pointer());

  EXPECT_FALSE(pointer_delegate_->IsPointerButtonPressed(EF_LEFT_MOUSE_BUTTON));
  EXPECT_FALSE(
      pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));
  EXPECT_FALSE(
      pointer_delegate_->IsPointerButtonPressed(EF_MIDDLE_MOUSE_BUTTON));

  // Dispatch enter, left, right and middle press pointer events.
  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(4);
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface, 0, 0);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_RIGHT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_MIDDLE,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
  });

  // Left, right and middle mouse buttons should register as pressed.
  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_LEFT_MOUSE_BUTTON));
  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));
  EXPECT_TRUE(
      pointer_delegate_->IsPointerButtonPressed(EF_MIDDLE_MOUSE_BUTTON));

  // Verify release buttons are synthesized for mouse pressed events.
  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(3);
  pointer_delegate_->ReleasePressedPointerButtons(window_.get(),
                                                  base::TimeTicks::Now());

  EXPECT_FALSE(pointer_delegate_->IsPointerButtonPressed(EF_LEFT_MOUSE_BUTTON));
  EXPECT_FALSE(
      pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));
  EXPECT_FALSE(
      pointer_delegate_->IsPointerButtonPressed(EF_MIDDLE_MOUSE_BUTTON));
}

// Verify that pressed buttons are released when pointer focus is lost and not
// regained within the same frame (e.g. focus goes to the compositor's own UI).
TEST_P(WaylandEventSourceTest, SyntheticReleaseOnFocusLoss) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });
  ASSERT_TRUE(connection_->seat()->pointer());

  // Enter and press the right mouse button.
  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(2);
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface, 0, 0);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_RIGHT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));

  // Leave with no subsequent enter in the same frame — the button should be
  // synthetically released at the frame event.
  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(testing::AtLeast(1));
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_leave(pointer, server->GetNextSerial(), surface);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_FALSE(
      pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));
}

// Verify that pressed buttons are NOT synthetically released when pointer focus
// leaves and enters within the same frame.
// Regression test for https://crbug.com/500653052.
TEST_P(WaylandEventSourceTest, NoSyntheticReleaseOnIntraClientFocusChange) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });
  ASSERT_TRUE(connection_->seat()->pointer());

  // Enter and press the right mouse button.
  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(2);
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface, 0, 0);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_RIGHT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));

  // Leave and re-enter (same surface for simplicity) within the same frame.
  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(testing::AtLeast(1));
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_leave(pointer, server->GetNextSerial(), surface);
    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface, 0, 0);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));
}

// Verify that pressed buttons are NOT synthetically released when pointer focus
// leaves while a popup (e.g., a menu) is capturing the pointer, including when
// leaving the popup itself (e.g., moving into a submenu or back to the parent).
// Regression test for https://crbug.com/500653052.
TEST_P(WaylandEventSourceTest, NoSyntheticReleaseWhileMenuHasCapture) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });
  ASSERT_TRUE(connection_->seat()->pointer());

  // Enter and press the right mouse button.
  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(2);
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface, 0, 0);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_RIGHT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));

  // A menu popup opens and takes capture.
  MockWaylandPlatformWindowDelegate menu_delegate(connection_.get());
  auto menu_window = CreateWaylandWindowWithParams(
      PlatformWindowType::kMenu, gfx::Rect(10, 10, 100, 100), &menu_delegate,
      window_->GetWidget());
  ASSERT_TRUE(menu_window);
  ASSERT_TRUE(menu_window->AsWaylandPopup());
  menu_window->SetCapture();
  ASSERT_TRUE(menu_window->HasCapture());

  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(testing::AnyNumber());
  EXPECT_CALL(menu_delegate, DispatchEvent(_)).Times(testing::AnyNumber());
  PostToServerAndWait(
      [window_surface_id = window_->root_surface()->get_surface_id(),
       menu_surface_id = menu_window->root_surface()->get_surface_id()](
          wl::TestWaylandServerThread* server) {
        auto* const window_surface =
            server->GetObject<wl::MockSurface>(window_surface_id)->resource();
        auto* const menu_surface =
            server->GetObject<wl::MockSurface>(menu_surface_id)->resource();
        auto* const pointer = server->seat()->pointer()->resource();

        // Leaving the parent window in a separate frame from entering the menu
        // must keep the button pressed.
        wl_pointer_send_leave(pointer, server->GetNextSerial(), window_surface);
        wl_pointer_send_frame(pointer);
        wl_pointer_send_enter(pointer, server->GetNextSerial(), menu_surface, 0,
                              0);
        wl_pointer_send_frame(pointer);
        // Leaving the capturing menu popup itself (e.g. moving into a submenu
        // or back to the parent) must also keep the button pressed.
        wl_pointer_send_leave(pointer, server->GetNextSerial(), menu_surface);
        wl_pointer_send_frame(pointer);
      });

  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));

  menu_window->ReleaseCapture();
  menu_window->Hide();
  SyncDisplay();
}

// Verify that pressed buttons ARE synthetically released when pointer focus
// leaves a toplevel window that holds press capture (e.g., entering GNOME
// Overview while holding a mouse button over web contents or Views controls).
// Regression test for https://crbug.com/474583525.
TEST_P(WaylandEventSourceTest,
       SyntheticReleaseOnFocusLossWhileToplevelHasCapture) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });
  ASSERT_TRUE(connection_->seat()->pointer());

  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(2);
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface, 0, 0);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_LEFT_MOUSE_BUTTON));

  // Web contents and Views controls set capture on the toplevel on press.
  window_->SetCapture();
  ASSERT_TRUE(window_->HasCapture());

  bool saw_synthesized_release = false;
  EXPECT_CALL(delegate_, DispatchEvent(_)).WillRepeatedly([&](Event* event) {
    if (event->type() == EventType::kMouseReleased &&
        (event->flags() & EF_IS_SYNTHESIZED) &&
        (event->AsMouseEvent()->changed_button_flags() &
         EF_LEFT_MOUSE_BUTTON)) {
      saw_synthesized_release = true;
    }
  });
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();

    wl_pointer_send_leave(pointer, server->GetNextSerial(), surface);
    wl_pointer_send_frame(pointer);
  });

  EXPECT_TRUE(saw_synthesized_release);
  EXPECT_FALSE(pointer_delegate_->IsPointerButtonPressed(EF_LEFT_MOUSE_BUTTON));
  EXPECT_EQ(nullptr,
            connection_->window_manager()->GetCurrentPointerFocusedWindow());

  window_->ReleaseCapture();
}

TEST_P(WaylandEventSourceTest, TabletToolProximityInUAF) {
  auto* event_source = connection_->event_source();

  // Create two windows.
  MockWaylandPlatformWindowDelegate delegate1(connection_.get());
  auto window1 = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                               kDefaultBounds, &delegate1);

  MockWaylandPlatformWindowDelegate delegate2(connection_.get());
  auto window2 = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                               kDefaultBounds, &delegate2);

  // Set `window1` as focused.
  event_source->OnTabletToolProximityIn(window1.get(), gfx::PointF(), {},
                                        base::TimeTicks::Now());

  // Set up `delegate1` to destroy `window2` when it receives `kMouseExited`.
  // When `window1` is the `tablet_tool_focused_window_`, calling
  // `OnTabletToolProximityIn(window2)` will call `OnTabletToolProximityOut()`,
  // which dispatches `kMouseExited` to `window1`.

  EXPECT_CALL(delegate1, DispatchEvent(::testing::_))
      .WillOnce([&](Event* event) {
        if (event->type() == EventType::kMouseExited) {
          window2.reset();
        }
      });

  // This should not crash.
  event_source->OnTabletToolProximityIn(window2.get(), gfx::PointF(), {},
                                        base::TimeTicks::Now());
}

// A tablet tool borrows pointer focus while in proximity, and must hand it back
// when it leaves. Clearing it instead strands it: the mouse never left the
// surface, so no wl_pointer.enter follows to restore focus, and every
// subsequent mouse event is dropped for lack of a target.
TEST_P(WaylandEventSourceTest, TabletToolProximityOutRestoresPointerFocus) {
  auto* event_source = connection_->event_source();
  auto* window_manager = connection_->window_manager();

  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                              kDefaultBounds, &delegate);
  EXPECT_CALL(delegate, DispatchEvent(::testing::_))
      .Times(::testing::AnyNumber());

  // The mouse enters the window, as wl_pointer.enter would.
  event_source->OnPointerFocusChanged(window.get(), gfx::PointF(10, 10),
                                      base::TimeTicks::Now(),
                                      wl::EventDispatchPolicy::kImmediate);
  ASSERT_EQ(window.get(), window_manager->GetCurrentPointerFocusedWindow());

  // Stylus tab dragging resolves its drag origin through the pointer focused
  // window, so the tool takes pointer focus while in proximity.
  event_source->OnTabletToolProximityIn(window.get(), gfx::PointF(20, 20), {},
                                        base::TimeTicks::Now());
  EXPECT_EQ(window.get(), window_manager->GetCurrentPointerFocusedWindow());

  event_source->OnTabletToolProximityOut({}, base::TimeTicks::Now());
  EXPECT_EQ(window.get(), window_manager->GetCurrentPointerFocusedWindow());
}

// The exit event dispatched on proximity out must carry the tool's pointer
// type. Defaulting it to a mouse surfaces in Blink as a `pointerType:"mouse"`
// sample with the spec-default `pressure:0.5` at the tail of a pen stroke.
TEST_P(WaylandEventSourceTest, TabletToolProximityOutKeepsPenPointerType) {
  auto* event_source = connection_->event_source();

  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                              kDefaultBounds, &delegate);

  const PointerDetails pen(EventPointerType::kPen, /*pointer_id=*/2);
  EXPECT_CALL(delegate, DispatchEvent(::testing::_))
      .Times(::testing::AnyNumber());
  event_source->OnTabletToolProximityIn(window.get(), gfx::PointF(20, 20), pen,
                                        base::TimeTicks::Now());
  ::testing::Mock::VerifyAndClearExpectations(&delegate);

  EXPECT_CALL(delegate, DispatchEvent(::testing::_)).WillOnce([](Event* event) {
    ASSERT_TRUE(event->IsMouseEvent());
    auto* mouse_event = event->AsMouseEvent();
    EXPECT_EQ(mouse_event->type(), EventType::kMouseExited);
    EXPECT_EQ(mouse_event->pointer_details().pointer_type,
              EventPointerType::kPen);
  });
  event_source->OnTabletToolProximityOut(pen, base::TimeTicks::Now());
}

// The mirror case: with no mouse in the window, proximity out must not leave
// the tool's window holding pointer focus.
TEST_P(WaylandEventSourceTest,
       TabletToolProximityOutClearsUnownedPointerFocus) {
  auto* event_source = connection_->event_source();
  auto* window_manager = connection_->window_manager();

  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                              kDefaultBounds, &delegate);
  EXPECT_CALL(delegate, DispatchEvent(::testing::_))
      .Times(::testing::AnyNumber());

  ASSERT_EQ(nullptr, window_manager->GetCurrentPointerFocusedWindow());

  event_source->OnTabletToolProximityIn(window.get(), gfx::PointF(20, 20), {},
                                        base::TimeTicks::Now());
  EXPECT_EQ(window.get(), window_manager->GetCurrentPointerFocusedWindow());

  event_source->OnTabletToolProximityOut({}, base::TimeTicks::Now());
  EXPECT_EQ(nullptr, window_manager->GetCurrentPointerFocusedWindow());
}

// Some compositors warp the seat cursor to follow a tablet tool, emitting a
// wl_pointer.motion alongside the tool's own events. That motion must not
// inherit the tool's button state, or it reaches Blink as a mouse pointermove
// with buttons:1 and the spec-default pressure:0.5 in the middle of a stroke.
TEST_P(WaylandEventSourceTest, PointerMotionDoesNotInheritTabletToolButtons) {
  auto* event_source = connection_->event_source();

  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                              kDefaultBounds, &delegate);

  const PointerDetails pen(EventPointerType::kPen, /*pointer_id=*/2);
  EXPECT_CALL(delegate, DispatchEvent(::testing::_))
      .Times(::testing::AnyNumber());
  // The mouse is inside the window, as wl_pointer.enter would establish.
  event_source->OnPointerFocusChanged(window.get(), gfx::PointF(10, 10),
                                      base::TimeTicks::Now(),
                                      wl::EventDispatchPolicy::kImmediate);
  event_source->OnTabletToolProximityIn(window.get(), gfx::PointF(20, 20), pen,
                                        base::TimeTicks::Now());
  // Tip down: `tablet_tool_buttons_` now holds EF_LEFT_MOUSE_BUTTON.
  event_source->OnTabletToolButton(EF_LEFT_MOUSE_BUTTON, /*pressed=*/true, pen,
                                   base::TimeTicks::Now());
  ::testing::Mock::VerifyAndClearExpectations(&delegate);

  EXPECT_CALL(delegate, DispatchEvent(::testing::_)).WillOnce([](Event* event) {
    ASSERT_TRUE(event->IsMouseEvent());
    auto* mouse_event = event->AsMouseEvent();
    EXPECT_EQ(mouse_event->type(), EventType::kMouseMoved);
    EXPECT_FALSE(mouse_event->flags() & EF_LEFT_MOUSE_BUTTON);
  });
  event_source->OnPointerMotionEvent(
      gfx::PointF(30, 30), base::TimeTicks::Now(),
      wl::EventDispatchPolicy::kImmediate, /*is_synthesized=*/false);
  ::testing::Mock::VerifyAndClearExpectations(&delegate);

  // Synthesized pointer motion events (such as those generated from
  // wl_data_device.motion during a DnD session) must include
  // `tablet_tool_buttons_` so they are dispatched as kMouseDragged.
  EXPECT_CALL(delegate, DispatchEvent(::testing::_)).WillOnce([](Event* event) {
    ASSERT_TRUE(event->IsMouseEvent());
    auto* mouse_event = event->AsMouseEvent();
    EXPECT_EQ(mouse_event->type(), EventType::kMouseDragged);
    EXPECT_TRUE(mouse_event->flags() & EF_LEFT_MOUSE_BUTTON);
    EXPECT_TRUE(mouse_event->flags() & EF_IS_SYNTHESIZED);
  });
  event_source->OnPointerMotionEvent(
      gfx::PointF(40, 40), base::TimeTicks::Now(),
      wl::EventDispatchPolicy::kImmediate, /*is_synthesized=*/true);
}

// Check that if an event dispatched by ReleasePressedPointerButtons causes the
// target window to be destroyed, we don't cause a UAF or dangling pointer.
TEST_P(WaylandEventSourceTest, ReleasePressedPointerButtonsUAF) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });
  ASSERT_TRUE(connection_->seat()->pointer());

  // Record two pressed buttons so ReleasePressedPointerButtons iterates twice.
  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(::testing::AnyNumber());
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const surface =
        server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();
    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface, 0, 0);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_RIGHT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
  });
  ASSERT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_LEFT_MOUSE_BUTTON));
  ASSERT_TRUE(pointer_delegate_->IsPointerButtonPressed(EF_RIGHT_MOUSE_BUTTON));

  // Destroy the window on the first mouse release.
  EXPECT_CALL(delegate_, DispatchEvent(_))
      .WillOnce([&](Event* event) {
        EXPECT_EQ(event->type(), EventType::kMouseReleased);
        window_.reset();
      })
      .WillRepeatedly(::testing::Return());

  // Release both pressed buttons.
  pointer_delegate_->ReleasePressedPointerButtons(window_.get(),
                                                  base::TimeTicks::Now());
}

TEST_P(WaylandEventSourceTest, TabletToolButtonEvents) {
  auto* event_source = connection_->event_source();

  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                              kDefaultBounds, &delegate);

  // Set `window` as focused under tablet proximity.
  event_source->OnTabletToolProximityIn(window.get(), gfx::PointF(100, 100), {},
                                        base::TimeTicks::Now());

  // Test BTN_STYLUS press (which maps to EF_MIDDLE_MOUSE_BUTTON).
  {
    EXPECT_CALL(delegate, DispatchEvent(::testing::_))
        .WillOnce([](Event* event) {
          ASSERT_TRUE(event->IsMouseEvent());
          auto* mouse_event = event->AsMouseEvent();
          EXPECT_EQ(mouse_event->type(), EventType::kMousePressed);
          EXPECT_EQ(mouse_event->changed_button_flags(),
                    EF_MIDDLE_MOUSE_BUTTON);
          EXPECT_EQ(mouse_event->button_flags(), EF_MIDDLE_MOUSE_BUTTON);
        });

    event_source->OnTabletToolButton(EF_MIDDLE_MOUSE_BUTTON, /*pressed=*/true,
                                     {}, base::TimeTicks::Now());
    ::testing::Mock::VerifyAndClearExpectations(&delegate);
  }

  // Test BTN_STYLUS2 press (which maps to EF_RIGHT_MOUSE_BUTTON).
  {
    EXPECT_CALL(delegate, DispatchEvent(::testing::_))
        .WillOnce([](Event* event) {
          ASSERT_TRUE(event->IsMouseEvent());
          auto* mouse_event = event->AsMouseEvent();
          EXPECT_EQ(mouse_event->type(), EventType::kMousePressed);
          EXPECT_EQ(mouse_event->changed_button_flags(), EF_RIGHT_MOUSE_BUTTON);
          EXPECT_EQ(mouse_event->button_flags(),
                    EF_MIDDLE_MOUSE_BUTTON | EF_RIGHT_MOUSE_BUTTON);
        });

    event_source->OnTabletToolButton(EF_RIGHT_MOUSE_BUTTON, /*pressed=*/true,
                                     {}, base::TimeTicks::Now());
    ::testing::Mock::VerifyAndClearExpectations(&delegate);
  }

  // Test BTN_STYLUS release (EF_MIDDLE_MOUSE_BUTTON).
  {
    EXPECT_CALL(delegate, DispatchEvent(::testing::_))
        .WillOnce([](Event* event) {
          ASSERT_TRUE(event->IsMouseEvent());
          auto* mouse_event = event->AsMouseEvent();
          EXPECT_EQ(mouse_event->type(), EventType::kMouseReleased);
          EXPECT_EQ(mouse_event->changed_button_flags(),
                    EF_MIDDLE_MOUSE_BUTTON);
          // Button release flags include the released button per
          // OnTabletToolButton.
          EXPECT_EQ(mouse_event->button_flags(),
                    EF_RIGHT_MOUSE_BUTTON | EF_MIDDLE_MOUSE_BUTTON);
        });

    event_source->OnTabletToolButton(EF_MIDDLE_MOUSE_BUTTON, /*pressed=*/false,
                                     {}, base::TimeTicks::Now());
    ::testing::Mock::VerifyAndClearExpectations(&delegate);
  }

  // Test BTN_STYLUS2 release (EF_RIGHT_MOUSE_BUTTON).
  {
    EXPECT_CALL(delegate, DispatchEvent(::testing::_))
        .WillOnce([](Event* event) {
          ASSERT_TRUE(event->IsMouseEvent());
          auto* mouse_event = event->AsMouseEvent();
          EXPECT_EQ(mouse_event->type(), EventType::kMouseReleased);
          EXPECT_EQ(mouse_event->changed_button_flags(), EF_RIGHT_MOUSE_BUTTON);
          EXPECT_EQ(mouse_event->button_flags(), EF_RIGHT_MOUSE_BUTTON);
        });

    event_source->OnTabletToolButton(EF_RIGHT_MOUSE_BUTTON, /*pressed=*/false,
                                     {}, base::TimeTicks::Now());
    ::testing::Mock::VerifyAndClearExpectations(&delegate);
  }
}

// Check that if an event dispatched by OnTouchCancelEvent causes another window
// to be destroyed, we don't cause iterator invalidation or a UAF.
TEST_P(WaylandEventSourceTest, TouchCancelDestroyWindowMidDispatch) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_TOUCH);
  });
  ASSERT_TRUE(connection_->seat()->touch());

  MockWaylandPlatformWindowDelegate delegate1(connection_.get());
  auto window1 = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                               kDefaultBounds, &delegate1);

  MockWaylandPlatformWindowDelegate delegate2(connection_.get());
  auto window2 = CreateWaylandWindowWithParams(PlatformWindowType::kWindow,
                                               kDefaultBounds, &delegate2);

  PostToServerAndWait([surface1_id = window1->root_surface()->get_surface_id(),
                       surface2_id = window2->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const touch = server->seat()->touch()->resource();
    auto* const surface1 =
        server->GetObject<wl::MockSurface>(surface1_id)->resource();
    auto* const surface2 =
        server->GetObject<wl::MockSurface>(surface2_id)->resource();

    wl_touch_send_down(touch, server->GetNextSerial(), server->GetNextTime(),
                       surface1, /*id=*/0, 0, 0);
    wl_touch_send_down(touch, server->GetNextSerial(), server->GetNextTime(),
                       surface2, /*id=*/1, 0, 0);
    wl_touch_send_frame(touch);
  });

  // Destroy window2 when window1 receives kTouchCancelled.
  EXPECT_CALL(delegate1, DispatchEvent(::testing::_))
      .WillOnce([&](Event* event) {
        EXPECT_EQ(event->type(), EventType::kTouchCancelled);
        window2.reset();
      });
  EXPECT_CALL(delegate2, DispatchEvent(::testing::_))
      .Times(::testing::AnyNumber());

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* const touch = server->seat()->touch()->resource();
    wl_touch_send_cancel(touch);
  });
}

// Verifies that clicking at identical surface-local coordinates on two
// different WaylandWindows within the double-click interval does not synthesize
// EF_IS_DOUBLE_CLICK across windows, while repeated clicks on the same window
// still produce click counts 2 and 3 (and wrap back to 1 on the 4th click).
TEST_P(WaylandEventSourceTest, ClicksAcrossWindowsDoNotSynthesizeDoubleClick) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });
  ASSERT_TRUE(connection_->seat()->pointer());

  MockWaylandPlatformWindowDelegate other_delegate(connection_.get());
  auto other_window = CreateWaylandWindowWithParams(
      PlatformWindowType::kWindow, kDefaultBounds, &other_delegate);
  ASSERT_TRUE(other_window);

  std::vector<int> first_window_press_counts;
  std::vector<int> first_window_release_counts;
  std::vector<int> second_window_press_counts;
  std::vector<int> second_window_release_counts;
  EXPECT_CALL(delegate_, DispatchEvent(_)).WillRepeatedly([&](Event* event) {
    if (event->type() == EventType::kMousePressed) {
      first_window_press_counts.push_back(
          event->AsMouseEvent()->GetClickCount());
    } else if (event->type() == EventType::kMouseReleased) {
      first_window_release_counts.push_back(
          event->AsMouseEvent()->GetClickCount());
    }
  });
  EXPECT_CALL(other_delegate, DispatchEvent(_))
      .WillRepeatedly([&](Event* event) {
        if (event->type() == EventType::kMousePressed) {
          second_window_press_counts.push_back(
              event->AsMouseEvent()->GetClickCount());
        } else if (event->type() == EventType::kMouseReleased) {
          second_window_release_counts.push_back(
              event->AsMouseEvent()->GetClickCount());
        }
      });

  PostToServerAndWait([first_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* const first_surface =
        server->GetObject<wl::MockSurface>(first_id)->resource();
    auto* const pointer = server->seat()->pointer()->resource();
    wl_pointer_send_enter(pointer, server->GetNextSerial(), first_surface,
                          wl_fixed_from_int(10), wl_fixed_from_int(10));
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_button(pointer, server->GetNextSerial(),
                           server->GetNextTime(), BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_RELEASED);
    wl_pointer_send_frame(pointer);
    wl_pointer_send_leave(pointer, server->GetNextSerial(), first_surface);
    wl_pointer_send_frame(pointer);
  });

  // Advance mock time so EventTimeForNow() is distinct and within the 500ms
  // double-click interval.
  task_environment_.FastForwardBy(base::Milliseconds(50));

  PostToServerAndWait(
      [second_id = other_window->root_surface()->get_surface_id()](
          wl::TestWaylandServerThread* server) {
        auto* const second_surface =
            server->GetObject<wl::MockSurface>(second_id)->resource();
        auto* const pointer = server->seat()->pointer()->resource();
        wl_pointer_send_enter(pointer, server->GetNextSerial(), second_surface,
                              wl_fixed_from_int(10), wl_fixed_from_int(10));
        wl_pointer_send_frame(pointer);
        wl_pointer_send_button(pointer, server->GetNextSerial(),
                               server->GetNextTime(), BTN_LEFT,
                               WL_POINTER_BUTTON_STATE_PRESSED);
        wl_pointer_send_frame(pointer);
        wl_pointer_send_button(pointer, server->GetNextSerial(),
                               server->GetNextTime(), BTN_LEFT,
                               WL_POINTER_BUTTON_STATE_RELEASED);
        wl_pointer_send_frame(pointer);
      });

  for (int i = 0; i < 3; ++i) {
    task_environment_.FastForwardBy(base::Milliseconds(50));

    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      auto* const pointer = server->seat()->pointer()->resource();
      wl_pointer_send_button(pointer, server->GetNextSerial(),
                             server->GetNextTime(), BTN_LEFT,
                             WL_POINTER_BUTTON_STATE_PRESSED);
      wl_pointer_send_frame(pointer);
      wl_pointer_send_button(pointer, server->GetNextSerial(),
                             server->GetNextTime(), BTN_LEFT,
                             WL_POINTER_BUTTON_STATE_RELEASED);
      wl_pointer_send_frame(pointer);
    });
  }

  EXPECT_THAT(first_window_press_counts, ::testing::ElementsAre(1));
  EXPECT_THAT(first_window_release_counts, ::testing::ElementsAre(1));
  EXPECT_THAT(second_window_press_counts, ::testing::ElementsAre(1, 2, 3, 1));
  EXPECT_THAT(second_window_release_counts, ::testing::ElementsAre(1, 2, 3, 1));
}

INSTANTIATE_TEST_SUITE_P(
    EventsDispatchPolicyTest,
    WaylandEventSourceTest,
    ::testing::Values(
        FeatureState{.dispatch_mouse_events_on_frame_event = false,
                     .dispatch_touch_events_on_frame_event = false},
        FeatureState{.dispatch_mouse_events_on_frame_event = true,
                     .dispatch_touch_events_on_frame_event = true}));

class WaylandEventSourcePointerLockTest : public WaylandTestSimple {
 public:
  WaylandEventSourcePointerLockTest()
      : WaylandTestSimple(wl::ServerConfig{.supports_pointer_lock = true}) {}
};

TEST_F(WaylandEventSourcePointerLockTest, UnadjustedRelativePointerMotion) {
  auto* wayland_extension = GetWaylandToplevelExtension(*window_);
  ASSERT_TRUE(wayland_extension);
  EXPECT_FALSE(wayland_extension->SupportsPointerLock());

  window_->SetLatchImmediately(true);
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
    auto* mock_surface = server->GetObject<wl::MockSurface>(surface_id);
    ASSERT_TRUE(mock_surface && mock_surface->fractional_scale());
    mock_surface->fractional_scale()->SendPreferredScale(2.0f);
  });
  ASSERT_TRUE(wayland_extension->SupportsPointerLock());
  ASSERT_EQ(2.0f, window_->applied_state().window_scale);

  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(testing::AnyNumber());
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* surface = server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* pointer = server->seat()->pointer()->resource();
    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface,
                          wl_fixed_from_int(50), wl_fixed_from_int(50));
    wl_pointer_send_frame(pointer);
  });
  testing::Mock::VerifyAndClearExpectations(&delegate_);

  wayland_extension->SetUseUnadjustedMovement(true);
  wayland_extension->LockPointer(true);
  SyncDisplay();

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    ASSERT_TRUE(server->zwp_pointer_constraints()->locked_pointer());
    server->zwp_pointer_constraints()->locked_pointer()->SendLocked();
  });
  SyncDisplay();

  std::vector<gfx::Vector2dF> movements;
  std::vector<gfx::PointF> locations;
  std::vector<bool> unadjusted_flags;
  EXPECT_CALL(delegate_, DispatchEvent(_)).WillRepeatedly([&](Event* event) {
    if (event->type() == EventType::kMouseMoved) {
      auto* mouse = event->AsMouseEvent();
      unadjusted_flags.push_back((mouse->flags() & EF_UNADJUSTED_MOUSE) != 0);
      movements.push_back(mouse->movement());
      locations.push_back(mouse->location_f());
    }
  });

  // Sub-pixel unaccelerated deltas accumulate without emitting a 0,0 move.
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* rel = server->zwp_relative_pointer_manager()->relative_pointer();
    ASSERT_TRUE(rel);
    rel->SendRelativeMotion(0, server->GetNextTime(), 10.0, 20.0, 0.4, -0.6);
  });
  EXPECT_TRUE(movements.empty());

  // Accumulated remainder crosses 1.0 in both axes; movement stays unscaled
  // despite window_scale == 2.0, while location stays anchored at (50,50)*2.
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* rel = server->zwp_relative_pointer_manager()->relative_pointer();
    rel->SendRelativeMotion(0, server->GetNextTime(), 10.0, 20.0, 0.8, -0.7);
    rel->SendRelativeMotion(0, server->GetNextTime(), 10.0, 20.0, 2.0, 0.0);
  });
  EXPECT_THAT(unadjusted_flags, ::testing::ElementsAre(true, true));
  EXPECT_THAT(movements, ::testing::ElementsAre(gfx::Vector2dF(1.0f, -1.0f),
                                                gfx::Vector2dF(2.0f, 0.0f)));
  EXPECT_THAT(locations, ::testing::ElementsAre(gfx::PointF(100.0f, 100.0f),
                                                gfx::PointF(100.0f, 100.0f)));

  // Switching back to adjusted mode uses accelerated delta and updates
  // location from the anchored pointer position.
  movements.clear();
  locations.clear();
  unadjusted_flags.clear();
  wayland_extension->SetUseUnadjustedMovement(false);
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* rel = server->zwp_relative_pointer_manager()->relative_pointer();
    rel->SendRelativeMotion(0, server->GetNextTime(), 5.0, -3.0, 100.0, 100.0);
  });
  EXPECT_THAT(unadjusted_flags, ::testing::ElementsAre(false));
  EXPECT_THAT(locations, ::testing::ElementsAre(gfx::PointF(110.0f, 94.0f)));

  wayland_extension->LockPointer(false);
  SyncDisplay();
}

TEST_F(WaylandEventSourcePointerLockTest, UnadjustedMovementIsolatedPerWindow) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    wl_seat_send_capabilities(server->seat()->resource(),
                              WL_SEAT_CAPABILITY_POINTER);
  });

  MockWaylandPlatformWindowDelegate other_delegate(connection_.get());
  auto other_window = CreateWaylandWindowWithParams(
      PlatformWindowType::kWindow, kDefaultBounds, &other_delegate);
  GetWaylandToplevelExtension(*other_window)->SetUseUnadjustedMovement(true);

  EXPECT_CALL(delegate_, DispatchEvent(_)).Times(testing::AnyNumber());
  PostToServerAndWait([surface_id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* surface = server->GetObject<wl::MockSurface>(surface_id)->resource();
    auto* pointer = server->seat()->pointer()->resource();
    wl_pointer_send_enter(pointer, server->GetNextSerial(), surface,
                          wl_fixed_from_int(20), wl_fixed_from_int(20));
    wl_pointer_send_frame(pointer);
  });
  testing::Mock::VerifyAndClearExpectations(&delegate_);

  auto* wayland_extension = GetWaylandToplevelExtension(*window_);
  wayland_extension->LockPointer(true);
  SyncDisplay();
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    ASSERT_TRUE(server->zwp_pointer_constraints()->locked_pointer());
    server->zwp_pointer_constraints()->locked_pointer()->SendLocked();
  });
  SyncDisplay();

  // `other_window` having unadjusted movement enabled must not affect `window_`
  // while `window_` is in adjusted mode.
  bool received_move = false;
  EXPECT_CALL(delegate_, DispatchEvent(_)).WillOnce([&](Event* event) {
    ASSERT_EQ(EventType::kMouseMoved, event->type());
    EXPECT_FALSE(event->flags() & EF_UNADJUSTED_MOUSE);
    EXPECT_EQ(gfx::PointF(24.0f, 26.0f), event->AsMouseEvent()->location_f());
    received_move = true;
  });
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* rel = server->zwp_relative_pointer_manager()->relative_pointer();
    ASSERT_TRUE(rel);
    rel->SendRelativeMotion(0, server->GetNextTime(), 4.0, 6.0, 50.0, 50.0);
  });
  EXPECT_TRUE(received_move);

  // Enabling unadjusted movement on `window_` and then destroying
  // `other_window` must not disable unadjusted movement on `window_`.
  wayland_extension->SetUseUnadjustedMovement(true);
  other_window.reset();
  received_move = false;
  EXPECT_CALL(delegate_, DispatchEvent(_)).WillOnce([&](Event* event) {
    ASSERT_EQ(EventType::kMouseMoved, event->type());
    EXPECT_TRUE(event->flags() & EF_UNADJUSTED_MOUSE);
    EXPECT_EQ(gfx::Vector2dF(7.0f, -3.0f), event->AsMouseEvent()->movement());
    received_move = true;
  });
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* rel = server->zwp_relative_pointer_manager()->relative_pointer();
    ASSERT_TRUE(rel);
    rel->SendRelativeMotion(0, server->GetNextTime(), 1.0, 1.0, 7.0, -3.0);
  });
  EXPECT_TRUE(received_move);

  wayland_extension->LockPointer(false);
  SyncDisplay();
}

}  // namespace ui
