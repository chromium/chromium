/*
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
 * DAMAGE.
 */

#include "third_party/blink/renderer/core/paint/link_highlight_impl.h"

#include <memory>

#include "cc/animation/animation_timeline.h"
#include "cc/layers/picture_layer.h"
#include "cc/trees/layer_tree_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_coalesced_input_event.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/web/web_frame.h"
#include "third_party/blink/public/web/web_local_frame_client.h"
#include "third_party/blink/public/web/web_view_client.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/events/web_input_event_conversion.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/page/link_highlight.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/fragment_data.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/graphics/compositing/paint_artifact_compositor.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/paint_test_configurations.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock_factory.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/web_test_support.h"
#include "ui/gfx/geometry/rect.h"

namespace blink {

class LinkHighlightImplTest : public testing::Test,
                              public PaintTestConfigurations {
 protected:
  GestureEventWithHitTestResults GetTargetedEvent(
      WebGestureEvent& touch_event) {
    WebGestureEvent scaled_event = TransformWebGestureEvent(
        web_view_helper_.GetWebView()->MainFrameImpl()->GetFrameView(),
        touch_event);
    return web_view_helper_.GetWebView()
        ->GetPage()
        ->DeprecatedLocalMainFrame()
        ->GetEventHandler()
        .TargetGestureEvent(scaled_event, true);
  }

  void SetUp() override {
    // TODO(crbug.com/751425): We should use the mock functionality
    // via |web_view_helper_|.
    WebURL url = url_test_helpers::RegisterMockedURLLoadFromBase(
        WebString("http://www.test.com/"), test::CoreTestDataPath(),
        WebString("test_touch_link_highlight.html"));
    web_view_helper_.InitializeAndLoad(url.GetString().Utf8());

    int page_width = 640;
    int page_height = 480;
    WebViewImpl* web_view_impl = web_view_helper_.GetWebView();
    web_view_impl->MainFrameViewWidget()->Resize(
        gfx::Size(page_width, page_height));
    UpdateAllLifecyclePhases();
  }

  GestureEventWithHitTestResults GestureShowPress(const gfx::PointF& point) {
    WebGestureEvent touch_event(WebInputEvent::Type::kGestureShowPress,
                                WebInputEvent::kNoModifiers,
                                WebInputEvent::GetStaticTimeStampForTests(),
                                WebGestureDevice::kTouchscreen);
    touch_event.SetPositionInWidget(point);
    return GetTargetedEvent(touch_event);
  }

  // Injects a sized <img usemap> at (300, 20) whose single <area> covers the
  // top-left 20x20 corner. Returns the <area> so tests can assert against it.
  Element* SetUpImageUsemap() {
    Document* document = web_view_helper_.GetWebView()
                             ->MainFrameImpl()
                             ->GetFrame()
                             ->GetDocument();
    Element* map = document->CreateRawElement(html_names::kMapTag);
    map->setAttribute(html_names::kNameAttr, AtomicString("usemap-test"));
    Element* area = document->CreateRawElement(html_names::kAreaTag);
    area->setAttribute(html_names::kShapeAttr, AtomicString("rect"));
    area->setAttribute(html_names::kCoordsAttr, AtomicString("0,0,20,20"));
    area->setAttribute(html_names::kHrefAttr,
                       AtomicString("http://www.test.com/area"));
    map->AppendChild(area);
    Element* image = document->CreateRawElement(html_names::kImgTag);
    image->setAttribute(html_names::kWidthAttr, AtomicString("100"));
    image->setAttribute(html_names::kHeightAttr, AtomicString("100"));
    image->setAttribute(html_names::kUsemapAttr, AtomicString("#usemap-test"));
    image->setAttribute(
        html_names::kSrcAttr,
        AtomicString("data:image/gif;base64,"
                     "R0lGODlhAQABAAAAACH5BAEKAAEALAAAAAABAAEAAAICTAEAOw=="));
    image->setAttribute(
        html_names::kStyleAttr,
        AtomicString("position: absolute; left: 300px; top: 20px;"));
    document->body()->AppendChild(map);
    document->body()->AppendChild(image);
    UpdateAllLifecyclePhases();
    return area;
  }

  void TearDown() override {
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();

    // Ensure we fully clean up while scoped settings are enabled. Without this,
    // garbage collection would occur after Scoped[setting]ForTest is out of
    // scope, so the settings would not apply in some destructors.
    web_view_helper_.Reset();
    ThreadState::Current()->CollectAllGarbageForTesting();
  }

  size_t LayerCount() {
    return paint_artifact_compositor()->RootLayer()->children().size();
  }

  size_t AnimationCount() {
    cc::AnimationHost* animation_host = web_view_helper_.LocalMainFrame()
                                            ->GetFrameView()
                                            ->GetCompositorAnimationHost();
    return animation_host->ticking_animations_for_testing().size();
  }

  PaintArtifactCompositor* paint_artifact_compositor() {
    auto* local_frame_view = web_view_helper_.LocalMainFrame()->GetFrameView();
    return local_frame_view->GetPaintArtifactCompositor();
  }

  void UpdateAllLifecyclePhases() {
    web_view_helper_.GetWebView()->MainFrameWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);
  }

  LinkHighlight& GetLinkHighlight() {
    return web_view_helper_.GetWebView()->GetPage()->GetLinkHighlight();
  }

  LinkHighlightImpl* GetLinkHighlightImpl() {
    return GetLinkHighlight().impl_.get();
  }

  cc::AnimationHost* GetAnimationHost() {
    EXPECT_EQ(GetLinkHighlight().timeline_->animation_host(),
              GetLinkHighlight().animation_host_);
    return GetLinkHighlight().animation_host_;
  }

  test::TaskEnvironment task_environment_;
  frame_test_helpers::WebViewHelper web_view_helper_;
};

INSTANTIATE_PAINT_TEST_SUITE_P(LinkHighlightImplTest);

TEST_P(LinkHighlightImplTest, verifyWebViewImplIntegration) {
  WebViewImpl* web_view_impl = web_view_helper_.GetWebView();
  size_t animation_count_before_highlight = AnimationCount();

  GestureEventWithHitTestResults targeted_event =
      GestureShowPress(gfx::PointF(20, 20));
  ASSERT_TRUE(web_view_impl->BestTapNode(targeted_event));

  targeted_event = GestureShowPress(gfx::PointF(20, 40));
  EXPECT_FALSE(web_view_impl->BestTapNode(targeted_event));

  targeted_event = GestureShowPress(gfx::PointF(20, 20));
  // Shouldn't crash.
  web_view_impl->EnableTapHighlightAtPoint(targeted_event);

  const auto* highlight = GetLinkHighlightImpl();
  EXPECT_TRUE(highlight);
  EXPECT_EQ(1u, highlight->FragmentCountForTesting());
  EXPECT_TRUE(highlight->LayerForTesting(0));

  // Find a target inside a scrollable div
  targeted_event = GestureShowPress(gfx::PointF(20, 100));
  web_view_impl->EnableTapHighlightAtPoint(targeted_event);
  GetLinkHighlight().UpdateOpacityAndRequestAnimation();
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(highlight);

  // Ensure the timeline and animation was added to a host.
  EXPECT_TRUE(GetAnimationHost());
  EXPECT_EQ(animation_count_before_highlight + 1, AnimationCount());

  // Don't highlight if no "hand cursor"
  targeted_event = GestureShowPress(
      gfx::PointF(20, 220));  // An A-link with cross-hair cursor.
  web_view_impl->EnableTapHighlightAtPoint(targeted_event);
  EXPECT_FALSE(GetLinkHighlightImpl());
  // Expect animation to have been removed.
  EXPECT_EQ(animation_count_before_highlight, AnimationCount());

  targeted_event = GestureShowPress(gfx::PointF(20, 260));  // A text input box.
  web_view_impl->EnableTapHighlightAtPoint(targeted_event);
  EXPECT_FALSE(GetLinkHighlightImpl());
}

TEST_P(LinkHighlightImplTest, resetDuringNodeRemoval) {
  WebViewImpl* web_view_impl = web_view_helper_.GetWebView();

  GestureEventWithHitTestResults targeted_event =
      GestureShowPress(gfx::PointF(20, 20));
  Node* touch_node = web_view_impl->BestTapNode(targeted_event);
  ASSERT_TRUE(touch_node);

  web_view_impl->EnableTapHighlightAtPoint(targeted_event);
  const auto* highlight = GetLinkHighlightImpl();
  ASSERT_TRUE(highlight);
  EXPECT_EQ(touch_node->GetLayoutObject(), highlight->GetLayoutObject());

  touch_node->remove(IGNORE_EXCEPTION_FOR_TESTING);
  UpdateAllLifecyclePhases();

  ASSERT_EQ(highlight, GetLinkHighlightImpl());
  ASSERT_TRUE(highlight);
  EXPECT_FALSE(highlight->GetLayoutObject());
}

// A lifetime test: delete LayerTreeView while running LinkHighlights.
TEST_P(LinkHighlightImplTest, resetLayerTreeView) {
  WebViewImpl* web_view_impl = web_view_helper_.GetWebView();

  GestureEventWithHitTestResults targeted_event =
      GestureShowPress(gfx::PointF(20, 20));
  Node* touch_node = web_view_impl->BestTapNode(targeted_event);
  ASSERT_TRUE(touch_node);

  web_view_impl->EnableTapHighlightAtPoint(targeted_event);
  ASSERT_TRUE(GetLinkHighlightImpl());
}

TEST_P(LinkHighlightImplTest, HighlightLayerEffectNode) {
  // We need to test highlight animation which is disabled in web test mode.
  ScopedWebTestMode web_test_mode(false);
  WebViewImpl* web_view_impl = web_view_helper_.GetWebView();

  size_t layer_count_before_highlight = LayerCount();

  GestureEventWithHitTestResults targeted_event =
      GestureShowPress(gfx::PointF(20, 20));
  Node* touch_node = web_view_impl->BestTapNode(targeted_event);
  ASSERT_TRUE(touch_node);

  // This is to reproduce crbug.com/1193486 without the fix by forcing the node
  // to always have paint properties. The issue was otherwise hidden because
  // we also unnecessarily forced PaintPropertyChangeType::kNodeAddedOrRemoved
  // when an object entered or exited the highlighted mode.
  To<Element>(touch_node)
      ->SetInlineStyleProperty(CSSPropertyID::kTransform, "translateX(-1px)",
                               false);

  web_view_impl->EnableTapHighlightAtPoint(targeted_event);
  // The highlight should create one additional layer.
  EXPECT_EQ(layer_count_before_highlight + 1, LayerCount());

  auto* highlight = GetLinkHighlightImpl();
  ASSERT_TRUE(highlight);

  // Check that the link highlight cc layer has a cc effect property tree node.
  EXPECT_EQ(1u, highlight->FragmentCountForTesting());
  auto* layer = highlight->LayerForTesting(0);
  // We don't set layer's element id.
  EXPECT_EQ(cc::ElementId(), layer->element_id());
  auto effect_tree_index = layer->effect_tree_index();
  auto* property_trees = layer->layer_tree_host()->property_trees();
  EXPECT_EQ(effect_tree_index,
            property_trees->effect_tree()
                .FindNodeFromElementId(highlight->ElementIdForTesting())
                ->id);
  // The link highlight cc effect node should correspond to the blink effect
  // node.
  EXPECT_EQ(highlight->Effect().GetCompositorElementId(),
            highlight->ElementIdForTesting());

  // Initially the highlight node has full opacity as it is expected to remain
  // visible until the user completes a tap. See https://crbug.com/974631
  EXPECT_EQ(1.f, highlight->Effect().Opacity());
  EXPECT_TRUE(highlight->Effect().HasActiveOpacityAnimation());

  // After starting the highlight animation the effect node's opacity should
  // be 0.f as it will be overridden by the animation but may become visible
  // before the animation is destructed. See https://crbug.com/974160
  GetLinkHighlight().UpdateOpacityAndRequestAnimation();
  EXPECT_EQ(0.f, highlight->Effect().Opacity());
  EXPECT_TRUE(highlight->Effect().HasActiveOpacityAnimation());

  highlight->NotifyAnimationFinished(base::TimeDelta(), 0);
  EXPECT_TRUE(web_view_impl->MainFrameImpl()
                  ->GetFrameView()
                  ->VisualViewportOrOverlayNeedsRepaintForTesting());
  UpdateAllLifecyclePhases();
  // Removing the highlight layer should drop the cc layer count by one.
  EXPECT_EQ(layer_count_before_highlight, LayerCount());
}

// A long press should fade out the highlight created by the show press.
TEST_P(LinkHighlightImplTest, LongPressFadesOutHighlight) {
  // We need to test highlight animation which is disabled in web test mode.
  ScopedWebTestMode web_test_mode(false);
  WebViewImpl* web_view_impl = web_view_helper_.GetWebView();
  size_t layer_count_before_highlight = LayerCount();
  size_t animation_count_before_highlight = AnimationCount();

  // Dispatch through the widget so the test covers the LongPress ->
  // UpdateOpacityAndRequestAnimation() wiring in WebFrameWidgetImpl.
  auto send_gesture = [web_view_impl](WebInputEvent::Type type) {
    WebGestureEvent event(type, WebInputEvent::kNoModifiers,
                          WebInputEvent::GetStaticTimeStampForTests(),
                          WebGestureDevice::kTouchscreen);
    event.SetPositionInWidget(gfx::PointF(20, 20));
    web_view_impl->MainFrameWidget()->HandleInputEvent(
        WebCoalescedInputEvent(event, ui::LatencyInfo()));
  };

  send_gesture(WebInputEvent::Type::kGestureShowPress);
  auto* highlight = GetLinkHighlightImpl();
  ASSERT_TRUE(highlight);
  EXPECT_EQ(1.f, highlight->Effect().Opacity());

  send_gesture(WebInputEvent::Type::kGestureLongPress);
  ASSERT_EQ(highlight, GetLinkHighlightImpl());
  // The effect node is set to the target opacity while the compositor
  // animation fades the highlight out. See https://crbug.com/974160
  EXPECT_EQ(0.f, highlight->Effect().Opacity());
  EXPECT_TRUE(highlight->Effect().HasActiveOpacityAnimation());
  // The animation is not created until the next lifecycle update.
  EXPECT_EQ(animation_count_before_highlight, AnimationCount());
  UpdateAllLifecyclePhases();
  EXPECT_EQ(layer_count_before_highlight + 1, LayerCount());
  EXPECT_EQ(animation_count_before_highlight + 1, AnimationCount());

  // Once the fade-out finishes, the highlight layer and animation are removed.
  highlight->NotifyAnimationFinished(base::TimeDelta(), 0);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(layer_count_before_highlight, LayerCount());
  EXPECT_EQ(animation_count_before_highlight, AnimationCount());
}

TEST_P(LinkHighlightImplTest, RemoveNodeDuringHighlightAnimation) {
  // We need to test highlight animation which is disabled in web test mode.
  ScopedWebTestMode web_test_mode(false);
  WebViewImpl* web_view_impl = web_view_helper_.GetWebView();

  size_t layer_count_before_highlight = LayerCount();
  size_t animation_count_before_highlight = AnimationCount();

  GestureEventWithHitTestResults targeted_event =
      GestureShowPress(gfx::PointF(20, 20));
  Node* touch_node = web_view_impl->BestTapNode(targeted_event);
  ASSERT_TRUE(touch_node);

  web_view_impl->EnableTapHighlightAtPoint(targeted_event);
  GetLinkHighlight().UpdateOpacityAndRequestAnimation();
  // The animation should not be created until the next lifecycle update
  // after the effect node composition can be verified.
  EXPECT_EQ(animation_count_before_highlight, AnimationCount());
  UpdateAllLifecyclePhases();
  // The highlight should create one additional layer and animate it.
  EXPECT_EQ(layer_count_before_highlight + 1, LayerCount());
  EXPECT_EQ(animation_count_before_highlight + 1, AnimationCount());

  touch_node->remove(IGNORE_EXCEPTION_FOR_TESTING);
  UpdateAllLifecyclePhases();
  // Removing the highlight layer should drop the cc layer count by one and
  // its corresponding animation.
  EXPECT_EQ(layer_count_before_highlight, LayerCount());
  EXPECT_EQ(animation_count_before_highlight, AnimationCount());
}

TEST_P(LinkHighlightImplTest, MultiColumn) {
  WebViewImpl* web_view_impl = web_view_helper_.GetWebView();

  UpdateAllLifecyclePhases();
  size_t layer_count_before_highlight = LayerCount();

  // This will touch the link under multicol.
  GestureEventWithHitTestResults targeted_event =
      GestureShowPress(gfx::PointF(20, 300));
  Node* touch_node = web_view_impl->BestTapNode(targeted_event);
  ASSERT_TRUE(touch_node);

  web_view_impl->EnableTapHighlightAtPoint(targeted_event);

  const auto* highlight = GetLinkHighlightImpl();
  ASSERT_TRUE(highlight);

  // The link highlight cc effect node should correspond to the blink effect
  // node.
  const auto& effect = highlight->Effect();
  EXPECT_EQ(effect.GetCompositorElementId(), highlight->ElementIdForTesting());
  EXPECT_TRUE(effect.HasActiveOpacityAnimation());

  const auto* first_fragment = &touch_node->GetLayoutObject()->FirstFragment();
  ASSERT_EQ(2u, touch_node->GetLayoutObject()->FragmentList().size());

  auto check_layer = [&](const cc::PictureLayer* layer) {
    ASSERT_TRUE(layer);
    // We don't set layer's element id.
    EXPECT_EQ(cc::ElementId(), layer->element_id());
    auto effect_tree_index = layer->effect_tree_index();
    auto* property_trees = layer->layer_tree_host()->property_trees();
    EXPECT_EQ(effect_tree_index,
              property_trees->effect_tree()
                  .FindNodeFromElementId(highlight->ElementIdForTesting())
                  ->id);
  };

  // The highlight should create 2 additional layer, each for each fragment.
  EXPECT_EQ(layer_count_before_highlight + 2, LayerCount());
  EXPECT_EQ(2u, highlight->FragmentCountForTesting());
  check_layer(highlight->LayerForTesting(0));
  check_layer(highlight->LayerForTesting(1));

  Element* multicol = touch_node->parentElement();
  EXPECT_EQ(50, multicol->OffsetHeight());
  // Make multicol shorter to create 3 total columns for touch_node.
  multicol->setAttribute(html_names::kStyleAttr, AtomicString("height: 25px"));
  UpdateAllLifecyclePhases();
  ASSERT_EQ(first_fragment, &touch_node->GetLayoutObject()->FirstFragment());
  ASSERT_EQ(3u, touch_node->GetLayoutObject()->FragmentList().size());

  EXPECT_EQ(layer_count_before_highlight + 3, LayerCount());
  EXPECT_EQ(3u, highlight->FragmentCountForTesting());
  check_layer(highlight->LayerForTesting(0));
  check_layer(highlight->LayerForTesting(1));
  check_layer(highlight->LayerForTesting(2));

  // Make multicol taller to create only 1 column for touch_node.
  multicol->setAttribute(html_names::kStyleAttr, AtomicString("height: 100px"));
  UpdateAllLifecyclePhases();
  ASSERT_EQ(first_fragment, &touch_node->GetLayoutObject()->FirstFragment());
  EXPECT_EQ(1u, touch_node->GetLayoutObject()->FragmentList().size());

  EXPECT_EQ(layer_count_before_highlight + 1, LayerCount());
  EXPECT_EQ(1u, highlight->FragmentCountForTesting());
  check_layer(highlight->LayerForTesting(0));

  touch_node->remove(IGNORE_EXCEPTION_FOR_TESTING);
  UpdateAllLifecyclePhases();
  // Removing the highlight layer should drop the cc layers for highlights.
  EXPECT_EQ(layer_count_before_highlight, LayerCount());
}

TEST_P(LinkHighlightImplTest, ImageUsemapOutsideAreaDoesNotHighlight) {
  // Regression test for crbug.com/40909819. Tapping on <img usemap="...">
  // outside of every map area must not produce a link highlight.
  WebViewImpl* web_view_impl = web_view_helper_.GetWebView();
  SetUpImageUsemap();

  // Image bounds are (300..400, 20..120); the <area> covers only
  // (300..320, 20..40). (350, 60) is inside the image but outside every
  // area. Pre-fix, BestTapNode returned the image here (because <img
  // usemap> sets IsLink()) and a highlight briefly painted and then
  // disappeared, which is the flicker the user reported.
  GestureEventWithHitTestResults outside_area =
      GestureShowPress(gfx::PointF(350, 60));
  EXPECT_FALSE(web_view_impl->BestTapNode(outside_area));
}

TEST_P(LinkHighlightImplTest, ImageUsemapInsideAreaResolvesToArea) {
  // Complement to ImageUsemapOutsideAreaDoesNotHighlight: a tap inside the
  // <area> must still resolve to the area link (not get filtered out by
  // the image-usemap skip in BestTapNode).
  Element* area = SetUpImageUsemap();

  // (310, 30) is inside the <area> rect; HitTestResult::SetInnerNode
  // resolves the inner node to the <area> via ImageAreaForImage.
  GestureEventWithHitTestResults inside_area =
      GestureShowPress(gfx::PointF(310, 30));
  EXPECT_EQ(area, inside_area.GetHitTestResult().InnerNode());
}

TEST_P(LinkHighlightImplTest, DisplayContents) {
  WebViewImpl* web_view_impl = web_view_helper_.GetWebView();

  GestureEventWithHitTestResults targeted_event =
      GestureShowPress(gfx::PointF(20, 400));
  const Node* touched_node = targeted_event.GetHitTestResult().InnerNode();
  EXPECT_TRUE(touched_node->IsTextNode());
  EXPECT_FALSE(web_view_impl->BestTapNode(targeted_event));

  web_view_impl->EnableTapHighlightAtPoint(targeted_event);
  EXPECT_FALSE(GetLinkHighlightImpl());
}

}  // namespace blink
