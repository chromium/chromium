// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/input/touch_event_manager.h"

#include <limits>
#include <optional>

#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/events/pointer_event.h"
#include "third_party/blink/renderer/core/events/touch_event.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/input/touch.h"
#include "third_party/blink/renderer/core/input/touch_list.h"
#include "third_party/blink/renderer/core/testing/sim/sim_compositor.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"

namespace blink {

class TouchEventManagerTest : public SimTest {
 protected:
  EventHandler& GetEventHandler() {
    return GetDocument().GetFrame()->GetEventHandler();
  }

  WebPointerEvent CreateTouchPointerEvent(WebInputEvent::Type type,
                                          int id = 1,
                                          float x = 100,
                                          float y = 100) {
    WebPointerEvent event(
        type,
        WebPointerProperties(id, WebPointerProperties::PointerType::kTouch,
                             WebPointerProperties::Button::kLeft,
                             gfx::PointF(x, y), gfx::PointF(x, y)),
        1, 1);
    event.SetFrameScale(1);
    return event;
  }
};

class CheckEventListenerCallback final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event* event) override {
    event_received_ = true;
  }

  bool HasReceivedEvent() const { return event_received_; }

 private:
  bool event_received_ = false;
};

class RecordForceListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event* event) override {
    if (auto* touch_event = DynamicTo<TouchEvent>(event)) {
      ASSERT_GT(touch_event->changedTouches()->length(), 0u);
      touch_force = touch_event->changedTouches()->item(0)->force();
    } else if (auto* pointer_event = DynamicTo<PointerEvent>(event)) {
      pointer_pressure = pointer_event->pressure();
    }
  }

  void Reset() {
    touch_force.reset();
    pointer_pressure.reset();
  }

  std::optional<float> touch_force;
  std::optional<float> pointer_pressure;
};

TEST_F(TouchEventManagerTest, LostTouchDueToInnerIframeRemove) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <body style='padding: 0px; width: 400px; height: 400px;'>
    <iframe id='target' style='width: 200px; height: 200px;'></iframe>
    </body>
  )HTML");
  auto* callback = MakeGarbageCollected<CheckEventListenerCallback>();
  GetDocument().body()->addEventListener(event_type_names::kTouchstart,
                                         callback);

  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerDown),
      Vector<WebPointerEvent>(), Vector<WebPointerEvent>());
  GetEventHandler().DispatchBufferedTouchEvents();

  GetElementById("target")->remove();

  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerUp),
      Vector<WebPointerEvent>(), Vector<WebPointerEvent>());
  GetEventHandler().DispatchBufferedTouchEvents();

  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerDown),
      Vector<WebPointerEvent>(), Vector<WebPointerEvent>());
  GetEventHandler().DispatchBufferedTouchEvents();

  ASSERT_TRUE(callback->HasReceivedEvent());
}

TEST_F(TouchEventManagerTest, AbosolutePosWithScrollAndZoom) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <body style='width: 1600px; height: 1600px;'>
    <input type='range' id='slideElement' value=0 style='
      position: absolute; left:100px; top:100px; width:200px; height:200px;'>
    </body>
  )HTML");
  GetDocument().GetFrame()->SetLayoutZoomFactor(2);
  Window().scrollToForTesting(100, 100);

  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerDown),
      Vector<WebPointerEvent>(), Vector<WebPointerEvent>());
  GetEventHandler().DispatchBufferedTouchEvents();

  auto* input = To<HTMLInputElement>(GetElementById("slideElement"));
  // Allow off by 1 error because it may result in different value in some
  // platform.
  EXPECT_NEAR(23, ParseToDoubleForNumberType(input->Value()), 1);
}

namespace {

class IntraFlushMutatingListener final : public NativeEventListener {
 public:
  explicit IntraFlushMutatingListener(HTMLInputElement* input)
      : input_(input) {}

  void Invoke(ExecutionContext*, Event* event) override {
    if (!mutated_) {
      mutated_ = true;
      input_->setType(AtomicString("checkbox"));
    }
    auto* touch_event = To<TouchEvent>(event);
    max_changed_touches_ =
        std::max(max_changed_touches_, touch_event->changedTouches()->length());
    RecordTargets(touch_event->touches());
    RecordTargets(touch_event->changedTouches());
  }

  unsigned MaxChangedTouches() const { return max_changed_touches_; }
  const HeapVector<Member<EventTarget>>& SeenTargets() const {
    return seen_targets_;
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(input_);
    visitor->Trace(seen_targets_);
    NativeEventListener::Trace(visitor);
  }

 private:
  void RecordTargets(TouchList* list) {
    for (unsigned i = 0; i < list->length(); ++i) {
      seen_targets_.push_back(list->item(i)->target());
    }
  }

  Member<HTMLInputElement> input_;
  bool mutated_ = false;
  unsigned max_changed_touches_ = 0;
  HeapVector<Member<EventTarget>> seen_targets_;
};

}  // namespace

TEST_F(TouchEventManagerTest, IntraFlushShadowRemovalDoesNotLeak) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <body style='margin: 0; width: 400px; height: 400px;'>
      <input id='inp' type='text' value='hello'
             style='position: absolute; left: 0; top: 0; width: 100px; height: 50px;'>
      <div id='light1'
           style='position: absolute; left: 0; top: 100px; width: 100px; height: 50px;'></div>
      <div id='light2'
           style='position: absolute; left: 0; top: 200px; width: 100px; height: 50px;'></div>
    </body>
  )HTML");
  Compositor().BeginFrame();

  auto* input = To<HTMLInputElement>(GetElementById("inp"));
  Element* light1 = GetElementById("light1");
  Element* light2 = GetElementById("light2");

  auto* listener = MakeGarbageCollected<IntraFlushMutatingListener>(input);
  input->addEventListener(event_type_names::kTouchmove, listener);
  light1->addEventListener(event_type_names::kTouchmove, listener);
  light2->addEventListener(event_type_names::kTouchmove, listener);

  // Start three touches: one on <input> (hits UA shadow DOM) and two on
  // light-DOM elements.
  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerDown, 1, 50, 25), {},
      {});
  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerDown, 2, 50, 125),
      {}, {});
  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerDown, 3, 50, 225),
      {}, {});
  GetEventHandler().DispatchBufferedTouchEvents();

  // Move all three touches in a single flush. The first listener mutates
  // inp.type, detaching the UA shadow node before the remaining light-DOM
  // target(s) are dispatched in the same flush.
  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerMove, 1, 60, 35), {},
      {});
  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerMove, 2, 60, 135),
      {}, {});
  GetEventHandler().HandlePointerEvent(
      CreateTouchPointerEvent(WebInputEvent::Type::kPointerMove, 3, 60, 235),
      {}, {});
  GetEventHandler().DispatchBufferedTouchEvents();

  EXPECT_EQ(3u, listener->MaxChangedTouches());
  ASSERT_FALSE(listener->SeenTargets().empty());
  for (EventTarget* target : listener->SeenTargets()) {
    EXPECT_TRUE(target == input || target == light1 || target == light2 ||
                target == &GetDocument())
        << "Leaked unexpected target: "
        << (target && target->ToNode() ? target->ToNode()->DebugName()
                                       : String("null"));
  }
}

TEST_F(TouchEventManagerTest, TouchForceNormalization) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <body style='padding: 0px; width: 400px; height: 400px;'></body>
  )HTML");

  auto* listener = MakeGarbageCollected<RecordForceListener>();
  for (const auto& type :
       {event_type_names::kTouchstart, event_type_names::kTouchmove,
        event_type_names::kTouchend, event_type_names::kPointerdown,
        event_type_names::kPointermove, event_type_names::kPointerup}) {
    GetDocument().body()->addEventListener(type, listener);
  }

  auto dispatch = [&](WebInputEvent::Type type, float force,
                      int modifiers = WebInputEvent::kLeftButtonDown) {
    listener->Reset();
    WebPointerEvent event = CreateTouchPointerEvent(type);
    event.force = force;
    event.moved_beyond_slop_region = true;
    event.SetModifiers(modifiers);
    GetEventHandler().HandlePointerEvent(event, Vector<WebPointerEvent>(),
                                         Vector<WebPointerEvent>());
    GetEventHandler().DispatchBufferedTouchEvents();
  };

  const float kNaN = std::numeric_limits<float>::quiet_NaN();

  // Unknown (NaN) force normalizes to 0 in Touch.force, while
  // PointerEvent.pressure reports 0.5 while active and 0 on release.
  dispatch(WebInputEvent::Type::kPointerDown, kNaN);
  EXPECT_EQ(listener->pointer_pressure, 0.5f);
  EXPECT_EQ(listener->touch_force, 0.0f);

  // Known finite force passes through unchanged.
  dispatch(WebInputEvent::Type::kPointerMove, 0.42f);
  EXPECT_EQ(listener->pointer_pressure, 0.42f);
  EXPECT_EQ(listener->touch_force, 0.42f);

  dispatch(WebInputEvent::Type::kPointerUp, kNaN, WebInputEvent::kNoModifiers);
  EXPECT_EQ(listener->pointer_pressure, 0.0f);
  EXPECT_EQ(listener->touch_force, 0.0f);
}

}  // namespace blink
