// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/page/autoscroll_controller.h"

#include "base/run_loop.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/script_evaluation_result.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/range.h"
#include "third_party/blink/renderer/core/editing/dom_selection.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/selection_controller.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/frame/web_remote_frame_impl.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/scroll/scroll_animator_base.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/timing/event_timing/event_timing.h"

namespace blink {

class AutoscrollControllerTest : public SimTest {
 public:
  AutoscrollController& GetAutoscrollController() {
    return WebView().GetPage()->GetAutoscrollController();
  }
};

// Ensure Autoscroll not crash by layout called in UpdateSelectionForMouseDrag.
TEST_F(AutoscrollControllerTest,
       CrashWhenLayoutStopAnimationBeforeScheduleAnimation) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  WebView().SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      #scrollable {
        overflow: auto;
        width: 10px;
        height: 10px;
      }
    </style>
    <div id='scrollable'>
      <p id='p'>Some text here for selection autoscroll.</p>
      <p>Some text here for selection autoscroll.</p>
      <p>Some text here for selection autoscroll.</p>
      <p>Some text here for selection autoscroll.</p>
      <p>Some text here for selection autoscroll.</p>
      <p>Some text here for selection autoscroll.</p>
      <p>Some text here for selection autoscroll.</p>
      <p>Some text here for selection autoscroll.</p>
    </div>
  )HTML");

  Compositor().BeginFrame();

  AutoscrollController& controller = GetAutoscrollController();
  Document& document = GetDocument();

  Element* scrollable = document.getElementById(AtomicString("scrollable"));
  DCHECK(scrollable);
  DCHECK(scrollable->GetLayoutObject());

  WebMouseEvent event(WebInputEvent::Type::kMouseDown, gfx::PointF(5, 5),
                      gfx::PointF(5, 5), WebPointerProperties::Button::kLeft, 0,
                      WebInputEvent::Modifiers::kLeftButtonDown,
                      base::TimeTicks::Now());
  event.SetFrameScale(1);

  GetDocument().GetFrame()->GetEventHandler().HandleMousePressEvent(event);

  controller.StartAutoscrollForSelection(scrollable->GetLayoutObject());

  DCHECK(controller.IsAutoscrolling());

  // Hide scrollable here will cause UpdateSelectionForMouseDrag stop animation.
  scrollable->SetInlineStyleProperty(CSSPropertyID::kDisplay,
                                     CSSValueID::kNone);

  // BeginFrame will call AutoscrollController::Animate.
  Compositor().BeginFrame();

  EXPECT_FALSE(controller.IsAutoscrolling());
}

// Ensure that autoscrolling continues when the MouseLeave event is fired.
TEST_F(AutoscrollControllerTest, ContinueAutoscrollAfterMouseLeaveEvent) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      #scrollable {
        width: 820px;
        height: 620px;
      }
    </style>
    <div id='scrollable'></div>
  )HTML");

  Compositor().BeginFrame();

  AutoscrollController& controller = GetAutoscrollController();

  EXPECT_FALSE(controller.IsAutoscrolling());

  LocalFrame* frame = GetDocument().GetFrame();
  Node* document_node = GetDocument().documentElement();
  controller.StartMiddleClickAutoscroll(
      frame, document_node->parentNode()->GetLayoutBox(), gfx::PointF(),
      gfx::PointF());

  EXPECT_TRUE(controller.IsAutoscrolling());

  WebMouseEvent mouse_leave_event(WebInputEvent::Type::kMouseLeave,
                                  WebInputEvent::kNoModifiers,
                                  base::TimeTicks::Now());
  mouse_leave_event.SetFrameScale(1);

  frame->GetEventHandler().HandleMouseLeaveEvent(mouse_leave_event);

  EXPECT_TRUE(controller.IsAutoscrolling());
}

// Ensure that autoscrolling stops when scrolling is no longer available.
TEST_F(AutoscrollControllerTest, StopAutoscrollOnResize) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      #scrollable {
        width: 820px;
        height: 620px;
      }
    </style>
    <div id='scrollable'></div>
  )HTML");

  Compositor().BeginFrame();

  AutoscrollController& controller = GetAutoscrollController();

  EXPECT_FALSE(controller.IsAutoscrolling());

  LocalFrame* frame = GetDocument().GetFrame();
  controller.StartMiddleClickAutoscroll(frame, GetDocument().GetLayoutView(),
                                        gfx::PointF(), gfx::PointF());

  EXPECT_TRUE(controller.IsAutoscrolling());

  // Confirm that it correctly stops autoscrolling when scrolling is no longer
  // possible
  WebView().MainFrameViewWidget()->Resize(gfx::Size(840, 640));

  WebMouseEvent mouse_move_event(WebInputEvent::Type::kMouseMove,
                                 WebInputEvent::kNoModifiers,
                                 base::TimeTicks::Now());

  frame->GetEventHandler().HandleMouseMoveEvent(
      mouse_move_event, Vector<WebMouseEvent>(), Vector<WebMouseEvent>());

  EXPECT_FALSE(controller.IsAutoscrolling());

  // Confirm that autoscrolling doesn't restart when scrolling is available
  // again
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));

  WebMouseEvent mouse_move_event2(WebInputEvent::Type::kMouseMove,
                                  WebInputEvent::kNoModifiers,
                                  base::TimeTicks::Now());

  frame->GetEventHandler().HandleMouseMoveEvent(
      mouse_move_event2, Vector<WebMouseEvent>(), Vector<WebMouseEvent>());

  EXPECT_FALSE(controller.IsAutoscrolling());

  // And finally confirm that autoscrolling can start again.
  controller.StartMiddleClickAutoscroll(frame, GetDocument().GetLayoutView(),
                                        gfx::PointF(), gfx::PointF());

  EXPECT_TRUE(controller.IsAutoscrolling());
}

// Ensure that middle click autoscroll is not propagated in a direction when
// propagation is not allowed.
TEST_F(AutoscrollControllerTest, AutoscrollIsNotPropagated) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <html>
      <head>
        <style>
          #scrollable {
            width: 820px;
            height: 620px;
            overflow: auto;
            overscroll-behavior: contain;
          }
          #inner {
            width: 2500px;
            background-color: aqua;
            height: 100px;
          }
        </style>
      </head>
      <body style='width: 3000px; height: 3000px;'>
        <div id="scrollable">
          <div id="inner"></div>
        </div>
      </body>
    </html>
  )HTML");

  Compositor().BeginFrame();

  AutoscrollController& controller = GetAutoscrollController();

  EXPECT_FALSE(controller.IsAutoscrolling());

  LocalFrame* frame = GetDocument().GetFrame();
  LayoutBox* scrollable = GetElementById("scrollable")->GetLayoutBox();

  controller.StartMiddleClickAutoscroll(
      frame, scrollable, gfx::PointF(15.0, 15.0), gfx::PointF(15.0, 15.0));

  EXPECT_TRUE(controller.IsAutoscrolling());
  EXPECT_TRUE(controller.horizontal_autoscroll_layout_box_);
  EXPECT_FALSE(controller.vertical_autoscroll_layout_box_);
}

// Ensure that middle click autoscroll is propagated in a direction when
// overscroll-behavior is set to auto for a that direction.
TEST_F(AutoscrollControllerTest, AutoscrollIsPropagatedInYDirection) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <html>
      <head>
        <style>
          #scrollable {
            width: 820px;
            height: 620px;
            overflow: auto;
            overscroll-behavior-x: contain;
          }
          #inner {
            width: 1000px;
            background-color: aqua;
            height: 100px;
          }
        </style>
      </head>
      <body style='width: 3000px; height: 3000px;'>
        <div id="scrollable">
          <div id="inner"></div>
        </div>
      </body>
    </html>
  )HTML");

  Compositor().BeginFrame();

  AutoscrollController& controller = GetAutoscrollController();

  EXPECT_FALSE(controller.IsAutoscrolling());

  LocalFrame* frame = GetDocument().GetFrame();
  LayoutBox* scrollable = GetElementById("scrollable")->GetLayoutBox();

  controller.StartMiddleClickAutoscroll(
      frame, scrollable, gfx::PointF(15.0, 15.0), gfx::PointF(15.0, 15.0));

  EXPECT_TRUE(controller.IsAutoscrolling());
  EXPECT_TRUE(controller.vertical_autoscroll_layout_box_);
  EXPECT_TRUE(controller.horizontal_autoscroll_layout_box_);
}

TEST_F(AutoscrollControllerTest, TextSelectionAutoScroll) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));

  GetDocument().GetSettings()->SetScriptEnabled(true);
  Element* script = GetDocument().CreateRawElement(html_names::kScriptTag);
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <style>
      #targetDiv {
          width: 200px;
          height: 200px;
          overflow: scroll;
      }

      #innerDiv {
          width: 4000px;
          height: 4000px;
      }
    </style>
    <body style='margin:0'>
      <div id='targetDiv'>
      <div id='innerDiv'>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
        <p>Test test test test test test...</p>
      </div>
      </div>
      <p id='log'></p>
  </body>
  )HTML");

  script->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    let eventCounts = {pointerdown: 0, scroll: 0};
    let target = document.getElementById('targetDiv');
    for (let evt in eventCounts) {
      target.addEventListener(evt, function(e) {
        eventCounts[e.type]++;
        let log = document.getElementById('log');
        log.innerText += " " + e.type;
       });
    }
  )HTML");
  GetDocument().body()->AppendChild(script);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  Compositor().BeginFrame();

  AutoscrollController& controller = GetAutoscrollController();
  Document& document = GetDocument();

  Element* scrollable = document.getElementById(AtomicString("targetDiv"));
  DCHECK(scrollable);
  DCHECK(scrollable->GetLayoutObject());

  WebMouseEvent event(WebInputEvent::Type::kMouseDown, gfx::PointF(10, 10),
                      gfx::PointF(10, 10), WebPointerProperties::Button::kLeft,
                      1, WebInputEvent::Modifiers::kLeftButtonDown,
                      base::TimeTicks::Now());
  event.SetFrameScale(1);
  GetDocument().GetFrame()->GetEventHandler().HandleMousePressEvent(event);

  controller.StartAutoscrollForSelection(scrollable->GetLayoutObject());

  DCHECK(controller.IsAutoscrolling());

  WebMouseEvent mouse_event(
      WebInputEvent::Type::kMouseMove, gfx::PointF(50, 150),
      gfx::PointF(50, 150), WebPointerProperties::Button::kLeft, 1,
      WebInputEvent::Modifiers::kLeftButtonDown, base::TimeTicks::Now());
  GetDocument().GetFrame()->GetEventHandler().HandleMouseMoveEvent(
      mouse_event, Vector<WebMouseEvent>(), Vector<WebMouseEvent>());
  ScrollableArea* scrollable_area =
      scrollable->GetLayoutBox()->GetScrollableArea();

  controller.Animate();
  EXPECT_TRUE(controller.AutoscrollInProgress());

  Compositor().BeginFrame();

  mouse_event.SetPositionInWidget(100, 200);
  mouse_event.SetPositionInScreen(100, 200);
  GetDocument().GetFrame()->GetEventHandler().HandleMouseMoveEvent(
      mouse_event, Vector<WebMouseEvent>(), Vector<WebMouseEvent>());

  controller.Animate();
  LocalDOMWindow* current_window = GetDocument().GetFrame()->DomWindow();
  ASSERT_TRUE(current_window);
  EventTiming& event_timing = EventTiming::From(*current_window);
  EXPECT_TRUE(controller.AutoscrollInProgress());
  EXPECT_GT(scrollable_area->GetScrollOffset().y(), 0);
  EXPECT_TRUE(event_timing.IsAutoscrollActive());

  Compositor().BeginFrame();
  EXPECT_GT(scrollable_area->GetScrollOffset().y(), 0);
  EXPECT_TRUE(event_timing.IsAutoscrollActive());

  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  GetDocument().GetFrame()->GetEventHandler().HandleMouseReleaseEvent(
      mouse_event);

  Compositor().BeginFrame();
  EXPECT_FALSE(controller.AutoscrollInProgress());
  EXPECT_FALSE(event_timing.IsAutoscrollActive());

  WebElement element = GetElementById("log");
  EXPECT_EQ("pointerdown scroll", element.InnerHTML().Utf8());

  const auto selection =
      GetDocument().GetFrame()->Selection().GetSelectionInDomTree();
  ASSERT_TRUE(selection.IsRange());
  Range* range =
      CreateRange(EphemeralRange(selection.Anchor(), selection.Focus()));
  ASSERT_TRUE(range);
  EXPECT_GT(range->GetText().length(), 0u);
}

TEST_F(AutoscrollControllerTest, PageVisibilityChangeCancelsAutoscroll) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));

  GetDocument().GetSettings()->SetScriptEnabled(true);
  static const char* kAutoscrollHTML = R"HTML(
      <!DOCTYPE html>
      <meta name='viewport' content='width=device-width'/>
      <style>
      html, body { margin: 0; }
      .spacer { height: 10000px; }
      </style>
      <div class=spacer></div>
    )HTML";
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(kAutoscrollHTML);
  AutoscrollController& controller = GetAutoscrollController();

  EXPECT_FALSE(controller.IsAutoscrolling());

  LocalFrame* frame = GetDocument().GetFrame();
  controller.StartMiddleClickAutoscroll(frame, GetDocument().GetLayoutView(),
                                        gfx::PointF(), gfx::PointF());

  EXPECT_TRUE(controller.IsAutoscrolling());

  frame->GetPage()->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHidden, /*is_initial_state=*/false);

  EXPECT_FALSE(controller.IsAutoscrolling());
}

TEST_F(AutoscrollControllerTest, PageLoadCancelsAutoscroll) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));

  GetDocument().GetSettings()->SetScriptEnabled(true);
  static const char* kAutoscrollHTML = R"HTML(
      <!DOCTYPE html>
      <meta name='viewport' content='width=device-width'/>
      <style>
      html, body { margin: 0; }
      .spacer { height: 10000px; }
      </style>
      <div class=spacer></div>
    )HTML";
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(kAutoscrollHTML);
  AutoscrollController& controller = GetAutoscrollController();

  EXPECT_FALSE(controller.IsAutoscrolling());

  LocalFrame* frame = GetDocument().GetFrame();
  controller.StartMiddleClickAutoscroll(frame, GetDocument().GetLayoutView(),
                                        gfx::PointF(), gfx::PointF());

  EXPECT_TRUE(controller.IsAutoscrolling());

  SimRequest request_2("https://example.com/test_2.html", "text/html");
  LoadURL("https://example.com/test_2.html");
  request_2.Complete(kAutoscrollHTML);

  EXPECT_FALSE(controller.IsAutoscrolling());
}

// Drag and drop ends the autoscroll that is in progress. When that is a middle
// click autoscroll, the browser has to be told that it ended.
TEST_F(AutoscrollControllerTest, DragAndDropEndsMiddleClickAutoscroll) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      html, body { margin: 0; }
      .spacer { height: 10000px; }
    </style>
    <div class=spacer></div>
  )HTML");
  Compositor().BeginFrame();

  AutoscrollController& controller = GetAutoscrollController();
  LocalFrame* frame = GetDocument().GetFrame();
  controller.StartMiddleClickAutoscroll(frame, GetDocument().GetLayoutView(),
                                        gfx::PointF(), gfx::PointF());
  ASSERT_TRUE(controller.MiddleClickAutoscrollInProgress());

  frame_test_helpers::TestWebFrameWidgetHost& widget_host =
      GetWebFrameWidget().WidgetHost();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_host.AutoscrollEndCount());

  // A drag over the middle of the page, away from the edges where a drag
  // starts its own autoscroll.
  controller.UpdateDragAndDrop(GetDocument().body(), gfx::PointF(400, 300),
                               base::TimeTicks::Now());
  EXPECT_FALSE(controller.MiddleClickAutoscrollInProgress());

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_host.AutoscrollEndCount());
}

// A page can have more than one local root in a process. The browser is told
// that a middle click autoscroll ended through the local root that it started
// in, whichever frame the request to stop it comes from.
TEST_F(AutoscrollControllerTest,
       MiddleClickAutoscrollEndGoesThroughLocalRootItStartedIn) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <iframe></iframe>
  )HTML");
  Compositor().BeginFrame();

  // Replace the iframe with a remote frame that has a local child. The child
  // is a second local root, with its own widget.
  WebRemoteFrameImpl* remote_frame = frame_test_helpers::CreateRemote();
  frame_test_helpers::SwapRemoteFrame(MainFrame().FirstChild(), remote_frame);
  WebLocalFrameImpl* local_child =
      WebViewHelper().CreateLocalChild(*remote_frame);
  LocalFrame* child_frame = local_child->GetFrame();
  ASSERT_TRUE(child_frame->IsLocalRoot());
  child_frame->View()->UpdateAllLifecyclePhasesForTest();

  AutoscrollController& controller = GetAutoscrollController();
  controller.StartMiddleClickAutoscroll(
      child_frame, child_frame->GetDocument()->GetLayoutView(), gfx::PointF(),
      gfx::PointF());
  ASSERT_TRUE(controller.MiddleClickAutoscrollInProgress());

  frame_test_helpers::TestWebFrameWidgetHost& main_widget_host =
      GetWebFrameWidget().WidgetHost();
  frame_test_helpers::TestWebFrameWidgetHost& child_widget_host =
      static_cast<frame_test_helpers::TestWebFrameWidget*>(
          local_child->FrameWidgetImpl())
          ->WidgetHost();

  controller.StopMiddleClickAutoscroll(GetDocument().GetFrame());
  EXPECT_FALSE(controller.MiddleClickAutoscrollInProgress());

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, main_widget_host.AutoscrollEndCount());
  EXPECT_EQ(1u, child_widget_host.AutoscrollEndCount());
}

// The browser can tell a widget to leave middle click autoscroll. That only
// stops an autoscroll that started in the local root of that widget.
TEST_F(AutoscrollControllerTest, BrowserStopsMiddleClickAutoscrollOfWidget) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <iframe></iframe>
  )HTML");
  Compositor().BeginFrame();

  WebRemoteFrameImpl* remote_frame = frame_test_helpers::CreateRemote();
  frame_test_helpers::SwapRemoteFrame(MainFrame().FirstChild(), remote_frame);
  WebLocalFrameImpl* local_child =
      WebViewHelper().CreateLocalChild(*remote_frame);
  LocalFrame* child_frame = local_child->GetFrame();
  child_frame->View()->UpdateAllLifecyclePhasesForTest();

  AutoscrollController& controller = GetAutoscrollController();
  controller.StartMiddleClickAutoscroll(
      child_frame, child_frame->GetDocument()->GetLayoutView(), gfx::PointF(),
      gfx::PointF());
  ASSERT_TRUE(controller.MiddleClickAutoscrollInProgress());

  auto* child_widget = static_cast<frame_test_helpers::TestWebFrameWidget*>(
      local_child->FrameWidgetImpl());
  mojom::blink::FrameWidgetInputHandler& main_input_handler =
      GetWebFrameWidget();
  mojom::blink::FrameWidgetInputHandler& child_input_handler = *child_widget;

  // The autoscroll did not start in the main frame's widget.
  main_input_handler.StopMiddleClickAutoscroll();
  EXPECT_TRUE(controller.MiddleClickAutoscrollInProgress());

  child_input_handler.StopMiddleClickAutoscroll();
  EXPECT_FALSE(controller.MiddleClickAutoscrollInProgress());

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, GetWebFrameWidget().WidgetHost().AutoscrollEndCount());
  EXPECT_EQ(1u, child_widget->WidgetHost().AutoscrollEndCount());
}
}  // namespace blink
