// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/events/mouse_event.h"

#include <limits>
#include <tuple>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_mouse_event_init.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/focus_event.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "ui/gfx/geometry/point.h"

namespace blink {

class MouseEventScreenClientPagePositionTest
    : public ::testing::TestWithParam<std::tuple<double, double>> {};
class MouseEventLayerPositionTest
    : public ::testing::TestWithParam<std::tuple<double, double>> {};

TEST_P(MouseEventScreenClientPagePositionTest, PositionAsExpected) {
  MouseEvent& mouse_event = *MouseEvent::Create();
  double input_location = std::get<0>(GetParam());
  double expected_location = std::get<1>(GetParam());
  mouse_event.InitCoordinatesForTesting(input_location, input_location,
                                        input_location, input_location);

  ASSERT_EQ(mouse_event.clientX(), expected_location);
  ASSERT_EQ(mouse_event.clientY(), expected_location);
  ASSERT_EQ(mouse_event.screenX(), expected_location);
  ASSERT_EQ(mouse_event.screenY(), expected_location);
  ASSERT_EQ(mouse_event.pageX(), expected_location);
  ASSERT_EQ(mouse_event.pageY(), expected_location);
}

INSTANTIATE_TEST_SUITE_P(
    MouseEventScreenClientPagePositionNoOverflow,
    MouseEventScreenClientPagePositionTest,
    ::testing::Values(
        std::make_tuple(std::numeric_limits<int>::min() * 1.0,
                        std::numeric_limits<int>::min() * 1.0),
        std::make_tuple(std::numeric_limits<int>::min() * 1.0 - 1.55,
                        std::numeric_limits<int>::min() * 1.0 - 2.0),
        std::make_tuple(std::numeric_limits<int>::max() * 1.0,
                        std::numeric_limits<int>::max() * 1.0),
        std::make_tuple(std::numeric_limits<int>::max() * 1.0 + 1.55,
                        std::numeric_limits<int>::max() * 1.0 + 1.00),
        std::make_tuple(std::numeric_limits<double>::lowest(),
                        std::ceil(std::numeric_limits<double>::lowest())),
        std::make_tuple(std::numeric_limits<double>::lowest() + 1.45,
                        std::ceil(std::numeric_limits<double>::lowest() +
                                  1.45)),
        std::make_tuple(std::numeric_limits<double>::max(),
                        std::floor(std::numeric_limits<double>::max())),
        std::make_tuple(std::numeric_limits<double>::max() - 1.45,
                        std::floor(std::numeric_limits<double>::max() -
                                   1.45))));

TEST_P(MouseEventLayerPositionTest, LayerPositionAsExpected) {
  gfx::PointF input_layer_location(std::get<0>(GetParam()),
                                   std::get<0>(GetParam()));
  gfx::Point expected_layer_location(std::get<1>(GetParam()),
                                     std::get<1>(GetParam()));

  MouseEventInit& mouse_event_init = *MouseEventInit::Create();
  mouse_event_init.setClientX(input_layer_location.x());
  mouse_event_init.setClientY(input_layer_location.y());
  MouseEvent* mouse_event = MakeGarbageCollected<MouseEvent>(
      /*script_state=*/nullptr, event_type_names::kMousedown,
      &mouse_event_init);

  ASSERT_EQ(mouse_event->layerX(), expected_layer_location.x());
  ASSERT_EQ(mouse_event->layerY(), expected_layer_location.y());
}

INSTANTIATE_TEST_SUITE_P(
    MouseEventLayerPositionNoOverflow,
    MouseEventLayerPositionTest,
    ::testing::Values(
        std::make_tuple(std::numeric_limits<int>::min() * 1.0,
                        std::numeric_limits<int>::min()),
        std::make_tuple(std::numeric_limits<int>::min() * 1.0 - 1.45,
                        std::numeric_limits<int>::min()),
        std::make_tuple(std::numeric_limits<int>::max() * 1.0,
                        std::numeric_limits<int>::max()),
        std::make_tuple(std::numeric_limits<int>::max() * 1.0 + 1.45,
                        std::numeric_limits<int>::max()),
        std::make_tuple(std::numeric_limits<double>::lowest(),
                        std::numeric_limits<int>::min()),
        std::make_tuple(std::numeric_limits<double>::lowest() + 1.45,
                        std::numeric_limits<int>::min()),
        std::make_tuple(std::numeric_limits<double>::max(),
                        std::numeric_limits<int>::max()),
        std::make_tuple(std::numeric_limits<double>::max() - 1.45,
                        std::numeric_limits<int>::max())));

class MouseEventTest : public RenderingTest {};

TEST_F(MouseEventTest, LayerXY) {
  SetBodyInnerHTML(R"HTML(
        <div style='overflow:scroll; width: 100px; height: 100px'>
          <div id=target></div>
        </div>
        )HTML");
  UpdateAllLifecyclePhasesForTest();

  Node* target = GetElementById("target");

  MouseEventInit& mouse_event_init = *MouseEventInit::Create();
  MouseEvent* mouse_event = MakeGarbageCollected<MouseEvent>(
      /*script_state=*/nullptr, event_type_names::kMousedown,
      &mouse_event_init);
  mouse_event->SetTarget(target);
  EXPECT_EQ(mouse_event->layerX(), 0);
  EXPECT_EQ(mouse_event->layerY(), 0);
}

TEST_F(MouseEventTest, LayerXYWithTransform) {
  SetBodyInnerHTML(R"HTML(
        <style>
          div { width: 100px; height: 100px; transform-origin: 0 0; }
        </style>
        <div id="target" style="transform: scale(2);padding: 10px">
          <div id="target" style="transform: scale(2);" >
            <div id="inner" style="background: lightblue"></div>
          </div>
        </div>
        )HTML");
  UpdateAllLifecyclePhasesForTest();

  Node* target = GetElementById("inner");

  MouseEventInit& mouse_event_init = *MouseEventInit::Create();
  MouseEvent* mouse_event = MakeGarbageCollected<MouseEvent>(
      /*script_state=*/nullptr, event_type_names::kMousedown,
      &mouse_event_init);
  mouse_event->SetTarget(target);
  EXPECT_EQ(mouse_event->layerX(), -28);
  EXPECT_EQ(mouse_event->layerY(), -28);
}

TEST_F(MouseEventTest, PseudoElementTargetAndRelatedTargetNotExposed) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scroller { overflow: scroll; }
      #scroller::scroll-button(block-end) { content: ""; }
    </style>
    <div id="scroller"></div>
    <div id="other"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* scroller = GetElementById("scroller");
  ASSERT_TRUE(scroller);
  Element* other = GetElementById("other");
  ASSERT_TRUE(other);
  PseudoElement* scroll_button =
      scroller->GetPseudoElement(kPseudoIdScrollButtonBlockEnd);
  ASSERT_TRUE(scroll_button);
  ASSERT_TRUE(scroll_button->isConnected());

  auto make_mouse = [](const AtomicString& type, Node* target,
                       Node* related = nullptr) {
    auto* event = MakeGarbageCollected<MouseEvent>(
        /*script_state=*/nullptr, type, MouseEventInit::Create());
    event->SetTarget(target);
    event->SetRelatedTarget(related);
    return event;
  };
  auto make_focus = [](const AtomicString& type, Node* target,
                       Node* related = nullptr) {
    auto* event = FocusEvent::Create(type, Event::Bubbles::kNo, nullptr, 0,
                                     related, nullptr);
    event->SetTarget(target);
    return event;
  };

  auto check_mouse = [](const char* label, MouseEvent* e, Node* target,
                        Node* related, Node* to, Node* from) {
    SCOPED_TRACE(label);
    EXPECT_EQ(e->target(), target);
    EXPECT_EQ(e->relatedTarget(), related);
    EXPECT_EQ(e->toElement(), to);
    EXPECT_EQ(e->fromElement(), from);
  };
  auto check_focus = [](const char* label, FocusEvent* e, Node* target,
                        Node* related) {
    SCOPED_TRACE(label);
    EXPECT_EQ(e->target(), target);
    EXPECT_EQ(e->relatedTarget(), related);
  };

  auto* mousedown = make_mouse(event_type_names::kMousedown, scroll_button);
  auto* mouseover =
      make_mouse(event_type_names::kMouseover, other, scroll_button);
  auto* mouseout_from =
      make_mouse(event_type_names::kMouseout, scroll_button, other);
  auto* mouseout_to =
      make_mouse(event_type_names::kMouseout, other, scroll_button);
  auto* mouseleave_to =
      make_mouse(event_type_names::kMouseleave, other, scroll_button);
  auto* focus_null = make_focus(event_type_names::kFocus, scroll_button);
  auto* focus_from_pseudo =
      make_focus(event_type_names::kFocus, other, scroll_button);
  auto* blur_from_pseudo =
      make_focus(event_type_names::kBlur, scroll_button, other);

  auto check_all = [&](const char* phase, Element* expected_target,
                       Element* expected_related) {
    SCOPED_TRACE(phase);
    check_mouse("mousedown", mousedown, expected_target, nullptr,
                expected_target, nullptr);
    check_mouse("mouseover", mouseover, other, expected_related, other,
                expected_related);
    check_mouse("mouseout_from", mouseout_from, expected_target, other, other,
                expected_target);
    check_mouse("mouseout_to", mouseout_to, other, expected_related,
                expected_related, other);
    check_mouse("mouseleave_to", mouseleave_to, other, expected_related,
                expected_related, other);
    check_focus("focus_null", focus_null, expected_target, nullptr);
    check_focus("focus_from_pseudo", focus_from_pseudo, other,
                expected_related);
    check_focus("blur_from_pseudo", blur_from_pseudo, expected_target, other);
  };

  check_all("connected", scroller, scroller);
  scroller->SetInlineStyleProperty(CSSPropertyID::kDisplay, CSSValueID::kNone);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(scroll_button->isConnected());
  // Disposing a pseudo-element must not cause a cached event's relatedTarget
  // to change, whereas target() resolves on read.
  check_all("cached after disposal", nullptr, scroller);

  auto* disposed_mouseover =
      make_mouse(event_type_names::kMouseover, other, scroll_button);
  auto* disposed_mouseout_to =
      make_mouse(event_type_names::kMouseout, other, scroll_button);
  auto* disposed_focus =
      make_focus(event_type_names::kFocus, other, scroll_button);

  {
    SCOPED_TRACE("created after disposal");
    check_mouse("disposed_mouseover", disposed_mouseover, other, nullptr, other,
                nullptr);
    check_mouse("disposed_mouseout_to", disposed_mouseout_to, other, nullptr,
                nullptr, other);
    check_focus("disposed_focus", disposed_focus, other, nullptr);
  }
}

}  // namespace blink
