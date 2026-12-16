// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "cc/base/features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/frame/find_in_page.mojom-blink.h"
#include "third_party/blink/public/mojom/scroll/scroll_into_view_params.mojom-blink.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_focus_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_scroll_into_view_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_scroll_to_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_boolean_scrollintoviewoptions.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/frame/find_in_page.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/root_frame_viewport.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/page/scrolling/top_document_root_scroller_controller.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/scroll/scroll_alignment.h"
#include "third_party/blink/renderer/core/scroll/scroll_into_view_util.h"
#include "third_party/blink/renderer/core/testing/sim/sim_compositor.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

namespace {

class ScrollIntoViewTest : public SimTest {
 public:
  ScrollIntoViewTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {
            ::features::kProgrammaticScrollAnimationOverride,
            {
                {"cubic_bezier_x1", "0.4"},          //
                {"cubic_bezier_y1", "0.0"},          //
                {"cubic_bezier_x2", "0.0"},          //
                {"cubic_bezier_y2", "1.0"},          //
                {"max_animation_duration", "1.5s"},  //
            }  //
        }  //
    };
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        std::move(enabled_features),
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ScrollIntoViewTest, InstantScroll) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<div id='space' style='height: 1000px'></div>"
      "<div id='content' style='height: 1000px'></div>");

  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);
  Element* content = GetElementById("content");
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  content->scrollIntoViewForTesting(
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options));

  ASSERT_EQ(Window().scrollY(), content->OffsetTop());
}

TEST_F(ScrollIntoViewTest, ScrollPaddingOnDocumentElWhenBodyDefinesViewport) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(300, 300));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
      <style>
      html {
        scroll-padding: 10px;
      }
      body {
        margin: 0px;
        height: 300px;
        overflow: scroll;
      }
      </style>
      <div id='space' style='height: 1000px'></div>
      <div id='target' style='height: 200px;'></div>
      <div id='space' style='height: 1000px'></div>
    )HTML");

  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);
  Element* target = GetElementById("target");
  target->scrollIntoViewForTesting();

  // Sanity check that document element is the viewport defining element
  ASSERT_EQ(GetDocument().body(), GetDocument().ViewportDefiningElement());
  ASSERT_EQ(Window().scrollY(), target->OffsetTop() - 10);
}

TEST_F(ScrollIntoViewTest,
       ScrollPaddingOnDocumentElWhenDocumentElDefinesViewport) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(300, 300));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
      <style>
      :root {
        height: 300px;
        overflow: scroll;
        scroll-padding: 10px;
      }
      </style>
      <div id='space' style='height: 1000px'></div>
      <div id='target' style='height: 200px;'></div>
      <div id='space' style='height: 1000px'></div>
    )HTML");

  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);
  Element* target = GetElementById("target");
  target->scrollIntoViewForTesting();

  // Sanity check that document element is the viewport defining element
  ASSERT_EQ(GetDocument().documentElement(),
            GetDocument().ViewportDefiningElement());
  ASSERT_EQ(Window().scrollY(), target->OffsetTop() - 10);
}

TEST_F(ScrollIntoViewTest, ScrollPaddingOnBodyWhenDocumentElDefinesViewport) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(300, 300));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
      <style>
      :root {
        height: 300px;
        overflow: scroll;
        scroll-padding: 2px;
      }
      body {
        margin: 0px;
        height: 400px;
        overflow: scroll;
        scroll-padding: 10px;
      }
      </style>
      <div id='space' style='height: 1000px'></div>
      <div id='target' style='height: 200px;'></div>
      <div id='space' style='height: 1000px'></div>
    )HTML");

  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);
  Element* target = GetElementById("target");
  target->scrollIntoViewForTesting();

  // Sanity check that document element is the viewport defining element
  ASSERT_EQ(GetDocument().documentElement(),
            GetDocument().ViewportDefiningElement());

  // When body and document elements are both scrollable then both the body and
  // element should scroll and align with its padding.
  Element* body = GetDocument().body();
  ASSERT_EQ(body->scrollTop(), target->OffsetTop() - 10);
  ASSERT_EQ(Window().scrollY(), 10 - 2);
}

// When the sum of scroll-padding in a scroll container along a specific axis
// exceeds the length of that axis, it results in an empty scrollport. In this
// case, invoking scrollIntoView on a child element within the scrollport
// should not trigger scrolling.
// See https://crbug.com/40055750
TEST_F(ScrollIntoViewTest, EmptyScrollportSinceScrollPadding) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(300, 300));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
      <style>
        #container {
          width: 200px;
          display: flex;
          flex-direction: row;
          overflow-x: scroll;
          scroll-padding: 50px 0;
          height: 50px;
        }

        .item {
          width: 50px;
          height: 50px;
          flex-shrink: 0;
        }
      </style>
     <div id="container">
        <div class="item"></div>
        <div id="target" class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
      </div>
    )HTML");

  Compositor().BeginFrame();

  Element* target = GetElementById("target");
  target->scrollIntoViewForTesting();
  Element* scroller = GetElementById("container");

  ASSERT_EQ(scroller->scrollLeft(), 0);
}

TEST_F(ScrollIntoViewTest, SmoothScroll) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<div id='space' style='height: 1000px'></div>"
      "<div id='content' style='height: 1000px'></div>");

  Element* content = GetElementById("content");
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  options->setBehavior(V8ScrollBehavior::Enum::kSmooth);
  auto* arg =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);

  content->scrollIntoViewForTesting(arg);
  // Scrolling the container
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.2);
  ASSERT_NEAR(Window().scrollY(), 736, 1);

  // Finish scrolling the container
  Compositor().BeginFrame(1);
  ASSERT_EQ(Window().scrollY(), content->OffsetTop());
}

TEST_F(ScrollIntoViewTest, NestedContainer) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <div id='space' style='height: 1000px'></div>
    <div id='container' style='height: 600px; overflow: scroll'>
      <div id='space1' style='height: 1000px'></div>
      <div id='content' style='height: 1000px'></div>
    </div>
  )HTML");

  Element* container = GetElementById("container");
  Element* content = GetElementById("content");
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  options->setBehavior(V8ScrollBehavior::Enum::kSmooth);
  auto* arg =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);
  ASSERT_EQ(container->scrollTop(), 0);

  content->scrollIntoViewForTesting(arg);
  // Scrolling the outer container
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.1);
  ASSERT_NEAR(Window().scrollY(), 171, 1);
  ASSERT_NEAR(container->scrollTop(), 171, 1);

  // Finish scrolling the outer container
  Compositor().BeginFrame(1);
  ASSERT_EQ(Window().scrollY(), container->OffsetTop());
  ASSERT_EQ(container->scrollTop(),
            content->OffsetTop() - container->OffsetTop());
}

TEST_F(ScrollIntoViewTest, NewScrollIntoViewAbortsCurrentAnimation) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <div id='container2' style='height: 1000px; overflow: scroll'>
      <div id='space2' style='height: 1200px'></div>
      <div id='content2' style='height: 1000px'></div>
    </div>
    <div id='container1' style='height: 600px; overflow: scroll'>
      <div id='space1' style='height: 1000px'></div>
      <div id='content1' style='height: 1000px'></div>
    </div>
  )HTML");

  Element* container1 = GetElementById("container1");
  Element* container2 = GetElementById("container2");
  Element* content1 = GetElementById("content1");
  Element* content2 = GetElementById("content2");
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  options->setBehavior(V8ScrollBehavior::Enum::kSmooth);
  auto* arg =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);

  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);
  ASSERT_EQ(container1->scrollTop(), 0);
  ASSERT_EQ(container2->scrollTop(), 0);

  content1->scrollIntoViewForTesting(arg);
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.1);
  ASSERT_NEAR(Window().scrollY(), 171, 1);
  ASSERT_NEAR(container1->scrollTop(), 171, 1);

  content2->scrollIntoViewForTesting(arg);
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.1);
  ASSERT_NEAR(Window().scrollY(), 35, 1);
  ASSERT_GT(container1->scrollTop(), 171);

  Compositor().BeginFrame(1);
  ASSERT_EQ(Window().scrollY(), container2->OffsetTop());
  ASSERT_EQ(container2->scrollTop(),
            content2->OffsetTop() - container2->OffsetTop());
}

// Ensure an in-progress smooth sequenced scroll isn't interrupted by a
// scrollIntoView call that doesn't actually cause scrolling.
TEST_F(ScrollIntoViewTest, NoOpScrollIntoViewContinuesCurrentAnimation) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <style>
      body { margin: 0; }
    </style>
    <div id='space' style='height: 500px'></div>
    <div id='visibleElement' style='height: 100px'></div>
    <div id='container' style='height: 300px; overflow: scroll'>
      <div id='space' style='height: 1000px'></div>
      <div id='content' style='height: 1000px'></div>
    </div>
  )HTML");

  Element* container = GetElementById("container");
  Element* content = GetElementById("content");
  Element* visibleElement = GetElementById("visibleElement");

  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);
  ASSERT_EQ(container->scrollTop(), 0);

  {
    ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
    options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
    options->setBehavior(V8ScrollBehavior::Enum::kSmooth);
    auto* arg =
        MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
    content->scrollIntoViewForTesting(arg);
  }

  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.2);
  ASSERT_NEAR(Window().scrollY(), 288, 1);
  ASSERT_NEAR(container->scrollTop(), 732, 1);

  // Since visibleElement is already on screen, this call should be a no-op.
  {
    ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
    // "nearest" is a no-op if the element is fully on-screen.
    options->setBlock(V8ScrollLogicalPosition::Enum::kNearest);
    options->setBehavior(V8ScrollBehavior::Enum::kSmooth);
    auto* arg =
        MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
    visibleElement->scrollIntoViewForTesting(arg);
  }

  // The window animation should continue running but the container shouldn't
  // yet have started unless MultiSmoothScrollIntoView support is enabled.
  Compositor().BeginFrame();
  ASSERT_NEAR(Window().scrollY(), 292, 1);
  ASSERT_GT(container->scrollTop(), 732);

  // Finish the animation to make sure the animation to content finishes
  // without interruption.
  while (Compositor().NeedsBeginFrame()) {
    Compositor().BeginFrame();
  }
  EXPECT_EQ(Window().scrollY(), container->OffsetHeight());
  EXPECT_EQ(container->scrollTop(), 1000);
}

TEST_F(ScrollIntoViewTest, ScrollWindowAbortsCurrentAnimation) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <div id='space' style='height: 1000px'></div>
    <div id='container' style='height: 600px; overflow: scroll'>
      <div id='space1' style='height: 1000px'></div>
      <div id='content' style='height: 1000px'></div>
    </div>
  )HTML");

  Element* container = GetElementById("container");
  Element* content = GetElementById("content");
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  options->setBehavior(V8ScrollBehavior::Enum::kSmooth);
  auto* arg =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);
  ASSERT_EQ(container->scrollTop(), 0);

  content->scrollIntoViewForTesting(arg);
  // Scrolling the outer container
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.15);
  ASSERT_NEAR(Window().scrollY(), 531, 1);
  ASSERT_NEAR(container->scrollTop(), 531, 1);

  ScrollToOptions* window_option = ScrollToOptions::Create();
  window_option->setLeft(0);
  window_option->setTop(0);
  window_option->setBehavior(V8ScrollBehavior::Enum::kSmooth);
  Window().scrollTo(nullptr, window_option);
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.2);
  ASSERT_NEAR(Window().scrollY(), 65, 1);

  Compositor().BeginFrame(1);
  ASSERT_EQ(Window().scrollY(), 0);
  ASSERT_EQ(container->scrollTop(),
            content->OffsetTop() - container->OffsetTop());
}

TEST_F(ScrollIntoViewTest, BlockAndInlineSettings) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <div id='container' style='height: 2500px; width: 2500px;'>
    <div id='content' style='height: 500px; width: 500px;
    margin-left: 1000px; margin-right: 1000px; margin-top: 1000px;
    margin-bottom: 1000px'></div></div>
  )HTML");

  int content_height = 500;
  int content_width = 500;
  int window_height = 600;
  int window_width = 800;

  Element* content = GetElementById("content");
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  ASSERT_EQ(Window().scrollY(), 0);

  options->setBlock(V8ScrollLogicalPosition::Enum::kNearest);
  options->setInlinePosition(V8ScrollLogicalPosition::Enum::kNearest);
  auto* arg1 =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  content->scrollIntoViewForTesting(arg1);
  ASSERT_EQ(Window().scrollX(),
            content->OffsetLeft() + content_width - window_width);
  ASSERT_EQ(Window().scrollY(),
            content->OffsetTop() + content_height - window_height);

  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  options->setInlinePosition(V8ScrollLogicalPosition::Enum::kStart);
  auto* arg2 =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  content->scrollIntoViewForTesting(arg2);
  ASSERT_EQ(Window().scrollX(), content->OffsetLeft());
  ASSERT_EQ(Window().scrollY(), content->OffsetTop());

  options->setBlock(V8ScrollLogicalPosition::Enum::kCenter);
  options->setInlinePosition(V8ScrollLogicalPosition::Enum::kCenter);
  auto* arg3 =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  content->scrollIntoViewForTesting(arg3);
  ASSERT_EQ(Window().scrollX(),
            content->OffsetLeft() + (content_width - window_width) / 2);
  ASSERT_EQ(Window().scrollY(),
            content->OffsetTop() + (content_height - window_height) / 2);

  options->setBlock(V8ScrollLogicalPosition::Enum::kEnd);
  options->setInlinePosition(V8ScrollLogicalPosition::Enum::kEnd);
  auto* arg4 =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  content->scrollIntoViewForTesting(arg4);
  ASSERT_EQ(Window().scrollX(),
            content->OffsetLeft() + content_width - window_width);
  ASSERT_EQ(Window().scrollY(),
            content->OffsetTop() + content_height - window_height);
}

TEST_F(ScrollIntoViewTest, SmoothAndInstantInChain) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <div id='space' style='height: 1000px'></div>
    <div id='container' style='height: 600px; overflow: scroll;
      scroll-behavior: smooth'>
      <div id='space1' style='height: 1000px'></div>
      <div id='inner_container' style='height: 1000px; overflow: scroll;'>
        <div id='space2' style='height: 1000px'></div>
        <div id='content' style='height: 1000px;'></div>
      </div>
    </div>
  )HTML");

  Element* container = GetElementById("container");
  Element* inner_container = GetElementById("inner_container");
  Element* content = GetElementById("content");
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  auto* arg =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);
  ASSERT_EQ(container->scrollTop(), 0);

  content->scrollIntoViewForTesting(arg);
  // Instant scroll of the window should have finished.
  ASSERT_EQ(Window().scrollY(), container->OffsetTop());
  // Instant scroll of the inner container should not have started.
  ASSERT_EQ(container->scrollTop(), 0);
  // Smooth scroll should not have started.
  ASSERT_EQ(container->scrollTop(), 0);

  // Scrolling the container
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.2);
  ASSERT_NEAR(container->scrollTop(), 732, 1);

  // Finish scrolling the container
  Compositor().BeginFrame(1);
  ASSERT_EQ(container->scrollTop(),
            inner_container->OffsetTop() - container->OffsetTop());
  // Instant scroll of the inner container should have finished.
  ASSERT_EQ(inner_container->scrollTop(),
            content->OffsetTop() - inner_container->OffsetTop());
}

TEST_F(ScrollIntoViewTest, SmoothScrollAnchor) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html#link", "text/html");
  LoadURL("https://example.com/test.html#link");
  request.Complete(R"HTML(
    <div id='container' style='height: 600px; overflow: scroll;
      scroll-behavior: smooth'>
      <div id='space' style='height: 1000px'></div>
      <div style='height: 1000px'><a name='link'
    id='content'>hello</a></div>
    </div>
  )HTML");

  Element* content = GetElementById("content");
  Element* container = GetElementById("container");
  ASSERT_EQ(container->scrollTop(), 0);

  // Scrolling the container
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.2);
  ASSERT_NEAR(container->scrollTop(), 732, 1);

  // Finish scrolling the container
  Compositor().BeginFrame(1);
  ASSERT_EQ(container->scrollTop(),
            content->OffsetTop() - container->OffsetTop());
}

TEST_F(ScrollIntoViewTest, FindDoesNotScrollOverflowHidden) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <div id='container' style='height: 400px; overflow: hidden;'>
      <div id='space' style='height: 500px'></div>
      <div style='height: 500px'>hello</div>
    </div>
  )HTML");
  Element* container = GetElementById("container");
  Compositor().BeginFrame();
  ASSERT_EQ(container->scrollTop(), 0);
  const int kFindIdentifier = 12345;
  auto options = mojom::blink::FindOptions::New();
  options->run_synchronously_for_testing = true;
  MainFrame().GetFindInPage()->FindInternal(kFindIdentifier, WebString("hello"),
                                            *options, false);
  ASSERT_EQ(container->scrollTop(), 0);
}

TEST_F(ScrollIntoViewTest, ApplyRootElementScrollBehaviorToViewport) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<html style='scroll-behavior: smooth'>"
      "<div id='space' style='height: 1000px'></div>"
      "<div id='content' style='height: 1000px'></div></html>");

  Element* content = GetElementById("content");
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  auto* arg =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);

  content->scrollIntoViewForTesting(arg);
  // Scrolling the container
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.2);
  ASSERT_NEAR(Window().scrollY(), 736, 1);

  // Finish scrolling the container
  Compositor().BeginFrame(1);
  ASSERT_EQ(Window().scrollY(), content->OffsetTop());
}

// This test ensures the for_focused_editable option works correctly to
// prevent scrolling a non-default root scroller from the page revealing
// ScrollIntoView (the layout viewport scroll will be animated, potentially
// with zoom, from WebViewImpl::FinishScrollFocusedEditableIntoView.
TEST_F(ScrollIntoViewTest, StopAtLayoutViewportForFocusedEditable) {
  ScopedImplicitRootScrollerForTest implicit_root_scroller(true);

  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body,html {
        margin: 0;
        width: 100%;
        height: 100%;
      }
      #root {
        width: 100%;
        height: 100%;
        overflow: auto;
      }
      #inner {
        width: 100%;
        height: 100%;
        overflow: auto;
        margin-top: 1000px;
      }
      #target {
        margin-top: 1000px;
        margin-bottom: 1000px;
        width: 100px;
        height: 100px;
      }
    </style>
    <div id='root'>
      <div id='inner'>
        <input id='target'>
      <div>
    </div>
  )HTML");

  Compositor().BeginFrame();

  Element* root = GetElementById("root");
  Element* inner = GetElementById("inner");

  // Make sure the root scroller is set since that's what we're trying to test
  // here.
  {
    TopDocumentRootScrollerController& rs_controller =
        GetDocument().GetPage()->GlobalRootScrollerController();
    ASSERT_EQ(root, rs_controller.GlobalRootScroller());
  }

  Element* editable = GetElementById("target");

  // Ensure the input is focused, as it normally would be when ScrollIntoView
  // is invoked with this param.
  {
    FocusOptions* focus_options = FocusOptions::Create();
    focus_options->setPreventScroll(true);
    editable->Focus(focus_options);
  }

  // Use ScrollRectToVisible on the #target element, specifying
  // for_focused_editable.
  LayoutObject* target = editable->GetLayoutObject();
  auto params = scroll_into_view_util::CreateScrollIntoViewParams(
      ScrollAlignment::LeftAlways(), ScrollAlignment::TopAlways(),
      mojom::blink::ScrollType::kProgrammatic, false,
      mojom::blink::ScrollBehavior::kInstant);

  params->for_focused_editable = mojom::blink::FocusedEditableParams::New();
  params->for_focused_editable->relative_location = gfx::Vector2dF();
  params->for_focused_editable->size =
      gfx::SizeF(target->AbsoluteBoundingBoxRect().size());
  params->for_focused_editable->can_zoom = false;

  scroll_into_view_util::ScrollRectToVisible(
      *target, PhysicalRect(target->AbsoluteBoundingBoxRect()),
      std::move(params));

  ScrollableArea* root_scroller =
      To<LayoutBox>(root->GetLayoutObject())->GetScrollableArea();
  ScrollableArea* inner_scroller =
      To<LayoutBox>(inner->GetLayoutObject())->GetScrollableArea();

  // Only the inner scroller should have scrolled. The root_scroller shouldn't
  // scroll because it is the layout viewport.
  ASSERT_EQ(root_scroller,
            &GetDocument().View()->GetRootFrameViewport()->LayoutViewport());
  EXPECT_EQ(ScrollOffset(), root_scroller->GetScrollOffset());
  EXPECT_EQ(ScrollOffset(0, 1000), inner_scroller->GetScrollOffset());
}

// This test passes if it doesn't crash/hit an ASAN check.
TEST_F(ScrollIntoViewTest, RemoveSequencedScrollableArea) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
    .scroller {
      scroll-behavior: smooth;
      overflow: scroll;
      position: absolute;
      z-index: 0;
      border: 10px solid #cce;
    }
    #outer {
      width: 350px;
      height: 200px;
      left: 50px;
      top: 50px;
    }
    #inner {
      width: 200px;
      height: 100px;
      left: 50px;
      top: 200px;
    }
    #target {
      margin: 200px 0 20px 200px;
      width: 50px;
      height: 30px;
      background-color: #c88;
    }
    </style>
    <body>
    <div class='scroller' id='outer'>
      <div class='scroller' id='inner'>
        <div id='target'></div>
      </div>
    </div>
  )HTML");

  Compositor().BeginFrame();

  Element* target = GetElementById("target");
  target->scrollIntoViewForTesting();

  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.

  Element* inner = GetElementById("inner");
  Element* outer = GetElementById("outer");
  outer->removeChild(inner);

  // Make sure that we don't try to animate the removed scroller.
  Compositor().BeginFrame(1);
}

TEST_F(ScrollIntoViewTest, SmoothUserScrollNotAbortedByProgrammaticScrolls) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<div id='space' style='height: 1000px'></div>"
      "<div id='content' style='height: 1000px'></div>");

  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);

  // A smooth UserScroll.
  Element* content = GetElementById("content");
  scroll_into_view_util::ScrollRectToVisible(
      *content->GetLayoutObject(), content->BoundingBoxForScrollIntoView(),
      scroll_into_view_util::CreateScrollIntoViewParams(
          ScrollAlignment::ToEdgeIfNeeded(), ScrollAlignment::TopAlways(),
          mojom::blink::ScrollType::kUser, false,
          mojom::blink::ScrollBehavior::kSmooth, true));

  // Animating the container
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.2);
  ASSERT_NEAR(Window().scrollY(), 736, 1);

  // ProgrammaticScroll that could interrupt the current smooth scroll.
  Window().scrollToForTesting(0, 0);

  // Finish scrolling the container
  Compositor().BeginFrame(1);
  // The programmatic scroll of Window shouldn't abort the user scroll.
  ASSERT_EQ(Window().scrollY(), content->OffsetTop());
}

TEST_F(ScrollIntoViewTest, LongDistanceSmoothScrollFinishedInThreeSeconds) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      "<div id='space' style='height: 100000px'></div>"
      "<div id='target' style='height: 1000px'></div>");

  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);

  Element* target = GetElementById("target");
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  options->setBehavior(V8ScrollBehavior::Enum::kSmooth);
  auto* arg =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  target->scrollIntoViewForTesting(arg);

  // Scrolling the window
  Compositor().BeginFrame();  // update run_state_.
  Compositor().BeginFrame();  // Set start_time = now.
  Compositor().BeginFrame(0.2);
  ASSERT_NEAR(Window().scrollY(), 6064, 1);

  // Finish scrolling the container
  Compositor().BeginFrame(1.5);
  ASSERT_EQ(Window().scrollY(), target->OffsetTop());
}

TEST_F(ScrollIntoViewTest, OriginCrossingUseCounter) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main("https://example.com/test.html", "text/html");
  SimRequest local_child("https://example.com/child.html", "text/html");
  SimRequest xorigin_child("https://xorigin.com/child.html", "text/html");
  LoadURL("https://example.com/test.html");

  main.Complete(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body {
            width: 2000px;
            height: 2000px;
          }

          iframe {
            position: absolute;
            left: 1000px;
            top: 1200px;
            width: 200px;
            height: 200px;
          }
        </style>
        <iframe id="localChildFrame" src="child.html"></iframe>
        <iframe id="xoriginChildFrame" src="https://xorigin.com/child.html"></iframe>
      )HTML");

  String child_html =
      R"HTML(
        <!DOCTYPE html>
        <style>
          body {
            width: 1000px;
            height: 1000px;
          }

          div {
            position: absolute;
            left: 300px;
            top: 400px;
            background-color: red;
          }
        </style>
        <div id="target">Target</div>
      )HTML";

  local_child.Complete(child_html);
  xorigin_child.Complete(child_html);

  Element* local_child_frame = GetElementById("localChildFrame");
  Element* xorigin_child_frame = GetElementById("xoriginChildFrame");
  Document* local_child_document =
      To<HTMLIFrameElement>(local_child_frame)->contentDocument();
  Document* xorigin_child_document =
      To<HTMLIFrameElement>(xorigin_child_frame)->contentDocument();

  // Same origin frames shouldn't count the scroll into view.
  {
    ASSERT_EQ(GetDocument().View()->GetScrollableArea()->GetScrollOffset(),
              ScrollOffset(0, 0));

    Element* target =
        local_child_document->getElementById(AtomicString("target"));
    target->scrollIntoViewForTesting();

    ASSERT_NE(GetDocument().View()->GetScrollableArea()->GetScrollOffset(),
              ScrollOffset(0, 0));
    EXPECT_FALSE(
        GetDocument().IsUseCounted(WebFeature::kCrossOriginScrollIntoView));
  }

  GetDocument().View()->GetScrollableArea()->SetScrollOffset(
      ScrollOffset(0, 0), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  // Cross origin frames should record the scroll into view use count.
  {
    ASSERT_EQ(GetDocument().View()->GetScrollableArea()->GetScrollOffset(),
              ScrollOffset(0, 0));

    Element* target =
        xorigin_child_document->getElementById(AtomicString("target"));
    target->scrollIntoViewForTesting();

    ASSERT_NE(GetDocument().View()->GetScrollableArea()->GetScrollOffset(),
              ScrollOffset(0, 0));
    EXPECT_TRUE(
        GetDocument().IsUseCounted(WebFeature::kCrossOriginScrollIntoView));
  }
}

TEST_F(ScrollIntoViewTest, FromDisplayNoneIframe) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main("https://example.com/test.html", "text/html");
  SimRequest child("https://example.com/child.html", "text/html");
  LoadURL("https://example.com/test.html");
  main.Complete(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body {
            width: 2000px;
            height: 2000px;
          }

          iframe {
            position: absolute;
            left: 1000px;
            top: 1200px;
            width: 200px;
            height: 200px;
          }
        </style>
        <iframe id="childFrame" src="child.html"></iframe>
      )HTML");
  child.Complete(
      R"HTML(
        <!DOCTYPE html>
        <style>
          body {
            width: 1000px;
            height: 1000px;
          }

          div {
            position: absolute;
            left: 300px;
            top: 400px;
            background-color: red;
          }
        </style>
        <div id="target">Target</div>
      )HTML");

  Compositor().BeginFrame();
  ASSERT_EQ(Window().scrollY(), 0);

  Element* child_frame = GetElementById("childFrame");
  ASSERT_TRUE(child_frame);
  Document* child_document =
      To<HTMLIFrameElement>(child_frame)->contentDocument();

  Element* target = child_document->getElementById(AtomicString("target"));
  PhysicalRect rect(target->GetLayoutObject()->AbsoluteBoundingBoxRect());

  child_frame->setAttribute(html_names::kStyleAttr,
                            AtomicString("display:none"));
  Compositor().BeginFrame();

  // Calling scroll into view on an element without a LayoutObject shouldn't
  // cause scrolling or a crash
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setBlock(V8ScrollLogicalPosition::Enum::kStart);
  options->setBehavior(V8ScrollBehavior::Enum::kSmooth);
  auto* arg =
      MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
  target->scrollIntoViewForTesting(arg);

  EXPECT_EQ(Window().scrollY(), 0);
  EXPECT_EQ(Window().scrollX(), 0);

  // The display:none iframe can still have a LayoutView which other Blink code
  // may call into so ensure we don't crash or do something strange since its
  // owner element will not have a LayoutObject.
  ASSERT_TRUE(child_document->GetLayoutView());
  auto params = scroll_into_view_util::CreateScrollIntoViewParams(
      ScrollAlignment::LeftAlways(), ScrollAlignment::TopAlways(),
      mojom::blink::ScrollType::kProgrammatic, false,
      mojom::blink::ScrollBehavior::kInstant);
  scroll_into_view_util::ScrollRectToVisible(*child_document->GetLayoutView(),
                                             rect, std::move(params));

  EXPECT_EQ(Window().scrollY(), 0);
  EXPECT_EQ(Window().scrollX(), 0);
}

TEST_F(ScrollIntoViewTest, EmptyEditableElementRect) {
  v8::HandleScope HandleScope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest request("https://example.com/test.html", "text/html");
  SimRequest child_request("https://example.com/child.html", "text/html");
  LoadURL("https://example.com/test.html");

  request.Complete(R"HTML(
    <!DOCTYPE html>
    <iframe id="childFrame" src="child.html"></iframe>
  )HTML");
  child_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      input {
        position: absolute;
        left: 0;
        top: 1000px;
        width: 0;
        height: 0;
        border: 0;
        padding: 0;
      }
    </style>
    <input autofocus id="target"></input>
  )HTML");
  Compositor().BeginFrame();

  WebFrameWidget* widget = WebView().MainFrameImpl()->FrameWidgetImpl();
  widget->ScrollFocusedEditableElementIntoView();

  // We shouldn't scroll (or crash) since the rect is empty.
  EXPECT_EQ(GetDocument().View()->GetScrollableArea()->GetScrollOffset(),
            ScrollOffset(0, 0));
}

TEST_F(ScrollIntoViewTest, ChildFrameRectClampedAndScrollMarginNotPropagated) {
  v8::HandleScope handle_scope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main_request("https://example.com/test.html", "text/html");
  SimRequest child_request("https://sub.example.com/child.html", "text/html");
  SimRequest scrollable_child_request(
      "https://sub.example.com/scrollable_child.html", "text/html");
  SimRequest same_origin_request("https://example.com/same_origin.html",
                                 "text/html");
  LoadURL("https://example.com/test.html");

  main_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; }
      #scroller {
        position: relative;
        width: 300px;
        height: 200px;
        overflow-y: scroll;
      }
      #spacer {
        height: 2200px;
      }
      iframe {
        position: absolute;
        left: 0;
        top: 600px;
        width: 40px;
        height: 40px;
        border: 0;
      }
    </style>
    <div id="scroller">
      <div id="spacer"></div>
      <iframe id="childFrame" src="https://sub.example.com/child.html"></iframe>
      <iframe id="scrollableChildFrame"
              src="https://sub.example.com/scrollable_child.html"></iframe>
      <iframe id="sameOriginFrame"
              src="https://example.com/same_origin.html"></iframe>
    </div>
  )HTML");

  child_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      html, body {
        margin: 0;
        width: 40px;
        height: 40px;
        overflow: hidden;
      }
      #clip {
        position: relative;
        width: 40px;
        height: 40px;
        overflow: clip;
      }
      .probe {
        position: absolute;
        left: 0;
        width: 1px;
        height: 1px;
      }
    </style>
    <div id="clip">
      <div id="below" class="probe" style="top: 50000px"></div>
    </div>
    <div id="above" class="probe" style="top: -50000px"></div>
    <div id="marginBottom" class="probe"
         style="top: 0; scroll-margin-bottom: 50000px"></div>
    <div id="marginTop" class="probe"
         style="top: 0; scroll-margin-top: 50000px"></div>
    <div id="inside" class="probe" style="top: 25px"></div>
  )HTML");

  scrollable_child_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      html, body { margin: 0; }
      #tall { position: relative; height: 300px; }
      .probe { position: absolute; left: 0; width: 1px; height: 1px; }
    </style>
    <div id="tall">
      <div id="scrolledInside" class="probe" style="top: 280px"></div>
      <div id="scrolledAbove" class="probe" style="top: -50000px"></div>
    </div>
  )HTML");

  same_origin_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      html, body {
        margin: 0;
        width: 40px;
        height: 40px;
        overflow: hidden;
      }
      .probe { position: absolute; left: 0; width: 1px; height: 1px; }
    </style>
    <div id="sameOriginAbove" class="probe" style="top: -50000px"></div>
    <div id="sameOriginMarginBottom" class="probe"
         style="top: 0; scroll-margin-bottom: 50000px"></div>
  )HTML");

  Compositor().BeginFrame();

  Element* scroller = GetElementById("scroller");
  ASSERT_TRUE(scroller);
  scroller->setScrollTop(500);
  ASSERT_EQ(scroller->scrollTop(), 500);

  Element* child_frame = GetElementById("childFrame");
  ASSERT_TRUE(child_frame);
  Document* child_document =
      To<HTMLIFrameElement>(child_frame)->contentDocument();
  ASSERT_TRUE(child_document);

  auto scroll_with_block = [](Element* element,
                              V8ScrollLogicalPosition::Enum block) {
    ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
    options->setBlock(block);
    options->setBehavior(V8ScrollBehavior::Enum::kInstant);
    auto* arg =
        MakeGarbageCollected<V8UnionBooleanOrScrollIntoViewOptions>(options);
    element->scrollIntoViewForTesting(arg);
  };

  // Out-of-bounds target below the child frame is clamped to the child frame's
  // viewport rather than scrolling the parent to its max offset (2000).
  Element* below = child_document->getElementById(AtomicString("below"));
  ASSERT_TRUE(below);
  scroll_with_block(below, V8ScrollLogicalPosition::Enum::kStart);
  EXPECT_EQ(scroller->scrollTop(), 600);

  // Out-of-bounds target above the child frame is clamped rather than
  // scrolling the parent to 0.
  scroller->setScrollTop(500);
  Element* above = child_document->getElementById(AtomicString("above"));
  ASSERT_TRUE(above);
  scroll_with_block(above, V8ScrollLogicalPosition::Enum::kStart);
  EXPECT_EQ(scroller->scrollTop(), 600);

  // Child scroll-margin does not propagate into the parent scroller.
  scroller->setScrollTop(500);
  Element* margin_bottom =
      child_document->getElementById(AtomicString("marginBottom"));
  ASSERT_TRUE(margin_bottom);
  scroll_with_block(margin_bottom, V8ScrollLogicalPosition::Enum::kEnd);
  EXPECT_EQ(scroller->scrollTop(), 401);

  scroller->setScrollTop(500);
  Element* margin_top =
      child_document->getElementById(AtomicString("marginTop"));
  ASSERT_TRUE(margin_top);
  scroll_with_block(margin_top, V8ScrollLogicalPosition::Enum::kStart);
  EXPECT_EQ(scroller->scrollTop(), 600);

  // In-bounds target inside the child frame is not clamped and respects the
  // iframe owner element's own scroll-margin in the parent document.
  scroller->setScrollTop(500);
  Element* inside = child_document->getElementById(AtomicString("inside"));
  ASSERT_TRUE(inside);
  scroll_with_block(inside, V8ScrollLogicalPosition::Enum::kStart);
  EXPECT_EQ(scroller->scrollTop(), 625);

  child_frame->setAttribute(html_names::kStyleAttr,
                            AtomicString("scroll-margin-top: 15px"));
  Compositor().BeginFrame();
  scroller->setScrollTop(500);
  scroll_with_block(inside, V8ScrollLogicalPosition::Enum::kStart);
  EXPECT_EQ(scroller->scrollTop(), 610);

  // Scrolled cross-origin child LayoutView: maxScrollTop is 260 (300 - 40), so
  // an element at document y=280 lands at post-scroll viewport y=20. ViewRect()
  // matches post-scroll viewport coordinates, so it is not clamped (parent
  // scrollTop=620), while an out-of-bounds target still clamps to 600.
  Element* scrollable_child_frame = GetElementById("scrollableChildFrame");
  ASSERT_TRUE(scrollable_child_frame);
  Document* scrollable_child_doc =
      To<HTMLIFrameElement>(scrollable_child_frame)->contentDocument();
  ASSERT_TRUE(scrollable_child_doc);

  scroller->setScrollTop(500);
  Element* scrolled_inside =
      scrollable_child_doc->getElementById(AtomicString("scrolledInside"));
  ASSERT_TRUE(scrolled_inside);
  scroll_with_block(scrolled_inside, V8ScrollLogicalPosition::Enum::kStart);
  EXPECT_EQ(scrollable_child_doc->scrollingElement()->scrollTop(), 260);
  EXPECT_EQ(scroller->scrollTop(), 620);

  scroller->setScrollTop(500);
  Element* scrolled_above =
      scrollable_child_doc->getElementById(AtomicString("scrolledAbove"));
  ASSERT_TRUE(scrolled_above);
  scroll_with_block(scrolled_above, V8ScrollLogicalPosition::Enum::kStart);
  EXPECT_EQ(scroller->scrollTop(), 600);

  // Same-origin child frames are clamped the same way.
  Element* same_origin_frame = GetElementById("sameOriginFrame");
  ASSERT_TRUE(same_origin_frame);
  Document* same_origin_doc =
      To<HTMLIFrameElement>(same_origin_frame)->contentDocument();
  ASSERT_TRUE(same_origin_doc);

  scroller->setScrollTop(500);
  Element* same_origin_above =
      same_origin_doc->getElementById(AtomicString("sameOriginAbove"));
  ASSERT_TRUE(same_origin_above);
  scroll_with_block(same_origin_above, V8ScrollLogicalPosition::Enum::kStart);
  EXPECT_EQ(scroller->scrollTop(), 600);

  scroller->setScrollTop(500);
  Element* same_origin_margin_bottom =
      same_origin_doc->getElementById(AtomicString("sameOriginMarginBottom"));
  ASSERT_TRUE(same_origin_margin_bottom);
  scroll_with_block(same_origin_margin_bottom,
                    V8ScrollLogicalPosition::Enum::kEnd);
  EXPECT_EQ(scroller->scrollTop(), 401);
}

TEST_F(ScrollIntoViewTest, ChildFrameFocusedEditableClampedToViewRect) {
  v8::HandleScope handle_scope(
      WebView().GetPage()->GetAgentGroupScheduler().Isolate());
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main_request("https://example.com/test.html", "text/html");
  SimRequest child_request("https://sub.example.com/child.html", "text/html");
  SimRequest zero_child_request("https://sub.example.com/zero.html",
                                "text/html");
  SimRequest zero_scale_request("https://sub.example.com/zero_scale.html",
                                "text/html");
  LoadURL("https://example.com/test.html");

  main_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; width: 4000px; height: 4000px; }
      iframe {
        position: absolute;
        left: 1000px;
        top: 1000px;
        border: 0;
      }
      #childFrame { width: 40px; height: 40px; }
      #zeroChildFrame { width: 0; height: 0; }
      #zeroScaleChildFrame {
        width: 40px;
        height: 40px;
        transform: scale(0);
      }
    </style>
    <iframe id="childFrame" src="https://sub.example.com/child.html"></iframe>
    <iframe id="zeroChildFrame"
            src="https://sub.example.com/zero.html"></iframe>
    <iframe id="zeroScaleChildFrame"
            src="https://sub.example.com/zero_scale.html"></iframe>
  )HTML");

  child_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      html, body { margin: 0; width: 40px; height: 40px; overflow: hidden; }
      #target { position: absolute; left: 0; top: 20px; width: 10px; height: 10px; }
      #fixedTarget { position: fixed; left: 0; top: 20px; width: 10px; height: 10px; }
    </style>
    <div id="target"></div>
    <div id="fixedTarget"></div>
  )HTML");

  zero_child_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      html, body { margin: 0; overflow: hidden; }
      #target { width: 10px; height: 10px; }
    </style>
    <div id="target"></div>
  )HTML");

  zero_scale_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      html, body { margin: 0; width: 40px; height: 40px; overflow: hidden; }
      #target { width: 10px; height: 10px; }
    </style>
    <div id="target"></div>
  )HTML");

  Compositor().BeginFrame();

  auto MakeParams = [](gfx::Vector2dF relative_location, gfx::SizeF size,
                       bool make_visible_in_visual_viewport = true,
                       bool can_zoom = false) {
    auto params = scroll_into_view_util::CreateScrollIntoViewParams(
        ScrollAlignment::LeftAlways(), ScrollAlignment::TopAlways(),
        mojom::blink::ScrollType::kProgrammatic,
        make_visible_in_visual_viewport,
        mojom::blink::ScrollBehavior::kInstant);
    params->for_focused_editable = mojom::blink::FocusedEditableParams::New();
    params->for_focused_editable->relative_location = relative_location;
    params->for_focused_editable->size = size;
    params->for_focused_editable->can_zoom = can_zoom;
    return params;
  };

  auto ResetFakeAnimation = [&]() {
    WebView().EnableFakePageScaleAnimationForTesting(true);
  };

  auto ExpectNoAnimation = [&]() {
    EXPECT_EQ(WebView().FakePageScaleAnimationTargetPositionForTesting(),
              gfx::Point());
    EXPECT_EQ(WebView().FakePageScaleAnimationPageScaleForTesting(), 0.0f);
  };

  Document* child_doc =
      To<HTMLIFrameElement>(GetElementById("childFrame"))->contentDocument();
  ASSERT_TRUE(child_doc);
  LayoutObject* child_target =
      child_doc->getElementById(AtomicString("target"))->GetLayoutObject();
  ASSERT_TRUE(child_target);

  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *child_target, PhysicalRect(gfx::Rect(0, 20, 10, 10)),
      MakeParams(gfx::Vector2dF(0.0f, 50000.0f), gfx::SizeF(10.0f, 10.0f)));
  ExpectNoAnimation();

  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *child_target, PhysicalRect(gfx::Rect(0, 20, 10, 10)),
      MakeParams(gfx::Vector2dF(50000.0f, 0.0f), gfx::SizeF(10.0f, 10.0f)));
  ExpectNoAnimation();

  Document* zero_doc = To<HTMLIFrameElement>(GetElementById("zeroChildFrame"))
                           ->contentDocument();
  ASSERT_TRUE(zero_doc);
  LayoutObject* zero_target =
      zero_doc->getElementById(AtomicString("target"))->GetLayoutObject();
  ASSERT_TRUE(zero_target);
  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *zero_target, PhysicalRect(gfx::Rect(0, 0, 10, 10)),
      MakeParams(gfx::Vector2dF(0.0f, 0.0f), gfx::SizeF(10.0f, 10.0f)));
  ExpectNoAnimation();

  Document* zero_scale_doc =
      To<HTMLIFrameElement>(GetElementById("zeroScaleChildFrame"))
          ->contentDocument();
  ASSERT_TRUE(zero_scale_doc);
  LayoutObject* zero_scale_target =
      zero_scale_doc->getElementById(AtomicString("target"))->GetLayoutObject();
  ASSERT_TRUE(zero_scale_target);
  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *zero_scale_target, PhysicalRect(gfx::Rect(0, 0, 10, 10)),
      MakeParams(gfx::Vector2dF(0.0f, 0.0f), gfx::SizeF(10.0f, 10.0f)));
  ExpectNoAnimation();

  LayoutObject* fixed_target =
      child_doc->getElementById(AtomicString("fixedTarget"))->GetLayoutObject();
  ASSERT_TRUE(fixed_target);
  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *fixed_target, PhysicalRect(gfx::Rect(0, 20, 10, 10)),
      MakeParams(gfx::Vector2dF(0.0f, 50000.0f), gfx::SizeF(10.0f, 10.0f),
                 /*make_visible_in_visual_viewport=*/true));
  ExpectNoAnimation();

  // `make_visible_in_visual_viewport = false` matches
  // WebFrameWidgetImpl::ScrollFocusedEditableElementIntoView and routes
  // `#fixedTarget` through AdjustRectAndParamsForParentFrame.
  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *fixed_target, PhysicalRect(gfx::Rect(0, 20, 10, 10)),
      MakeParams(gfx::Vector2dF(0.0f, 50000.0f), gfx::SizeF(10.0f, 10.0f),
                 /*make_visible_in_visual_viewport=*/false));
  ExpectNoAnimation();

  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *fixed_target, PhysicalRect(gfx::Rect(0, 20, 10, 10)),
      MakeParams(gfx::Vector2dF(-5000.0f, -5000.0f),
                 gfx::SizeF(100000.0f, 100000.0f),
                 /*make_visible_in_visual_viewport=*/false));
  EXPECT_EQ(WebView().FakePageScaleAnimationTargetPositionForTesting(),
            gfx::Point(760, 720));

  // Caret on the right edge (x == width) or outside the frame while the
  // editable rect intersects the frame clamps the caret into the editable rect.
  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *child_target, PhysicalRect(gfx::Rect(40, 10, 1, 20)),
      MakeParams(gfx::Vector2dF(-40.0f, -10.0f), gfx::SizeF(40.0f, 40.0f)));
  EXPECT_EQ(WebView().FakePageScaleAnimationTargetPositionForTesting(),
            gfx::Point(760, 720));

  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *child_target, PhysicalRect(gfx::Rect(500, 500, 10, 10)),
      MakeParams(gfx::Vector2dF(-500.0f, -500.0f), gfx::SizeF(40.0f, 40.0f)));
  EXPECT_EQ(WebView().FakePageScaleAnimationTargetPositionForTesting(),
            gfx::Point(760, 720));

  // Editable spanning beyond the 40x40 frame clamps to (1000, 1000, 40, 40):
  // x = 1000 - 800 * 0.3 = 760, y = 1000 - (600 - 40) / 2 = 720.
  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *child_target, PhysicalRect(gfx::Rect(0, 20, 10, 10)),
      MakeParams(gfx::Vector2dF(-5000.0f, -5000.0f),
                 gfx::SizeF(100000.0f, 100000.0f)));
  EXPECT_EQ(WebView().FakePageScaleAnimationTargetPositionForTesting(),
            gfx::Point(760, 720));

  // Subpixel caret (< 1px) collapses to empty in gfx::ToEnclosedRect; with
  // auto-zoom enabled, ComputeScaleAndScrollForEditableElementRects must not
  // divide by zero.
  WebView().GetSettings()->SetAutoZoomFocusedEditableToLegibleScale(true);
  ResetFakeAnimation();
  scroll_into_view_util::ScrollRectToVisible(
      *child_target,
      PhysicalRect::EnclosingRect(gfx::RectF(0.2f, 0.2f, 0.5f, 0.5f)),
      MakeParams(gfx::Vector2dF(-0.2f, -0.2f), gfx::SizeF(40.0f, 40.0f),
                 /*make_visible_in_visual_viewport=*/true, /*can_zoom=*/true));
  EXPECT_EQ(WebView().FakePageScaleAnimationPageScaleForTesting(), 1.0f);
  EXPECT_EQ(WebView().FakePageScaleAnimationTargetPositionForTesting(),
            gfx::Point(760, 720));
}

}  // namespace

}  // namespace blink
