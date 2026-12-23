// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/input/pointer_event_manager.h"

#include <limits>
#include <memory>

#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/pointer_type_names.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/event_counts.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/widget/input/widget_input_handler_manager.h"
#include "third_party/blink/renderer/platform/widget/widget_base.h"
#include "ui/base/ui_base_features.h"

namespace blink {

namespace {
class CheckPointerEventListenerCallback final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event* event) override {
    num_events_received_++;

    const String pointer_type =
        static_cast<PointerEvent*>(event)->pointerType();
    if (pointer_type == pointer_type_names::kMouse)
      num_type_mouse_received_++;
    else if (pointer_type == pointer_type_names::kTouch)
      num_type_touch_received_++;
    else if (pointer_type == pointer_type_names::kPen)
      num_type_pen_received_++;
  }

  int numEventsReceived() const { return num_events_received_; }

  int numTypeMouseReceived() const { return num_type_mouse_received_; }
  int numTypeTouchReceived() const { return num_type_touch_received_; }
  int numTypePenReceived() const { return num_type_pen_received_; }

 private:
  int num_events_received_ = 0;
  int num_type_mouse_received_ = 0;
  int num_type_touch_received_ = 0;
  int num_type_pen_received_ = 0;
};

class PointerEventCoordinateListenerCallback final
    : public NativeEventListener {
 public:
  static PointerEventCoordinateListenerCallback* Create() {
    return MakeGarbageCollected<PointerEventCoordinateListenerCallback>();
  }

  void Invoke(ExecutionContext*, Event* event) override {
    const PointerEvent* pointer_event = static_cast<PointerEvent*>(event);
    last_client_x_ = pointer_event->clientX();
    last_client_y_ = pointer_event->clientY();
    last_page_x_ = pointer_event->pageX();
    last_page_y_ = pointer_event->pageY();
    last_screen_x_ = pointer_event->screenX();
    last_screen_y_ = pointer_event->screenY();
    last_width_ = pointer_event->width();
    last_height_ = pointer_event->height();
    last_movement_x_ = pointer_event->movementX();
    last_movement_y_ = pointer_event->movementY();
  }

  double last_client_x_ = 0;
  double last_client_y_ = 0;
  double last_page_x_ = 0;
  double last_page_y_ = 0;
  double last_screen_x_ = 0;
  double last_screen_y_ = 0;
  double last_width_ = 0;
  double last_height_ = 0;
  double last_movement_x_ = 0;
  double last_movement_y_ = 0;
};

class EventCountListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) override { ++count_; }
  int Count() const { return count_; }

 private:
  int count_ = 0;
};

}  // namespace

class PointerEventManagerTest : public SimTest {
 protected:
  EventHandler& GetEventHandler() {
    return GetDocument().GetFrame()->GetEventHandler();
  }
  std::unique_ptr<WebPointerEvent> CreateTestPointerEvent(
      WebInputEvent::Type type,
      WebPointerProperties::PointerType pointer_type,
      PointerId id = 1) {
    return CreateTestPointerEvent(type, pointer_type, id, gfx::PointF(100, 100),
                                  gfx::PointF(100, 100), 0, 0, 1, 1);
  }
  std::unique_ptr<WebPointerEvent> CreateTestPointerEvent(
      WebInputEvent::Type type,
      WebPointerProperties::PointerType pointer_type,
      gfx::PointF position_in_widget,
      gfx::PointF position_in_screen,
      int movement_x,
      int movement_y,
      float width = 1,
      float height = 1) {
    return CreateTestPointerEvent(type, pointer_type, 1, position_in_widget,
                                  position_in_screen, movement_x, movement_y,
                                  width, height);
  }
  WebMouseEvent CreateTestMouseEvent(WebInputEvent::Type type,
                                     const gfx::PointF& coordinates) {
    WebMouseEvent event(type, coordinates, coordinates,
                        WebPointerProperties::Button::kLeft, 0,
                        WebInputEvent::kLeftButtonDown,
                        WebInputEvent::GetStaticTimeStampForTests());
    event.SetFrameScale(1);
    return event;
  }
  WebInputEventResult DispatchPointerEvent(
      std::unique_ptr<WebPointerEvent> event) {
    return WebView().MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(std::move(event), {}, {}, ui::LatencyInfo()));
  }
  unsigned RunCanceledPointerHitTestSequence(bool should_enable_feature) {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(
        features::kSkipHitTestForCanceledNonHoveringPointers,
        should_enable_feature);
    WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
    SimRequest request("https://example.com/test.html", "text/html");
    LoadURL("https://example.com/test.html");
    request.Complete(
        "<body style='margin: 0; width: 400px; height: 400px;'></body>");
    Compositor().BeginFrame();

    auto* pointer_callback =
        MakeGarbageCollected<CheckPointerEventListenerCallback>();
    auto* touch_callback = MakeGarbageCollected<EventCountListener>();
    GetDocument().body()->addEventListener(event_type_names::kPointermove,
                                           pointer_callback);
    GetDocument().body()->addEventListener(event_type_names::kTouchmove,
                                           touch_callback);

    DispatchPointerEvent(
        CreateTestPointerEvent(WebInputEvent::Type::kPointerDown,
                               WebPointerProperties::PointerType::kTouch));
    DispatchPointerEvent(
        CreateTestPointerEvent(WebInputEvent::Type::kPointerCausedUaAction,
                               WebPointerProperties::PointerType::kTouch));

    LayoutView* layout_view = GetDocument().GetLayoutView();
    const unsigned hit_tests_before_move = layout_view->HitTestCount();
    auto move = CreateTestPointerEvent(
        WebInputEvent::Type::kPointerMove,
        WebPointerProperties::PointerType::kTouch, gfx::PointF(120, 120),
        gfx::PointF(120, 120), 20, 20);
    move->moved_beyond_slop_region = true;
    DispatchPointerEvent(std::move(move));
    GetEventHandler().DispatchBufferedTouchEvents();
    const unsigned hit_tests_after_move = layout_view->HitTestCount();

    auto hovering_pen_move = CreateTestPointerEvent(
        WebInputEvent::Type::kPointerMove,
        WebPointerProperties::PointerType::kPen, /*id=*/3);
    hovering_pen_move->hovering = true;
    DispatchPointerEvent(std::move(hovering_pen_move));
    const unsigned hit_tests_after_hover_move = layout_view->HitTestCount();

    GetEventHandler().HandleMouseMoveEvent(
        CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                             gfx::PointF(200, 200)),
        Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
    const unsigned hit_tests_after_mouse_move = layout_view->HitTestCount();

    DispatchPointerEvent(CreateTestPointerEvent(
        WebInputEvent::Type::kPointerDown,
        WebPointerProperties::PointerType::kTouch, /*id=*/2));
    const unsigned hit_tests_after_second_down = layout_view->HitTestCount();

    DispatchPointerEvent(
        CreateTestPointerEvent(WebInputEvent::Type::kPointerUp,
                               WebPointerProperties::PointerType::kTouch));
    DispatchPointerEvent(CreateTestPointerEvent(
        WebInputEvent::Type::kPointerCancel,
        WebPointerProperties::PointerType::kTouch, /*id=*/2));
    const unsigned hit_tests_after_release = layout_view->HitTestCount();
    // Clear the synthetic hovering pen pointer from TouchEventManager so
    // IsAnyTouchActive() transitions to false on flush.
    auto hovering_pen_cancel = CreateTestPointerEvent(
        WebInputEvent::Type::kPointerCancel,
        WebPointerProperties::PointerType::kPen, /*id=*/3);
    hovering_pen_cancel->hovering = true;
    DispatchPointerEvent(std::move(hovering_pen_cancel));
    GetEventHandler().DispatchBufferedTouchEvents();

    EXPECT_EQ(pointer_callback->numTypeTouchReceived(), 0);
    EXPECT_EQ(pointer_callback->numTypeMouseReceived(), 1);
    EXPECT_EQ(touch_callback->Count(), 1);
    EXPECT_EQ(hit_tests_after_hover_move - hit_tests_after_move, 1u);
    EXPECT_EQ(hit_tests_after_mouse_move - hit_tests_after_hover_move, 1u);
    EXPECT_EQ(hit_tests_after_second_down - hit_tests_after_mouse_move, 2u);
    EXPECT_EQ(hit_tests_after_release - hit_tests_after_second_down,
              should_enable_feature ? 0u : 2u);

    // After all active touches end, the next touch gesture resets cancellation
    // and resumes hit-testing and pointermove dispatch.
    DispatchPointerEvent(CreateTestPointerEvent(
        WebInputEvent::Type::kPointerDown,
        WebPointerProperties::PointerType::kTouch, /*id=*/4));
    DispatchPointerEvent(CreateTestPointerEvent(
        WebInputEvent::Type::kPointerMove,
        WebPointerProperties::PointerType::kTouch, /*id=*/4));
    EXPECT_EQ(pointer_callback->numTypeTouchReceived(), 1);

    return hit_tests_after_move - hit_tests_before_move;
  }

 private:
  std::unique_ptr<WebPointerEvent> CreateTestPointerEvent(
      WebInputEvent::Type type,
      WebPointerProperties::PointerType pointer_type,
      PointerId id,
      gfx::PointF position_in_widget,
      gfx::PointF position_in_screen,
      int movement_x,
      int movement_y,
      float width,
      float height) {
    return std::make_unique<WebPointerEvent>(
        type,
        WebPointerProperties(
            id, pointer_type, WebPointerProperties::Button::kLeft,
            position_in_widget, position_in_screen, movement_x, movement_y),
        width, height);
  }
};

TEST_F(PointerEventManagerTest, HasPointerCapture) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding: 0px; width: 400px; height: 400px;'>"
      "</body>");
  ASSERT_FALSE(GetDocument().body()->hasPointerCapture(4));
  ASSERT_FALSE(GetDocument().body()->hasPointerCapture(
      std::numeric_limits<PointerId>::max()));
  ASSERT_FALSE(GetDocument().body()->hasPointerCapture(0));
  ASSERT_FALSE(GetDocument().body()->hasPointerCapture(-1));
  ASSERT_FALSE(
      GetDocument().body()->hasPointerCapture(PointerEventFactory::kMouseId));

  GetEventHandler().HandleMousePressEvent(CreateTestMouseEvent(
      WebInputEvent::Type::kMouseDown, gfx::PointF(100, 100)));

  ASSERT_FALSE(
      GetDocument().body()->hasPointerCapture(PointerEventFactory::kMouseId));

  GetDocument().body()->setPointerCapture(PointerEventFactory::kMouseId,
                                          IGNORE_EXCEPTION);
  ASSERT_TRUE(
      GetDocument().body()->hasPointerCapture(PointerEventFactory::kMouseId));

  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(200, 200)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());

  ASSERT_TRUE(
      GetDocument().body()->hasPointerCapture(PointerEventFactory::kMouseId));

  GetDocument().body()->releasePointerCapture(PointerEventFactory::kMouseId,
                                              IGNORE_EXCEPTION);
  ASSERT_FALSE(
      GetDocument().body()->hasPointerCapture(PointerEventFactory::kMouseId));
}

TEST_F(PointerEventManagerTest, PointerCancelsOfAllTypes) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding: 0px; width: 400px; height: 400px;'>"
      "<div draggable='true' style='width: 150px; height: 150px;'></div>"
      "</body>");
  auto* callback = MakeGarbageCollected<CheckPointerEventListenerCallback>();
  GetDocument().body()->addEventListener(event_type_names::kPointercancel,
                                         callback);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerDown,
                             WebPointerProperties::PointerType::kTouch),
      {}, {}, ui::LatencyInfo()));

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerDown,
                             WebPointerProperties::PointerType::kPen),
      {}, {}, ui::LatencyInfo()));

  GetEventHandler().HandleMousePressEvent(CreateTestMouseEvent(
      WebInputEvent::Type::kMouseDown, gfx::PointF(100, 100)));

  ASSERT_EQ(callback->numTypeMouseReceived(), 0);
  ASSERT_EQ(callback->numTypeTouchReceived(), 0);
  ASSERT_EQ(callback->numTypePenReceived(), 0);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerCausedUaAction,
                             WebPointerProperties::PointerType::kPen),
      {}, {}, ui::LatencyInfo()));
  ASSERT_EQ(callback->numTypeMouseReceived(), 0);
  ASSERT_EQ(callback->numTypeTouchReceived(), 1);
  ASSERT_EQ(callback->numTypePenReceived(), 1);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerCausedUaAction,
                             WebPointerProperties::PointerType::kTouch),
      {}, {}, ui::LatencyInfo()));
  ASSERT_EQ(callback->numTypeMouseReceived(), 0);
  ASSERT_EQ(callback->numTypeTouchReceived(), 1);
  ASSERT_EQ(callback->numTypePenReceived(), 1);

  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(200, 200)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());

  ASSERT_EQ(callback->numTypeMouseReceived(), 1);
  ASSERT_EQ(callback->numTypeTouchReceived(), 1);
  ASSERT_EQ(callback->numTypePenReceived(), 1);
}

// Tests that user activation in not triggered if Blink receives a pointerup
// event after a gesture scroll has started.  On a page w/o either pointer or
// touch event listeners, WidgetInputHandlerManager dispatches a kPointerup
// event to Blink after dispatching kPointerCausedUaAction to mark an
// ongoing scroll, see https://crbug.com/1313076.
TEST_F(PointerEventManagerTest, NoUserActivationWithPointerUpAfterCancel) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding: 0px; width: 400px; height: 400px;'></body>");

  ASSERT_FALSE(
      WebView().MainFrameWidget()->LocalRoot()->HasTransientUserActivation());

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerCausedUaAction,
                             WebPointerProperties::PointerType::kTouch),
      {}, {}, ui::LatencyInfo()));

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerUp,
                             WebPointerProperties::PointerType::kTouch),
      {}, {}, ui::LatencyInfo()));

  ASSERT_FALSE(
      WebView().MainFrameWidget()->LocalRoot()->HasTransientUserActivation());
}

TEST_F(PointerEventManagerTest, PointerCancelForNonExistentid) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding: 0px; width: 400px; height: 400px;'>"
      "<div draggable='true' style='width: 150px; height: 150px;'></div>"
      "</body>");
  auto* callback = MakeGarbageCollected<CheckPointerEventListenerCallback>();
  GetDocument().body()->addEventListener(event_type_names::kPointercancel,
                                         callback);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerCancel,
                             WebPointerProperties::PointerType::kTouch, 100),
      {}, {}, ui::LatencyInfo()));

  ASSERT_EQ(callback->numEventsReceived(), 0);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerDown,
                             WebPointerProperties::PointerType::kTouch, 100),
      {}, {}, ui::LatencyInfo()));

  ASSERT_EQ(callback->numEventsReceived(), 0);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerCancel,
                             WebPointerProperties::PointerType::kTouch, 100),
      {}, {}, ui::LatencyInfo()));

  ASSERT_EQ(callback->numEventsReceived(), 1);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerCancel,
                             WebPointerProperties::PointerType::kTouch, 200),
      {}, {}, ui::LatencyInfo()));

  ASSERT_EQ(callback->numEventsReceived(), 1);
}

TEST_F(PointerEventManagerTest, PointerEventCoordinates) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding: 0px; width: 400px; height: 400px;'>"
      "</body>");
  WebView().SetPageScaleFactor(2);
  PointerEventCoordinateListenerCallback* callback =
      PointerEventCoordinateListenerCallback::Create();
  GetDocument().body()->addEventListener(event_type_names::kPointerdown,
                                         callback);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerDown,
                             WebPointerProperties::PointerType::kTouch,
                             gfx::PointF(150, 200), gfx::PointF(100, 50), 10,
                             10, 16, 24),
      {}, {}, ui::LatencyInfo()));

  ASSERT_EQ(callback->last_client_x_, 75);
  ASSERT_EQ(callback->last_client_y_, 100);
  ASSERT_EQ(callback->last_page_x_, 75);
  ASSERT_EQ(callback->last_page_y_, 100);
  ASSERT_EQ(callback->last_screen_x_, 100);
  ASSERT_EQ(callback->last_screen_y_, 50);
  ASSERT_EQ(callback->last_width_, 8);
  ASSERT_EQ(callback->last_height_, 12);
  ASSERT_EQ(callback->last_movement_x_, 0);
  ASSERT_EQ(callback->last_movement_y_, 0);
}

TEST_F(PointerEventManagerTest, PointerEventMovements) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding: 0px; width: 400px; height: 400px;'>"
      "</body>");
  PointerEventCoordinateListenerCallback* callback =
      PointerEventCoordinateListenerCallback::Create();
  GetDocument().body()->addEventListener(event_type_names::kPointermove,
                                         callback);

  {
    WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
        CreateTestPointerEvent(WebInputEvent::Type::kPointerMove,
                               WebPointerProperties::PointerType::kMouse,
                               gfx::PointF(150, 210), gfx::PointF(100, 50), 10,
                               10),
        {}, {}, ui::LatencyInfo()));
    // The first pointermove event has movement_x/y 0.
    ASSERT_EQ(callback->last_screen_x_, 100);
    ASSERT_EQ(callback->last_screen_y_, 50);
    ASSERT_EQ(callback->last_movement_x_, 0);
    ASSERT_EQ(callback->last_movement_y_, 0);

    WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
        CreateTestPointerEvent(WebInputEvent::Type::kPointerMove,
                               WebPointerProperties::PointerType::kMouse,
                               gfx::PointF(150, 200), gfx::PointF(132, 29), 10,
                               10),
        {}, {}, ui::LatencyInfo()));
    // pointermove event movement = event.screenX/Y - last_event.screenX/Y.
    ASSERT_EQ(callback->last_screen_x_, 132);
    ASSERT_EQ(callback->last_screen_y_, 29);
    ASSERT_EQ(callback->last_movement_x_, 32);
    ASSERT_EQ(callback->last_movement_y_, -21);

    WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
        CreateTestPointerEvent(WebInputEvent::Type::kPointerMove,
                               WebPointerProperties::PointerType::kMouse,
                               gfx::PointF(150, 210), gfx::PointF(113.8, 32.7),
                               10, 10),
        {}, {}, ui::LatencyInfo()));
    // fractional screen coordinates result in fractional movement.
    ASSERT_FLOAT_EQ(callback->last_screen_x_, 113.8);
    ASSERT_FLOAT_EQ(callback->last_screen_y_, 32.7);
    // TODO(eirage): These should be float value once mouse_event.idl change.
    ASSERT_FLOAT_EQ(callback->last_movement_x_, -19);
    ASSERT_FLOAT_EQ(callback->last_movement_y_, 3);
  }
}

// Test that we are not losing fractions when truncating movements.
TEST_F(PointerEventManagerTest, PointerEventSmallFractionMovements) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding: 0px; width: 400px; height: 400px;'>"
      "</body>");
  PointerEventCoordinateListenerCallback* callback =
      PointerEventCoordinateListenerCallback::Create();
  GetDocument().body()->addEventListener(event_type_names::kPointermove,
                                         callback);

  std::unique_ptr<WebPointerEvent> pointer_event = CreateTestPointerEvent(
      WebInputEvent::Type::kPointerMove,
      WebPointerProperties::PointerType::kMouse, gfx::PointF(150, 210),
      gfx::PointF(113.8, 32.7), 0, 0);
  ASSERT_NE(nullptr, pointer_event);
  WebView().MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_event->Clone(), ui::LatencyInfo()));
  ASSERT_FLOAT_EQ(callback->last_movement_x_, 0);
  ASSERT_FLOAT_EQ(callback->last_movement_y_, 0);

  pointer_event->SetPositionInScreen(113.4, 32.9);
  WebView().MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_event->Clone(), ui::LatencyInfo()));
  ASSERT_FLOAT_EQ(callback->last_movement_x_, 0);
  ASSERT_FLOAT_EQ(callback->last_movement_y_, 0);

  pointer_event->SetPositionInScreen(113.0, 33.1);
  WebView().MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(pointer_event->Clone(), ui::LatencyInfo()));
  ASSERT_FLOAT_EQ(callback->last_movement_x_, 0);
  ASSERT_FLOAT_EQ(callback->last_movement_y_, 1);

  pointer_event->SetPositionInScreen(112.6, 33.3);
  WebView().MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(std::move(pointer_event), ui::LatencyInfo()));
  ASSERT_FLOAT_EQ(callback->last_movement_x_, -1);
  ASSERT_FLOAT_EQ(callback->last_movement_y_, 0);
}

TEST_F(PointerEventManagerTest, PointerRawUpdateMovements) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding: 0px; width: 400px; height: 400px;'>"
      "</body>");
  PointerEventCoordinateListenerCallback* callback =
      PointerEventCoordinateListenerCallback::Create();
  GetDocument().body()->addEventListener(event_type_names::kPointermove,
                                         callback);
  GetDocument().body()->addEventListener(event_type_names::kPointerrawupdate,
                                         callback);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerRawUpdate,
                             WebPointerProperties::PointerType::kMouse,
                             gfx::PointF(150, 210), gfx::PointF(100, 50), 10,
                             10),
      {}, {}, ui::LatencyInfo()));
  // The first pointerrawupdate event has movement_x/y 0.
  ASSERT_EQ(callback->last_screen_x_, 100);
  ASSERT_EQ(callback->last_screen_y_, 50);
  ASSERT_EQ(callback->last_movement_x_, 0);
  ASSERT_EQ(callback->last_movement_y_, 0);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerRawUpdate,
                             WebPointerProperties::PointerType::kMouse,
                             gfx::PointF(150, 200), gfx::PointF(132, 29), 10,
                             10),
      {}, {}, ui::LatencyInfo()));
  // pointerrawupdate event movement = event.screenX/Y - last_event.screenX/Y.
  ASSERT_EQ(callback->last_screen_x_, 132);
  ASSERT_EQ(callback->last_screen_y_, 29);
  ASSERT_EQ(callback->last_movement_x_, 32);
  ASSERT_EQ(callback->last_movement_y_, -21);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerMove,
                             WebPointerProperties::PointerType::kMouse,
                             gfx::PointF(150, 200), gfx::PointF(144, 30), 10,
                             10),
      {}, {}, ui::LatencyInfo()));
  // First pointermove, have 0 movements.
  ASSERT_EQ(callback->last_screen_x_, 144);
  ASSERT_EQ(callback->last_screen_y_, 30);
  ASSERT_EQ(callback->last_movement_x_, 0);
  ASSERT_EQ(callback->last_movement_y_, 0);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerRawUpdate,
                             WebPointerProperties::PointerType::kMouse,
                             gfx::PointF(150, 200), gfx::PointF(142, 32), 10,
                             10),
      {}, {}, ui::LatencyInfo()));
  // pointerrawupdate event's movement is independent from pointermoves.
  ASSERT_EQ(callback->last_screen_x_, 142);
  ASSERT_EQ(callback->last_screen_y_, 32);
  ASSERT_EQ(callback->last_movement_x_, 10);
  ASSERT_EQ(callback->last_movement_y_, 3);
}

TEST_F(PointerEventManagerTest, PointerRawUpdateWithRelativeMotionEvent) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding:0px; width:400px; height:400px;'></body>");

  PointerEventCoordinateListenerCallback* callback =
      PointerEventCoordinateListenerCallback::Create();
  GetDocument().body()->addEventListener(event_type_names::kPointerrawupdate,
                                         callback);

  // Initial movement_x/y are both 0.
  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerRawUpdate,
                             WebPointerProperties::PointerType::kMouse,
                             gfx::PointF(350, 350), gfx::PointF(350, 350), 10,
                             10),
      {}, {}, ui::LatencyInfo()));
  ASSERT_EQ(callback->last_movement_x_, 0);
  ASSERT_EQ(callback->last_movement_y_, 0);

  // After moving the mouse by (+40,+20), movement_x/y have same deltas.
  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerRawUpdate,
                             WebPointerProperties::PointerType::kMouse,
                             gfx::PointF(390, 370), gfx::PointF(390, 370), 10,
                             10),
      {}, {}, ui::LatencyInfo()));
  ASSERT_EQ(callback->last_movement_x_, 40);
  ASSERT_EQ(callback->last_movement_y_, 20);

  // A relative motion event to pull the mouse pointer back towards the center
  // is not exposed to JS, so the event handler is not called and the cached
  // coordinates remain unchanged.
  std::unique_ptr<WebInputEvent> synthetic_event = CreateTestPointerEvent(
      WebInputEvent::Type::kPointerRawUpdate,
      WebPointerProperties::PointerType::kMouse, gfx::PointF(200, 200),
      gfx::PointF(200, 200), 10, 10);
  synthetic_event->SetModifiers(WebInputEvent::Modifiers::kRelativeMotionEvent);
  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      std::move(synthetic_event), {}, {}, ui::LatencyInfo()));
  ASSERT_EQ(callback->last_movement_x_, 40);
  ASSERT_EQ(callback->last_movement_y_, 20);

  // After moving the mouse by (+15,-10) from the last unexposed event,
  // movement_x/y have deltas from the last event, not the deltas from the last
  // exposed event.
  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerRawUpdate,
                             WebPointerProperties::PointerType::kMouse,
                             gfx::PointF(215, 190), gfx::PointF(215, 190), 10,
                             10),
      {}, {}, ui::LatencyInfo()));
  ASSERT_EQ(callback->last_movement_x_, 15);
  ASSERT_EQ(callback->last_movement_y_, -10);
}

TEST_F(PointerEventManagerTest, PointerUnadjustedMovement) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<body style='padding: 0px; width: 400px; height: 400px;'>"
      "</body>");
  PointerEventCoordinateListenerCallback* callback =
      PointerEventCoordinateListenerCallback::Create();
  GetDocument().body()->addEventListener(event_type_names::kPointermove,
                                         callback);

  std::unique_ptr<WebPointerEvent> event = CreateTestPointerEvent(
      WebInputEvent::Type::kPointerMove,
      WebPointerProperties::PointerType::kMouse, gfx::PointF(150, 210),
      gfx::PointF(100, 50), 120, -321);
  ASSERT_NE(nullptr, event);
  event->is_raw_movement_event = true;
  WebView().MainFrameWidget()->HandleInputEvent(
      WebCoalescedInputEvent(std::move(event), {}, {}, ui::LatencyInfo()));

  // If is_raw_movement_event is true, PE use the raw movement value from
  // movement_x/y.
  ASSERT_EQ(callback->last_screen_x_, 100);
  ASSERT_EQ(callback->last_screen_y_, 50);
  ASSERT_EQ(callback->last_movement_x_, 120);
  ASSERT_EQ(callback->last_movement_y_, -321);
}

using PanAction = blink::mojom::PanAction;

class PanActionWidgetInputHandlerHost
    : public frame_test_helpers::TestWidgetInputHandlerHost {
 public:
  void SetPanAction(PanAction pan_action) override { pan_action_ = pan_action; }

  void ResetPanAction() { pan_action_ = PanAction::kNone; }

  PanAction pan_action() const { return pan_action_; }

 private:
  PanAction pan_action_ = PanAction::kNone;
};

class PanActionTrackingWebFrameWidget
    : public frame_test_helpers::TestWebFrameWidget {
 public:
  using frame_test_helpers::TestWebFrameWidget::TestWebFrameWidget;

  // frame_test_helpers::TestWebFrameWidget overrides.
  frame_test_helpers::TestWidgetInputHandlerHost* GetInputHandlerHost()
      override {
    return &input_handler_host_;
  }

  void ResetPanAction() { input_handler_host_.ResetPanAction(); }

  PanAction LastPanAction() { return input_handler_host_.pan_action(); }

 private:
  PanActionWidgetInputHandlerHost input_handler_host_;
};

class PanActionPointerEventTest : public PointerEventManagerTest {
 public:
  PanActionPointerEventTest() = default;

  // This is the expected value of the handwriting_radius. It will be set on the
  // ScreenInfo and is used to verify if that radius is correctly applied during
  // pointer interactions.
  static constexpr int kExpectedStylusHandwritingRadius =
      kStylusWritableAdjustmentSizeDip + 2;

  frame_test_helpers::TestWebFrameWidget* CreateWebFrameWidget(
      base::PassKey<WebLocalFrame> pass_key,
      CrossVariantMojoAssociatedRemote<
          mojom::blink::FrameWidgetHostInterfaceBase> frame_widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::FrameWidgetInterfaceBase>
          frame_widget,
      CrossVariantMojoAssociatedRemote<mojom::blink::WidgetHostInterfaceBase>
          widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::WidgetInterfaceBase>
          widget,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      const viz::FrameSinkId& frame_sink_id,
      bool hidden,
      bool never_composited,
      bool is_for_child_local_root,
      bool is_for_nested_main_frame,
      bool is_for_scalable_page) override {
    auto* web_frame_widget =
        MakeGarbageCollected<PanActionTrackingWebFrameWidget>(
            pass_key, std::move(frame_widget_host), std::move(frame_widget),
            std::move(widget_host), std::move(widget), std::move(task_runner),
            frame_sink_id, hidden, never_composited, is_for_child_local_root,
            is_for_nested_main_frame, is_for_scalable_page);
    display::ScreenInfo screen_info;
    screen_info.device_scale_factor = 1.f;
    screen_info.handwriting_radius = kExpectedStylusHandwritingRadius;
    web_frame_widget->SetInitialScreenInfo(screen_info);
    return web_frame_widget;
  }

 protected:
  // Sets inner HTML and runs document lifecycle.
  void SetBodyInnerHTML(const String& body_content) {
    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(body_content,
                                                          ASSERT_NO_EXCEPTION);
    WebView().MainFrameWidget()->UpdateLifecycle(WebLifecycleUpdate::kAll,
                                                 DocumentUpdateReason::kTest);
  }

  PanActionTrackingWebFrameWidget* GetWidget() {
    return static_cast<PanActionTrackingWebFrameWidget*>(
        WebView().MainFrameWidget());
  }

  WebMouseEvent CreateTestMouseMoveEvent(
      WebPointerProperties::PointerType pointer_type,
      const gfx::PointF& coordinates) {
    WebMouseEvent event(WebInputEvent::Type::kMouseMove, coordinates,
                        coordinates, WebPointerProperties::Button::kNoButton,
                        /* click_count */ 0, /* modifiers */ 0,
                        WebInputEvent::GetStaticTimeStampForTests());
    event.pointer_type = pointer_type;
    return event;
  }
};

TEST_F(PanActionPointerEventTest, PanActionStylusWritable) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <input type=text style='width: 100px; height: 100px;'>
  )HTML");

  PanActionTrackingWebFrameWidget* widget = GetWidget();

  // Pan action to be stylus writable for contenteditable with pointer as kPen.
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);

  // Pan action is not stylus writable when pointer type is kMouse.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kMouse,
                               gfx::PointF(50, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_NE(widget->LastPanAction(), PanAction::kStylusWritable);

  // Pan action is stylus writable when pointer type is kEraser.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kEraser,
                               gfx::PointF(50, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);
}

TEST_F(PanActionPointerEventTest, PanActionMoveCursor) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({::features::kSwipeToMoveCursor}, {});
  if (!::features::IsSwipeToMoveCursorEnabled())
    return;

  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <input type=password style='width: 100px; height: 100px;'>
  )HTML");

  // Pan action is expected to be kMoveCursorOrScroll for password inputs.
  PanActionTrackingWebFrameWidget* widget = GetWidget();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kMoveCursorOrScroll);
}

TEST_F(PanActionPointerEventTest, PanActionAdjustedForStylus) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <input type=text style='width: 100px; height: 100px;'>
  )HTML");

  PanActionTrackingWebFrameWidget* widget = GetWidget();

  // Expect pan action to result in a stroke.
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);
  ASSERT_EQ(GetDocument()
                .GetPage()
                ->GetChromeClient()
                .GetScreenInfo(*(GetDocument().GetFrame()))
                .handwriting_radius,
            kExpectedStylusHandwritingRadius);

  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(120, 120)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);
}

TEST_F(PanActionPointerEventTest, PanActionPostRadiusToInputThread) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <input type=text style='width: 100px; height: 100px;'>
  )HTML");

  // Send pointer down to the widget and expect the handwriting value to be
  // posted to the input thread.
  PanActionTrackingWebFrameWidget* widget = GetWidget();
  ASSERT_EQ(widget->widget_base_for_testing()
                ->widget_input_handler_manager()
                ->HandwritingRadiusOnInputThread(),
            kStylusWritableAdjustmentSizeDip);

  display::ScreenInfo screen_info;
  screen_info.device_scale_factor = 1.f;
  screen_info.handwriting_radius = kExpectedStylusHandwritingRadius;
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(screen_info);
  widget->widget_base_for_testing()->UpdateVisualProperties(visual_properties);
  test::RunPendingTasks();
  ASSERT_EQ(widget->widget_base_for_testing()
                ->widget_input_handler_manager()
                ->HandwritingRadiusOnInputThread(),
            kExpectedStylusHandwritingRadius);
}

TEST_F(PanActionPointerEventTest, PanActionNoneAndScroll) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <div id='target' style='width: 100px; height: 100px; touch-action: none'/>
  )HTML");

  PanActionTrackingWebFrameWidget* widget = GetWidget();

  // Pan action set to kNone when touch action does not allow panning.
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);

  // Pan action to be scroll when element under pointer allows panning but does
  // not allow both swipe to move cursor and stylus writing.
  Element* target = GetElementById("target");
  target->setAttribute(html_names::kStyleAttr,
                       AtomicString("touch-action: pan"));
  widget->UpdateLifecycle(WebLifecycleUpdate::kAll,
                          DocumentUpdateReason::kTest);
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kScroll);
}

TEST_F(PanActionPointerEventTest, PanActionNotSetWhenTouchActive) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <input type=text style='width: 100px; height: 100px;'>
  )HTML");

  std::unique_ptr<WebPointerEvent> event =
      CreateTestPointerEvent(WebInputEvent::Type::kPointerDown,
                             WebPointerProperties::PointerType::kPen,
                             gfx::PointF(50, 50), gfx::PointF(50, 50), 1, 1);
  PanActionTrackingWebFrameWidget* widget = GetWidget();

  // Send pointer down before move.
  widget->HandleInputEvent(
      WebCoalescedInputEvent(std::move(event), {}, {}, ui::LatencyInfo()));
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);

  // Pan action is not updated when touch is active.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);
}

TEST_F(PanActionPointerEventTest, PanActionAdjustedStylusWritable) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <input type=text style='width: 100px; height: 100px;'>
  )HTML");

  PanActionTrackingWebFrameWidget* widget = GetWidget();

  // Pan action adjusted as stylus writable for 15px around edit area with
  // pointer as kPen.
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(110, 110)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);

  // Pan action not adjusted when pointer type is kMouse.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kMouse,
                               gfx::PointF(110, 110)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_NE(widget->LastPanAction(), PanAction::kStylusWritable);

  // Pan action adjusted with pointer as kEraser.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kEraser,
                               gfx::PointF(110, 110)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);
}

TEST_F(PanActionPointerEventTest, PanActionAdjustedWithTappableNodeNearby) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <input type=text style='width: 100px; height: 100px;'>
    <button id='button1'>Button</button>
  )HTML");

  PanActionTrackingWebFrameWidget* widget = GetWidget();

  // Pan action adjusted as stylus writable below the editable node.
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 110)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);

  // On a tappable node to the right, then pan action is not writable.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(110, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_NE(widget->LastPanAction(), PanAction::kStylusWritable);
}

TEST_F(PanActionPointerEventTest, PanActionAdjustedWhenZoomed) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <style>
      html { zoom: 2; margin: 0; padding: 0; border: none; }
      body { margin: 0; padding: 0; border: none; }
    </style>
    <input type=text style='width: 50px; height: 50px; margin-top: 50px;'>
  )HTML");

  PanActionTrackingWebFrameWidget* widget = GetWidget();

  // Pan action adjusted as stylus writable for (15 / 2)px around edit area
  // with pointer as kPen.
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 94)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);

  // Pan action is stylus writable on editable node.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 125)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);

  // Pan action is not stylus writable outside of editable node.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(110, 225)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_NE(widget->LastPanAction(), PanAction::kStylusWritable);
}

TEST_F(PanActionPointerEventTest, PanActionSentAcrossFrames) {
  ScopedStylusHandwritingForTest stylus_handwriting(true);
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <style>body { margin: 0; } iframe { display: block; } </style>
    <input type=text style='width: 100px; height: 100px;' />
    <div style='margin: 0px;'>
      <iframe style='width: 500px; height: 500px;'
        srcdoc='<body style="margin: 0; height: 500px; width: 500px;
                touch-action: none"></body>'>
      </iframe>
    </div>
  )HTML");

  PanActionTrackingWebFrameWidget* widget = GetWidget();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);

  // Pan action is stylus writable on editable node.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);

  // Pan action is none on an Iframe with touch-action set as none.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(200, 200)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kNone);

  // Pan action is set stylus writable again outside iframe.
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseMoveEvent(WebPointerProperties::PointerType::kPen,
                               gfx::PointF(50, 50)),
      Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  test::RunPendingTasks();
  ASSERT_EQ(widget->LastPanAction(), PanAction::kStylusWritable);
}

TEST_F(PointerEventManagerTest,
       TouchPointerEventTimingAttributedToTargetFrame) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest child_resource("https://sub.example.com/child.html", "text/html");
  LoadURL("https://example.com/test.html");
  main_resource.Complete(R"HTML(
    <body style='margin: 0; padding: 0;'>
      <iframe id='child' src='https://sub.example.com/child.html'
              style='width: 300px; height: 300px; border: none;'></iframe>
    </body>
  )HTML");
  child_resource.Complete(R"HTML(
    <body style='margin: 0; padding: 0;'>
      <div id='target' style='width: 200px; height: 200px;'>Tap here</div>
    </body>
  )HTML");

  Compositor().BeginFrame();

  auto* callback = MakeGarbageCollected<CheckPointerEventListenerCallback>();
  GetDocument().addEventListener(event_type_names::kPointerdown, callback);

  auto* iframe = To<HTMLIFrameElement>(GetElementById("child"));
  ASSERT_TRUE(iframe);
  Document* child_document = iframe->contentDocument();
  ASSERT_TRUE(child_document);

  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerDown,
                             WebPointerProperties::PointerType::kTouch),
      {}, {}, ui::LatencyInfo()));
  WebView().MainFrameWidget()->HandleInputEvent(WebCoalescedInputEvent(
      CreateTestPointerEvent(WebInputEvent::Type::kPointerUp,
                             WebPointerProperties::PointerType::kTouch),
      {}, {}, ui::LatencyInfo()));

  WindowPerformance* main_perf =
      DOMWindowPerformance::performance(*GetDocument().domWindow());
  WindowPerformance* child_perf =
      DOMWindowPerformance::performance(*child_document->domWindow());
  ASSERT_TRUE(main_perf);
  ASSERT_TRUE(child_perf);

  EXPECT_EQ(0u,
            main_perf->eventCounts()->Map().at(event_type_names::kPointerdown));
  EXPECT_EQ(0u,
            main_perf->eventCounts()->Map().at(event_type_names::kPointerup));
  EXPECT_EQ(
      1u, child_perf->eventCounts()->Map().at(event_type_names::kPointerdown));
  EXPECT_EQ(1u,
            child_perf->eventCounts()->Map().at(event_type_names::kPointerup));
}

class TouchResizerPointerEventManagerTest : public PointerEventManagerTest {
 protected:
  void TearDown() override {
    pad_move_ = nullptr;
    PointerEventManagerTest::TearDown();
  }

  void LoadCrossOriginResizerPage() {
    WebView().MainFrameViewWidget()->Resize(gfx::Size(500, 500));
    SimRequest main_resource("https://example.com/test.html", "text/html");
    SimRequest child_resource("https://sub.example.com/child.html",
                              "text/html");
    LoadURL("https://example.com/test.html");
    main_resource.Complete(R"HTML(
      <!DOCTYPE html>
      <style>
        body { margin: 0; }
        #child {
          position: absolute; left: 0; top: 0;
          width: 200px; height: 200px; border: none;
        }
        #pad {
          position: absolute; left: 250px; top: 0;
          width: 220px; height: 220px;
        }
      </style>
      <iframe id="child" src="https://sub.example.com/child.html"></iframe>
      <div id="pad"></div>
    )HTML");
    child_resource.Complete(R"HTML(
      <!DOCTYPE html>
      <style>
        body { margin: 0; }
        #box {
          width: 100px; height: 100px; overflow: hidden; resize: both;
        }
      </style>
      <div id="box"></div>
      <script>
        new IntersectionObserver(() => {}, {trackVisibility: true, delay: 100})
            .observe(document.documentElement);
      </script>
    )HTML");
    Compositor().BeginFrame();

    // Past the IOv2 frame-stability threshold so initial pointerdowns on the
    // newly loaded cross-origin iframe are not discarded.
    event_timestamp_ = base::TimeTicks::Now() + base::Seconds(2);

    Element* pad = GetElementById("pad");
    ASSERT_TRUE(pad);
    pad_move_ = MakeGarbageCollected<CheckPointerEventListenerCallback>();
    pad->addEventListener(event_type_names::kPointermove, pad_move_);
  }

  Element* ChildBox() {
    auto* iframe = To<HTMLIFrameElement>(GetElementById("child"));
    return iframe && iframe->contentDocument()
               ? iframe->contentDocument()->getElementById(AtomicString("box"))
               : nullptr;
  }

  WebInputEventResult DispatchTouch(
      WebInputEvent::Type type,
      PointerId id,
      const gfx::PointF& pos,
      int modifiers = WebInputEvent::kNoModifiers) {
    WebPointerEvent event(
        type,
        WebPointerProperties(id, WebPointerProperties::PointerType::kTouch,
                             WebPointerProperties::Button::kLeft, pos, pos, 0,
                             0),
        /*width_param=*/1.0f, /*height_param=*/1.0f);
    event.SetModifiers(modifiers);
    event.SetTimeStamp(event_timestamp_);
    event.SetFrameScale(1.0f);
    event.hovering = false;
    WebInputEventResult result =
        GetEventHandler().HandlePointerEvent(event, {}, {});
    GetEventHandler().DispatchBufferedTouchEvents();
    return result;
  }

  void DispatchPadDrag(PointerId id) {
    DispatchTouch(WebInputEvent::Type::kPointerDown, id, gfx::PointF(300, 100));
    DispatchTouch(WebInputEvent::Type::kPointerMove, id, gfx::PointF(350, 150));
    DispatchTouch(WebInputEvent::Type::kPointerUp, id, gfx::PointF(350, 150));
    if (Compositor().NeedsBeginFrame()) {
      Compositor().BeginFrame();
    }
  }

  base::TimeTicks event_timestamp_;
  Persistent<CheckPointerEventListenerCallback> pad_move_;
};

TEST_F(TouchResizerPointerEventManagerTest,
       TouchResizerDragScopedToInitiatingPointer) {
  LoadCrossOriginResizerPage();
  Element* box = ChildBox();
  ASSERT_TRUE(box);
  PaintLayerScrollableArea* box_area = box->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(box_area);
  ASSERT_FALSE(box_area->InResizeMode());
  ASSERT_EQ(box->GetLayoutBox()->StitchedSize(),
            PhysicalSize(LayoutUnit(100), LayoutUnit(100)));
  ASSERT_EQ(pad_move_->numEventsReceived(), 0);

  // Pointer 1 starts a touch resize on #box in the cross-origin subframe.
  EXPECT_EQ(
      DispatchTouch(WebInputEvent::Type::kPointerDown, 1, gfx::PointF(95, 95)),
      WebInputEventResult::kHandledSuppressed);
  ASSERT_TRUE(box_area->InResizeMode());

  // Pointer 2 dragging #pad in the top-level document must not be hijacked.
  DispatchPadDrag(2);
  EXPECT_TRUE(box_area->InResizeMode());
  EXPECT_EQ(box->GetLayoutBox()->StitchedSize(),
            PhysicalSize(LayoutUnit(100), LayoutUnit(100)));
  EXPECT_EQ(pad_move_->numEventsReceived(), 1);

  // Pointer 1 still resizes #box and ends the drag on pointerup.
  EXPECT_EQ(DispatchTouch(WebInputEvent::Type::kPointerMove, 1,
                          gfx::PointF(135, 125)),
            WebInputEventResult::kHandledSuppressed);
  Compositor().BeginFrame();
  EXPECT_GT(box->GetLayoutBox()->StitchedSize().width, LayoutUnit(100));
  EXPECT_GT(box->GetLayoutBox()->StitchedSize().height, LayoutUnit(100));

  EXPECT_EQ(
      DispatchTouch(WebInputEvent::Type::kPointerUp, 1, gfx::PointF(135, 125)),
      WebInputEventResult::kHandledSuppressed);
  EXPECT_FALSE(box_area->InResizeMode());
}

TEST_F(TouchResizerPointerEventManagerTest,
       TouchResizerDragClearedOnAbortInvalidationAndRemoval) {
  LoadCrossOriginResizerPage();
  Element* box = ChildBox();
  ASSERT_TRUE(box);
  ASSERT_TRUE(box->GetDocument().GetFrame()->NeedsOcclusionTracking());
  ASSERT_TRUE(box->GetDocument().GetFrame()->HasCrossOriginAncestorFrame());
  Persistent<PaintLayerScrollableArea> box_area =
      box->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(box_area);
  ASSERT_FALSE(box_area->InResizeMode());
  ASSERT_EQ(box->GetLayoutBox()->StitchedSize(),
            PhysicalSize(LayoutUnit(100), LayoutUnit(100)));
  ASSERT_EQ(pad_move_->numEventsReceived(), 0);

  // 1. kPointerCancel clears resize state.
  EXPECT_EQ(
      DispatchTouch(WebInputEvent::Type::kPointerDown, 1, gfx::PointF(95, 95)),
      WebInputEventResult::kHandledSuppressed);
  ASSERT_TRUE(box_area->InResizeMode());
  EXPECT_EQ(DispatchTouch(WebInputEvent::Type::kPointerCancel, 1,
                          gfx::PointF(95, 95)),
            WebInputEventResult::kHandledSuppressed);
  EXPECT_FALSE(box_area->InResizeMode());
  DispatchPadDrag(1);
  EXPECT_EQ(pad_move_->numEventsReceived(), 1);
  EXPECT_EQ(box->GetLayoutBox()->StitchedSize(),
            PhysicalSize(LayoutUnit(100), LayoutUnit(100)));

  // 2. kPointerCausedUaAction interruption clears resize state.
  EXPECT_EQ(
      DispatchTouch(WebInputEvent::Type::kPointerDown, 2, gfx::PointF(95, 95)),
      WebInputEventResult::kHandledSuppressed);
  ASSERT_TRUE(box_area->InResizeMode());
  GetEventHandler().HandlePointerEvent(
      WebPointerEvent::CreatePointerCausesUaActionEvent(
          WebPointerProperties::PointerType::kTouch, event_timestamp_),
      {}, {});
  EXPECT_FALSE(box_area->InResizeMode());
  DispatchTouch(WebInputEvent::Type::kPointerUp, 2, gfx::PointF(95, 95));
  DispatchPadDrag(3);
  EXPECT_EQ(pad_move_->numEventsReceived(), 2);
  EXPECT_EQ(box->GetLayoutBox()->StitchedSize(),
            PhysicalSize(LayoutUnit(100), LayoutUnit(100)));

  // 3. kPointerUp targeting a recently moved IOv2 frame still ends the resize.
  EXPECT_EQ(
      DispatchTouch(WebInputEvent::Type::kPointerDown, 4, gfx::PointF(95, 95)),
      WebInputEventResult::kHandledSuppressed);
  ASSERT_TRUE(box_area->InResizeMode());
  EXPECT_EQ(
      DispatchTouch(WebInputEvent::Type::kPointerUp, 4, gfx::PointF(95, 95),
                    WebInputEvent::kTargetFrameMovedRecentlyForIOv2),
      WebInputEventResult::kHandledSuppressed);
  EXPECT_FALSE(box_area->InResizeMode());
  DispatchPadDrag(5);
  EXPECT_EQ(pad_move_->numEventsReceived(), 3);
  EXPECT_EQ(box->GetLayoutBox()->StitchedSize(),
            PhysicalSize(LayoutUnit(100), LayoutUnit(100)));

  // 4. Changing `resize` to `none` mid-drag clears state on the next move.
  EXPECT_EQ(
      DispatchTouch(WebInputEvent::Type::kPointerDown, 6, gfx::PointF(95, 95)),
      WebInputEventResult::kHandledSuppressed);
  ASSERT_TRUE(box_area->InResizeMode());
  box->SetInlineStyleProperty(CSSPropertyID::kResize, "none");
  Compositor().BeginFrame();
  DispatchTouch(WebInputEvent::Type::kPointerMove, 6, gfx::PointF(300, 100));
  EXPECT_FALSE(box_area->InResizeMode());
  EXPECT_EQ(pad_move_->numEventsReceived(), 4);
  DispatchTouch(WebInputEvent::Type::kPointerUp, 6, gfx::PointF(300, 100));

  // 5. Removing the resized element mid-drag clears LocalFrameRoot state via
  // DisposeImpl() without hitting ScrollManager DCHECKs.
  box->SetInlineStyleProperty(CSSPropertyID::kResize, "both");
  Compositor().BeginFrame();
  box_area = box->GetLayoutBox()->GetScrollableArea();
  ASSERT_TRUE(box_area);
  EXPECT_EQ(
      DispatchTouch(WebInputEvent::Type::kPointerDown, 7, gfx::PointF(95, 95)),
      WebInputEventResult::kHandledSuppressed);
  ASSERT_TRUE(box_area->InResizeMode());
  box->remove();
  Compositor().BeginFrame();
  EXPECT_FALSE(box_area->InResizeMode());
  EXPECT_NE(
      DispatchTouch(WebInputEvent::Type::kPointerUp, 7, gfx::PointF(300, 100)),
      WebInputEventResult::kHandledSuppressed);
}

TEST_F(PointerEventManagerTest,
       SkipsHitTestForCanceledNonHoveringPointersWhenEnabled) {
  EXPECT_EQ(RunCanceledPointerHitTestSequence(/*should_enable_feature=*/false),
            1u);
  EXPECT_EQ(RunCanceledPointerHitTestSequence(/*should_enable_feature=*/true),
            0u);
}

TEST_F(PointerEventManagerTest,
       SubframeShadowNodeRemovalUpdatesLocalFrameRoot) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest child_resource("https://example.com/child.html", "text/html");
  LoadURL("https://example.com/test.html");
  main_resource.Complete(R"HTML(
    <body style='margin:0'>
      <iframe id='child' src='https://example.com/child.html'
              style='width:200px;height:200px;border:none'></iframe>
    </body>
  )HTML");
  child_resource.Complete(R"HTML(
    <style>
      body { margin: 0; }
      div { width: 100px; height: 100px; touch-action: none; }
    </style>
    <div id='host'></div><div id='other'></div>
    <script>
      const inner = document.createElement('div');
      inner.id = 'inner';
      inner.style.cssText = 'width:100px;height:100px;touch-action:none';
      host.attachShadow({mode: 'closed'}).append(inner);
      inner.onpointerdown = e => {
        inner.releasePointerCapture(e.pointerId);
        inner.remove();
      };
      other.onpointerover = e => {
        document.title = e.relatedTarget ? e.relatedTarget.id : 'null';
      };
    </script>
  )HTML");
  Compositor().BeginFrame();

  GetEventHandler().HandlePointerEvent(
      *CreateTestPointerEvent(WebInputEvent::Type::kPointerDown,
                              WebPointerProperties::PointerType::kTouch,
                              gfx::PointF(50, 50), gfx::PointF(50, 50), 0, 0),
      {}, {});
  GetEventHandler().HandlePointerEvent(
      *CreateTestPointerEvent(WebInputEvent::Type::kPointerMove,
                              WebPointerProperties::PointerType::kTouch,
                              gfx::PointF(50, 150), gfx::PointF(50, 150), 0,
                              100),
      {}, {});

  auto* iframe = To<HTMLIFrameElement>(GetElementById("child"));
  EXPECT_EQ(iframe->contentDocument()->title(), "host");
}

TEST_F(PointerEventManagerTest,
       UserAgentShadowNodeRemovedDuringPointerOutNotExposed) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  resource.Complete(R"HTML(
    <style>
      body { margin: 0; }
      #host, #other { display: block; width: 100px; height: 100px; border: 0; padding: 0; }
    </style>
    <input id='host' type='text'><div id='other'></div>
    <script>
      host.onpointerout = () => { host.type = 'checkbox'; };
      other.onpointerover = e => {
        document.title = e.relatedTarget === host
                             ? 'host'
                             : (e.relatedTarget ? e.relatedTarget.tagName
                                                : 'null');
      };
    </script>
  )HTML");
  Compositor().BeginFrame();

  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(50, 50)),
      {}, {});
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(50, 150)),
      {}, {});

  EXPECT_EQ(GetDocument().title(), "host");
}

TEST_F(PointerEventManagerTest,
       NestedClosedShadowHostRemovedDuringPointerOutNotExposed) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  resource.Complete(R"HTML(
    <style>
      body { margin: 0; }
      div { width: 100px; height: 100px; }
    </style>
    <div id='outer'></div><div id='other'></div>
    <script>
      const inner = document.createElement('div');
      inner.id = 'inner';
      inner.style.cssText = 'width:100px;height:100px';
      const leaf = document.createElement('div');
      leaf.id = 'leaf';
      leaf.style.cssText = 'width:100px;height:100px';
      inner.attachShadow({mode: 'closed'}).append(leaf);
      outer.attachShadow({mode: 'closed'}).append(inner);

      const log = [];
      outer.onpointerout = () => inner.remove();
      outer.onpointerleave = () => log.push('leave');
      other.onpointerover = e => {
        log.push('over:' + (e.relatedTarget ? e.relatedTarget.id : 'null'));
        document.title = log.join(',');
      };
    </script>
  )HTML");
  Compositor().BeginFrame();

  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(50, 50)),
      {}, {});
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(50, 150)),
      {}, {});

  EXPECT_EQ(GetDocument().title(), "leave,over:outer");
}

TEST_F(PointerEventManagerTest,
       ShadowChildRemovedMovingToHostDoesNotFirePointerOver) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  resource.Complete(R"HTML(
    <style>
      body { margin: 0; }
      #host { width: 200px; height: 100px; }
    </style>
    <div id='host'></div>
    <script>
      const inner = document.createElement('div');
      inner.id = 'inner';
      inner.style.cssText = 'width:100px;height:100px';
      host.attachShadow({mode: 'closed'}).append(inner);
      inner.onpointerout = () => {
        inner.remove();
        document.title = 'out';
      };
      host.onpointerover = e => {
        document.title += ',over:' + (e.relatedTarget ? e.relatedTarget.id : 'null');
      };
    </script>
  )HTML");
  Compositor().BeginFrame();

  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(50, 50)),
      {}, {});
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(150, 50)),
      {}, {});

  EXPECT_EQ(GetDocument().title(), "out");
}

TEST_F(PointerEventManagerTest,
       ShadowNodeNotExposedWhenEnteredTargetMovesAcrossDocuments) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  resource.Complete(R"HTML(
    <style>
      body { margin: 0; }
      #host, #other { display: block; width: 100px; height: 100px; border: 0; padding: 0; }
    </style>
    <input id='host' type='text'><div id='other'></div>
    <iframe id='frame'></iframe>
    <script>
      host.onpointerout = () => frame.contentDocument.body.append(other);
      other.onpointerover = e => {
        document.title = e.relatedTarget ? e.relatedTarget.tagName : 'null';
      };
    </script>
  )HTML");
  Compositor().BeginFrame();

  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(50, 50)),
      {}, {});
  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(50, 150)),
      {}, {});

  EXPECT_EQ(GetDocument().title(), "null");
}

TEST_F(PointerEventManagerTest, SetPointerCaptureRejectsDisconnectedElement) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  resource.Complete(
      "<body style='margin:0'><div style='width:100px;height:100px'></div>"
      "</body>");
  Compositor().BeginFrame();

  GetEventHandler().HandleMousePressEvent(CreateTestMouseEvent(
      WebInputEvent::Type::kMouseDown, gfx::PointF(50, 50)));

  Element* disconnected = GetDocument().CreateRawElement(html_names::kDivTag);
  ASSERT_FALSE(disconnected->isConnected());

  GetEventHandler().SetPointerCapture(PointerEventFactory::kMouseId,
                                      disconnected);
  EXPECT_FALSE(GetEventHandler().HasPointerCapture(
      PointerEventFactory::kMouseId, disconnected));

  GetEventHandler().HandleMouseMoveEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseMove,
                           gfx::PointF(60, 60)),
      {}, {});
  GetEventHandler().HandleMouseReleaseEvent(
      CreateTestMouseEvent(WebInputEvent::Type::kMouseUp, gfx::PointF(60, 60)));
}

}  // namespace blink
