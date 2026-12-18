// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/local_frame_view.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "cc/base/features.h"
#include "content/test/test_blink_web_unit_test_support.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/scroll/scrollbar_mode.mojom-blink.h"
#include "third_party/blink/public/web/web_plugin_params.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/css/css_style_declaration.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/exported/web_plugin_container_impl.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/html_anchor_element.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_object_element.h"
#include "third_party/blink/renderer/core/html/html_plugin_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/media_type_names.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/paint/paint_property_tree_printer.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/fake_web_plugin.h"
#include "third_party/blink/renderer/core/testing/scoped_mock_overlay_scrollbars.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/view_transition/view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_skip_reason.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_artifact.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_controller.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "ui/gfx/geometry/size.h"

using blink::test::RunPendingTasks;
using testing::_;

namespace blink {
namespace {

class AnimationMockChromeClient : public RenderingTestChromeClient {
 public:
  AnimationMockChromeClient() : has_scheduled_animation_(false) {}

  // ChromeClient
  MOCK_METHOD3(MockUpdateTooltipUnderCursor,
               void(LocalFrame*, const String&, TextDirection));
  void UpdateTooltipUnderCursor(LocalFrame& frame,
                                const String& tooltip_text,
                                TextDirection dir) override {
    MockUpdateTooltipUnderCursor(&frame, tooltip_text, dir);
  }

  void ScheduleAnimation(const LocalFrameView*,
                         cc::BeginMainFrameReason,
                         base::TimeDelta = base::TimeDelta(),
                         bool urgent = false) override {
    has_scheduled_animation_ = true;
  }
  bool has_scheduled_animation_;
};

class LocalFrameViewTest : public RenderingTest {
 protected:
  LocalFrameViewTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()),
        chrome_client_(MakeGarbageCollected<AnimationMockChromeClient>()) {}

  ~LocalFrameViewTest() override {
    testing::Mock::VerifyAndClearExpectations(&GetAnimationMockChromeClient());
  }

  RenderingTestChromeClient& GetChromeClient() const override {
    return *chrome_client_;
  }

  void SetUp() override {
    EnableCompositing();
    RenderingTest::SetUp();
  }

  AnimationMockChromeClient& GetAnimationMockChromeClient() const {
    return *chrome_client_;
  }

 private:
  Persistent<AnimationMockChromeClient> chrome_client_;
};

TEST_F(LocalFrameViewTest, SetPaintInvalidationDuringUpdateAllLifecyclePhases) {
  SetBodyInnerHTML("<div id='a' style='color: blue'>A</div>");
  GetElementById("a")->setAttribute(html_names::kStyleAttr,
                                    AtomicString("color: green"));
  GetAnimationMockChromeClient().has_scheduled_animation_ = false;
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetAnimationMockChromeClient().has_scheduled_animation_);
}

TEST_F(LocalFrameViewTest,
       SetPaintInvalidationDuringUpdateLifecyclePhasesToPrePaintClean) {
  SetBodyInnerHTML("<div id='a' style='color: blue'>A</div>");
  GetElementById("a")->setAttribute(html_names::kStyleAttr,
                                    AtomicString("color: green"));
  GetAnimationMockChromeClient().has_scheduled_animation_ = false;
  GetDocument().View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(GetAnimationMockChromeClient().has_scheduled_animation_);
}

TEST_F(LocalFrameViewTest, SetPaintInvalidationOutOfUpdateAllLifecyclePhases) {
  SetBodyInnerHTML("<div id='a' style='color: blue'>A</div>");
  GetAnimationMockChromeClient().has_scheduled_animation_ = false;
  GetElementById("a")->GetLayoutObject()->SetShouldDoFullPaintInvalidation();
  EXPECT_TRUE(GetAnimationMockChromeClient().has_scheduled_animation_);
  GetAnimationMockChromeClient().has_scheduled_animation_ = false;
  UpdateAllLifecyclePhasesForTest();
  GetElementById("a")->GetLayoutObject()->SetShouldDoFullPaintInvalidation();
  EXPECT_TRUE(GetAnimationMockChromeClient().has_scheduled_animation_);
  GetAnimationMockChromeClient().has_scheduled_animation_ = false;
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetAnimationMockChromeClient().has_scheduled_animation_);
}

// If we don't hide the tooltip on scroll, it can negatively impact scrolling
// performance. See crbug.com/586852 for details.
TEST_F(LocalFrameViewTest, HideTooltipWhenScrollPositionChanges) {
  SetBodyInnerHTML("<div style='width:1000px;height:1000px'></div>");

  EXPECT_CALL(
      GetAnimationMockChromeClient(),
      MockUpdateTooltipUnderCursor(GetDocument().GetFrame(), String(), _));
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(1, 1), mojom::blink::ScrollType::kUser,
      cc::ScrollSourceType::kNone);

  // Programmatic scrolling should not dismiss the tooltip, so
  // MockUpdateTooltipUnderCursor should not be called for this invocation.
  EXPECT_CALL(
      GetAnimationMockChromeClient(),
      MockUpdateTooltipUnderCursor(GetDocument().GetFrame(), String(), _))
      .Times(0);
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(2, 2), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
}

// NoOverflowInIncrementVisuallyNonEmptyPixelCount tests fail if the number of
// pixels is calculated in 32-bit integer, because 65536 * 65536 would become 0
// if it was calculated in 32-bit and thus it would be considered as empty.
TEST_F(LocalFrameViewTest, NoOverflowInIncrementVisuallyNonEmptyPixelCount) {
  EXPECT_FALSE(GetDocument().View()->IsVisuallyNonEmpty());
  GetDocument().View()->IncrementVisuallyNonEmptyPixelCount(
      gfx::Size(65536, 65536));
  EXPECT_TRUE(GetDocument().View()->IsVisuallyNonEmpty());
}

TEST_F(LocalFrameViewTest, UpdateLifecyclePhasesForPrintingDetachedFrame) {
  SetBodyInnerHTML("<iframe style='display: none'></iframe>");
  SetChildFrameHTML("A");

  ChildFrame().StartPrinting(WebPrintParams(gfx::SizeF(200, 200)));
  ChildDocument().View()->UpdateLifecyclePhasesForPrinting();

  // The following checks that the detached frame has been walked for PrePaint.
  EXPECT_EQ(DocumentLifecycle::kPrePaintClean,
            GetDocument().Lifecycle().GetState());
  EXPECT_EQ(DocumentLifecycle::kPrePaintClean,
            ChildDocument().Lifecycle().GetState());
  auto* child_layout_view = ChildDocument().GetLayoutView();
  EXPECT_TRUE(child_layout_view->FirstFragment().PaintProperties());
}

TEST_F(LocalFrameViewTest, PrintFrameUpdateAllLifecyclePhases) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML("A");

  ChildFrame().StartPrinting(WebPrintParams(gfx::SizeF(200, 200)));
  ChildDocument().View()->UpdateLifecyclePhasesForPrinting();

  EXPECT_EQ(DocumentLifecycle::kPrePaintClean,
            GetDocument().Lifecycle().GetState());
  EXPECT_EQ(DocumentLifecycle::kPrePaintClean,
            ChildDocument().Lifecycle().GetState());

  // In case UpdateAllLifecyclePhases is called during child frame printing for
  // any reason, we should not paint.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(DocumentLifecycle::kPrePaintClean,
            GetDocument().Lifecycle().GetState());
  EXPECT_EQ(DocumentLifecycle::kPrePaintClean,
            ChildDocument().Lifecycle().GetState());

  ChildFrame().EndPrinting();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(DocumentLifecycle::kPaintClean,
            GetDocument().Lifecycle().GetState());
  EXPECT_EQ(DocumentLifecycle::kPaintClean,
            ChildDocument().Lifecycle().GetState());
}

TEST_F(LocalFrameViewTest, CanHaveScrollbarsIfScrollingAttrEqualsNoChanged) {
  SetBodyInnerHTML("<iframe scrolling='no'></iframe>");
  EXPECT_FALSE(ChildDocument().View()->CanHaveScrollbars());

  ChildDocument().WillChangeFrameOwnerProperties(
      0, 0, mojom::blink::ScrollbarMode::kAlwaysOn, false,
      mojom::blink::ColorScheme::kLight,
      mojom::blink::PreferredColorScheme::kLight);
  EXPECT_TRUE(ChildDocument().View()->CanHaveScrollbars());
}

TEST_F(LocalFrameViewTest, ConvertFromToRootFrameWithRotation) {
  SetBodyInnerHTML(R"HTML(
    <iframe id="frame" style="position: absolute; left: 10px; top: 20px;
        width: 200px; height: 200px; border: none; transform: rotate(90deg);">
    </iframe>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  gfx::Rect rect(100, 100, 50, 80);

  if (RuntimeEnabledFeatures::AvoidEmbeddedContentViewLocationEnabled()) {
    EXPECT_EQ(gfx::Rect(80, 60, 80, 50),
              ChildFrame().View()->ConvertFromRootFrame(rect));
  } else {
    // Incorrect.
    EXPECT_EQ(gfx::Rect(90, 80, 50, 80),
              ChildFrame().View()->ConvertFromRootFrame(rect));
  }
  EXPECT_EQ(gfx::Rect(30, 120, 80, 50),
            ChildFrame().View()->ConvertToRootFrame(rect));
}

TEST_F(LocalFrameViewTest, ConvertFromToRootFrameWithScale) {
  SetBodyInnerHTML(R"HTML(
    <iframe id="frame" style="position: absolute; left: 10px; top: 20px;
        width: 200px; height: 200px; border: none;
        transform-origin: 0 0; transform: scale(2);">
    </iframe>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  gfx::Rect rect(100, 100, 50, 80);

  if (RuntimeEnabledFeatures::AvoidEmbeddedContentViewLocationEnabled()) {
    EXPECT_EQ(gfx::Rect(45, 40, 25, 40),
              ChildFrame().View()->ConvertFromRootFrame(rect));
  } else {
    // Incorrect.
    EXPECT_EQ(gfx::Rect(90, 80, 50, 80),
              ChildFrame().View()->ConvertFromRootFrame(rect));
  }
  EXPECT_EQ(gfx::Rect(210, 220, 100, 160),
            ChildFrame().View()->ConvertToRootFrame(rect));
}

TEST_F(LocalFrameViewTest,
       MainThreadScrollingForBackgroundFixedAttachmentWithCompositing) {
  SetPreferCompositingToLCDText(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      .fixed-background {
        background: linear-gradient(blue, red) fixed,
                    linear-gradient(white, black) local;
      }
    </style>
    <div id="div" style="width: 5000px; height: 5000px"></div>
  )HTML");

  auto* frame_view = GetDocument().View();
  EXPECT_EQ(0u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_FALSE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  Element* body = GetDocument().body();
  Element* html = GetDocument().documentElement();
  Element* div = GetElementById("div");

  // Only body has fixed background. No main thread scrolling.
  body->setAttribute(html_names::kClassAttr, AtomicString("fixed-background"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_FALSE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  // Both body and div have fixed background. Requires main thread scrolling.
  div->setAttribute(html_names::kClassAttr, AtomicString("fixed-background"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_TRUE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  // Only div has fixed background. Requires main thread scrolling.
  body->removeAttribute(html_names::kClassAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_TRUE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  // Only html has fixed background. No main thread scrolling.
  div->removeAttribute(html_names::kClassAttr);
  html->setAttribute(html_names::kClassAttr, AtomicString("fixed-background"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_FALSE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  // Both html and body have fixed background. Requires main thread scrolling.
  body->setAttribute(html_names::kClassAttr, AtomicString("fixed-background"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_TRUE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());
}

TEST_F(LocalFrameViewTest,
       MainThreadScrollingForBackgroundFixedAttachmentWithoutCompositing) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .fixed-background {
        background: linear-gradient(blue, red) fixed;
      }
    </style>
    <div id="div" style="width: 5000px; height: 5000px"></div>
  )HTML");

  auto* frame_view = GetDocument().View();
  EXPECT_EQ(0u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_FALSE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  Element* body = GetDocument().body();
  Element* html = GetDocument().documentElement();
  Element* div = GetElementById("div");

  // When not prefer compositing, we use main thread scrolling when there is
  // any object with fixed-attachment background.
  body->setAttribute(html_names::kClassAttr, AtomicString("fixed-background"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_TRUE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  div->setAttribute(html_names::kClassAttr, AtomicString("fixed-background"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_TRUE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  body->removeAttribute(html_names::kClassAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_TRUE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  div->removeAttribute(html_names::kClassAttr);
  html->setAttribute(html_names::kClassAttr, AtomicString("fixed-background"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_TRUE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());

  body->setAttribute(html_names::kClassAttr, AtomicString("fixed-background"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2u, frame_view->BackgroundAttachmentFixedObjects().size());
  EXPECT_TRUE(
      frame_view->RequiresMainThreadScrollingForBackgroundAttachmentFixed());
}

class DraggableRegionsChromeClient : public RenderingTestChromeClient {
 public:
  bool SupportsDraggableRegions() override {
    return supports_draggable_regions_;
  }
  void DraggableRegionsChanged() override { ++draggable_regions_changed_; }

  bool supports_draggable_regions_ = true;
  int draggable_regions_changed_ = 0;
};

class LocalFrameViewDraggableRegionsTest : public RenderingTest {
 protected:
  LocalFrameViewDraggableRegionsTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()),
        chrome_client_(MakeGarbageCollected<DraggableRegionsChromeClient>()) {}

  RenderingTestChromeClient& GetChromeClient() const override {
    return *chrome_client_;
  }
  int DraggableRegionsChangedCount() const {
    return chrome_client_->draggable_regions_changed_;
  }
  void SetSupportsDraggableRegions(bool supports) {
    chrome_client_->supports_draggable_regions_ = supports;
  }

 private:
  Persistent<DraggableRegionsChromeClient> chrome_client_;
};

// A style change that may affect draggable regions but turns out not to must
// still clear the dirty bit, so that later paints do not keep recomputing the
// regions.
TEST_F(LocalFrameViewDraggableRegionsTest,
       DirtyBitClearedWhenRegionsUnchanged) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #drag { app-region: drag; position: relative; z-index: 1;
              width: 100px; height: 50px; }
    </style>
    <div id="drag"></div>
  )HTML");

  ASSERT_EQ(1u, GetDocument().DraggableRegions().size());
  EXPECT_EQ(PhysicalRect(0, 0, 100, 50),
            GetDocument().DraggableRegions()[0].bounds);
  EXPECT_FALSE(GetDocument().DraggableRegionsDirty());
  int changed_count = DraggableRegionsChangedCount();

  // A z-index change marks the regions dirty but needs no layout, so they are
  // recomputed at paint. Here they do not change.
  Element* drag = GetElementById("drag");
  drag->SetInlineStyleProperty(CSSPropertyID::kZIndex, "2");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(GetDocument().DraggableRegionsDirty());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetDocument().DraggableRegionsDirty());
  EXPECT_EQ(changed_count, DraggableRegionsChangedCount());
  EXPECT_EQ(1u, GetDocument().DraggableRegions().size());
}

// Draggable regions are in absolute coordinates, so a transform change, which
// needs neither layout nor a scroll update, and with will-change not even a
// repaint, must still update them.
TEST_F(LocalFrameViewDraggableRegionsTest, TransformChangeUpdatesRegions) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #drag { app-region: drag; width: 100px; height: 50px;
              will-change: transform; }
    </style>
    <div id="drag"></div>
  )HTML");

  ASSERT_EQ(1u, GetDocument().DraggableRegions().size());
  EXPECT_EQ(PhysicalRect(0, 0, 100, 50),
            GetDocument().DraggableRegions()[0].bounds);
  int changed_count = DraggableRegionsChangedCount();

  Element* drag = GetElementById("drag");
  drag->SetInlineStyleProperty(CSSPropertyID::kTransform, "translateX(30px)");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(1u, GetDocument().DraggableRegions().size());
  EXPECT_EQ(PhysicalRect(30, 0, 100, 50),
            GetDocument().DraggableRegions()[0].bounds);
  EXPECT_EQ(changed_count + 1, DraggableRegionsChangedCount());
  EXPECT_FALSE(GetDocument().DraggableRegionsDirty());

  drag->SetInlineStyleProperty(CSSPropertyID::kTransform, "translateY(10px)");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(1u, GetDocument().DraggableRegions().size());
  EXPECT_EQ(PhysicalRect(0, 10, 100, 50),
            GetDocument().DraggableRegions()[0].bounds);
  EXPECT_EQ(changed_count + 2, DraggableRegionsChangedCount());
}

// Adding, removing and restyling app-region elements updates the regions, in
// layout tree order.
TEST_F(LocalFrameViewDraggableRegionsTest, AddRemoveAndRestyleRegionElements) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      div { width: 100px; height: 20px; }
      .drag { app-region: drag; }
      .no-drag { app-region: no-drag; }
    </style>
    <div id="a" class="drag"></div>
    <div id="b" class="no-drag"></div>
    <div id="c"></div>
  )HTML");

  auto expect_regions = [&](Vector<DraggableRegionValue> expected) {
    const Vector<DraggableRegionValue>& actual =
        GetDocument().DraggableRegions();
    ASSERT_EQ(expected.size(), actual.size());
    for (wtf_size_t i = 0; i < expected.size(); ++i) {
      EXPECT_EQ(expected[i].bounds, actual[i].bounds) << i;
      EXPECT_EQ(expected[i].draggable, actual[i].draggable) << i;
    }
    EXPECT_FALSE(GetDocument().DraggableRegionsDirty());
  };
  expect_regions({{PhysicalRect(0, 0, 100, 20), true},
                  {PhysicalRect(0, 20, 100, 20), false}});

  Element* a = GetElementById("a");
  Element* b = GetElementById("b");
  Element* c = GetElementById("c");
  c->setAttribute(html_names::kClassAttr, AtomicString("drag"));
  UpdateAllLifecyclePhasesForTest();
  expect_regions({{PhysicalRect(0, 0, 100, 20), true},
                  {PhysicalRect(0, 20, 100, 20), false},
                  {PhysicalRect(0, 40, 100, 20), true}});

  a->remove();
  UpdateAllLifecyclePhasesForTest();
  expect_regions({{PhysicalRect(0, 0, 100, 20), false},
                  {PhysicalRect(0, 20, 100, 20), true}});

  b->removeAttribute(html_names::kClassAttr);
  UpdateAllLifecyclePhasesForTest();
  expect_regions({{PhysicalRect(0, 20, 100, 20), true}});

  b->setAttribute(html_names::kClassAttr, AtomicString("drag"));
  UpdateAllLifecyclePhasesForTest();
  expect_regions({{PhysicalRect(0, 0, 100, 20), true},
                  {PhysicalRect(0, 20, 100, 20), true}});

  c->SetInlineStyleProperty(CSSPropertyID::kDisplay, "none");
  UpdateAllLifecyclePhasesForTest();
  expect_regions({{PhysicalRect(0, 0, 100, 20), true}});

  c->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
  UpdateAllLifecyclePhasesForTest();
  expect_regions({{PhysicalRect(0, 0, 100, 20), true},
                  {PhysicalRect(0, 20, 100, 20), true}});
}

// Moving a subtree whose root has no app-region but which contains an
// app-region descendant must keep the regions in layout tree order.
TEST_F(LocalFrameViewDraggableRegionsTest, MoveSubtreeWithRegionDescendant) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #inner, #a { width: 100px; height: 20px; }
      #inner { app-region: no-drag; }
      #a { app-region: drag; }
    </style>
    <div id="wrapper"><div><div id="inner"></div></div></div>
    <div id="a"></div>
  )HTML");

  Vector<DraggableRegionValue> regions = GetDocument().DraggableRegions();
  ASSERT_EQ(2u, regions.size());
  EXPECT_FALSE(regions[0].draggable);
  EXPECT_EQ(PhysicalRect(0, 0, 100, 20), regions[0].bounds);
  EXPECT_TRUE(regions[1].draggable);
  EXPECT_EQ(PhysicalRect(0, 20, 100, 20), regions[1].bounds);

  GetDocument().body()->AppendChild(GetElementById("wrapper"));
  UpdateAllLifecyclePhasesForTest();
  regions = GetDocument().DraggableRegions();
  ASSERT_EQ(2u, regions.size());
  EXPECT_TRUE(regions[0].draggable);
  EXPECT_EQ(PhysicalRect(0, 0, 100, 20), regions[0].bounds);
  EXPECT_FALSE(regions[1].draggable);
  EXPECT_EQ(PhysicalRect(0, 20, 100, 20), regions[1].bounds);
}

// An anonymous block inherits window-drag from its app-region parent and so
// contributes a region. When it is collapsed away (here because the multicol
// container stops being one) it leaves the tree without
// LayoutObject::WillBeRemovedFromTree(); the cached object list must still
// drop it.
TEST_F(LocalFrameViewDraggableRegionsTest, CollapsedAnonymousBlock) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #multicol { app-region: drag; columns: 2; width: 100px; height: 50px; }
    </style>
    <div id="multicol">x</div>
  )HTML");

  Element* multicol = GetElementById("multicol");
  const LayoutObject* anonymous_block = nullptr;
  for (const LayoutObject* child =
           multicol->GetLayoutObject()->SlowFirstChild();
       child; child = child->NextSibling()) {
    if (child->IsAnonymousBlockFlow()) {
      anonymous_block = child;
    }
  }
  ASSERT_TRUE(anonymous_block);
  EXPECT_EQ(EDraggableRegionMode::kMove,
            anonymous_block->Style().DraggableRegionMode());
  EXPECT_LT(1u, GetDocument().DraggableRegions().size());

  multicol->SetInlineStyleProperty(CSSPropertyID::kColumns, "auto");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(multicol->GetLayoutObject()->SlowFirstChild()->IsText());
  Vector<DraggableRegionValue> regions = GetDocument().DraggableRegions();
  ASSERT_EQ(1u, regions.size());
  EXPECT_TRUE(regions[0].draggable);
  EXPECT_EQ(PhysicalRect(0, 0, 100, 50), regions[0].bounds);
}

// The embedder can turn draggable region support on and off at run time. While
// it is off nothing is collected; when it is turned on again the regions must
// reflect DOM changes made in between.

// An inline app-region box that spans two lines is one region covering both
// lines.
TEST_F(LocalFrameViewDraggableRegionsTest, InlineAcrossLinesIsOneRegion) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>body { margin: 0; font: 10px/10px Ahem; }</style>
    <div style="width: 600px">
      A<br><span id="s" style="app-region: drag">BC<br>DEF</span>
    </div>
  )HTML");
  const Vector<DraggableRegionValue>& regions =
      GetDocument().DraggableRegions();
  ASSERT_EQ(1u, regions.size());
  EXPECT_EQ(PhysicalRect(0, 10, 30, 20), regions[0].bounds);
  EXPECT_TRUE(regions[0].draggable);
}

// An app-region element added inside and removed from a relayout boundary is
// picked up and dropped again.
TEST_F(LocalFrameViewDraggableRegionsTest, RegionInsideContainStrict) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #island { contain: strict; width: 200px; height: 100px; }
      #r { app-region: no-drag; width: 50px; height: 10px; }
    </style>
    <div id="island"><div id="slot"></div></div>
  )HTML");
  EXPECT_TRUE(GetDocument().DraggableRegions().empty());

  Element* r = GetDocument().CreateRawElement(html_names::kDivTag);
  r->SetIdAttribute(AtomicString("r"));
  GetElementById("slot")->AppendChild(r);
  UpdateAllLifecyclePhasesForTest();
  const Vector<DraggableRegionValue>& regions =
      GetDocument().DraggableRegions();
  ASSERT_EQ(1u, regions.size());
  EXPECT_EQ(PhysicalRect(0, 0, 50, 10), regions[0].bounds);
  EXPECT_FALSE(regions[0].draggable);

  r->remove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(GetDocument().DraggableRegions().empty());
  EXPECT_FALSE(GetDocument().DraggableRegionsDirty());
}

// App-region boxes inside an SVG <foreignObject> are reported, in tree order.
TEST_F(LocalFrameViewDraggableRegionsTest, RegionInsideSVGForeignObject) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #r { app-region: no-drag; width: 30px; height: 10px; }
      #after { app-region: drag; width: 100px; height: 20px; }
    </style>
    <svg id="svg" width="200" height="100">
      <foreignObject id="fo" x="10" y="20" width="100" height="50">
        <div xmlns="http://www.w3.org/1999/xhtml" id="r"></div>
      </foreignObject>
    </svg>
    <div id="after"></div>
  )HTML");
  Vector<DraggableRegionValue> regions = GetDocument().DraggableRegions();
  ASSERT_EQ(2u, regions.size());
  EXPECT_EQ(PhysicalRect(10, 20, 30, 10), regions[0].bounds);
  EXPECT_FALSE(regions[0].draggable);
  EXPECT_TRUE(regions[1].draggable);

  GetElementById("r")->remove();
  UpdateAllLifecyclePhasesForTest();
  regions = GetDocument().DraggableRegions();
  ASSERT_EQ(1u, regions.size());
  EXPECT_TRUE(regions[0].draggable);

  GetElementById("svg")->remove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, GetDocument().DraggableRegions().size());
}

// Regions are reported in layout tree order. Embedders apply them in that
// order, so a positioned drag layer that comes first in the DOM must not end
// up after (and so on top of) its no-drag siblings.
TEST_F(LocalFrameViewDraggableRegionsTest, PositionedDragLayerKeepsTreeOrder) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #bar { position: relative; height: 32px; display: flex; }
      #overlay { position: absolute; inset: 0; app-region: drag; }
      button { app-region: no-drag; width: 40px; }
    </style>
    <div id="bar">
      <div id="overlay"></div>
      <button></button><button></button>
    </div>
  )HTML");
  const Vector<DraggableRegionValue>& regions =
      GetDocument().DraggableRegions();
  ASSERT_EQ(3u, regions.size());
  EXPECT_TRUE(regions[0].draggable);
  EXPECT_EQ(PhysicalRect(0, 0, 800, 32), regions[0].bounds);
  EXPECT_FALSE(regions[1].draggable);
  EXPECT_FALSE(regions[2].draggable);
}

// The pruning bit is cleared once a subtree has no app-region boxes left, and
// set again when one comes back.
TEST_F(LocalFrameViewDraggableRegionsTest, PruningBitClearedAndSetAgain) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #r { width: 50px; height: 10px; }
      .nd { app-region: no-drag; }
    </style>
    <div id="wrap"><div><div id="r" class="nd"></div></div></div>
  )HTML");
  LayoutObject* wrap = GetLayoutObjectByElementId("wrap");
  EXPECT_EQ(1u, GetDocument().DraggableRegions().size());
  EXPECT_TRUE(wrap->MayContainDraggableRegion());

  GetElementById("r")->removeAttribute(html_names::kClassAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(GetDocument().DraggableRegions().empty());
  EXPECT_FALSE(wrap->MayContainDraggableRegion());
  EXPECT_FALSE(GetLayoutView().MayContainDraggableRegion());

  GetElementById("r")->setAttribute(html_names::kClassAttr, AtomicString("nd"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, GetDocument().DraggableRegions().size());
  EXPECT_TRUE(wrap->MayContainDraggableRegion());
}

// A new LayoutObject gets its style, and with it its own
// MayContainDraggableRegion() bit, before it is in the tree, so it is
// LayoutObject::InsertedIntoTree() that marks the ancestors.
TEST_F(LocalFrameViewDraggableRegionsTest,
       AncestorsMarkedWhenInsertedIntoTree) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      div { width: 50px; height: 10px; }
    </style>
    <div id="target"></div>
  )HTML");
  EXPECT_TRUE(GetDocument().DraggableRegions().empty());

  // Becoming a float re-attaches #target's LayoutObject.
  Element* target = GetElementById("target");
  target->setAttribute(html_names::kStyleAttr,
                       AtomicString("float: left; app-region: drag"));
  UpdateAllLifecyclePhasesForTest();
  Vector<DraggableRegionValue> regions = GetDocument().DraggableRegions();
  ASSERT_EQ(1u, regions.size());
  EXPECT_TRUE(regions[0].draggable);
  EXPECT_TRUE(GetLayoutView().MayContainDraggableRegion());

  // So does inserting a new element that already has app-region.
  Element* added = GetDocument().CreateRawElement(html_names::kDivTag);
  added->setAttribute(html_names::kStyleAttr,
                      AtomicString("app-region: no-drag"));
  GetDocument().body()->AppendChild(added);
  UpdateAllLifecyclePhasesForTest();
  regions = GetDocument().DraggableRegions();
  ASSERT_EQ(2u, regions.size());
  EXPECT_FALSE(regions[1].draggable);
}

TEST_F(LocalFrameViewDraggableRegionsTest, SupportsDraggableRegionsToggle) {
  SetSupportsDraggableRegions(false);
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      div { app-region: drag; width: 100px; height: 20px; }
    </style>
    <div id="a"></div>
  )HTML");
  EXPECT_TRUE(GetDocument().HasDraggableRegions());
  EXPECT_TRUE(GetDocument().DraggableRegions().empty());

  // This is what WebViewImpl::SetSupportsDraggableRegions(true) does.
  SetSupportsDraggableRegions(true);
  GetDocument().View()->UpdateDocumentDraggableRegions();
  ASSERT_EQ(1u, GetDocument().DraggableRegions().size());
  EXPECT_EQ(PhysicalRect(0, 0, 100, 20),
            GetDocument().DraggableRegions()[0].bounds);
  EXPECT_EQ(1, DraggableRegionsChangedCount());

  SetSupportsDraggableRegions(false);
  UpdateAllLifecyclePhasesForTest();
  auto* b = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  b->SetInlineStyleProperty(CSSPropertyID::kWidth, "50px");
  GetDocument().body()->AppendChild(b);
  UpdateAllLifecyclePhasesForTest();
  GetElementById("a")->remove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1, DraggableRegionsChangedCount());

  SetSupportsDraggableRegions(true);
  GetDocument().View()->UpdateDocumentDraggableRegions();
  ASSERT_EQ(1u, GetDocument().DraggableRegions().size());
  EXPECT_EQ(PhysicalRect(0, 0, 50, 20),
            GetDocument().DraggableRegions()[0].bounds);
  EXPECT_EQ(2, DraggableRegionsChangedCount());
}

// Scrolling recomputes the regions from the cached object list. Only regions
// inside the scroller move; a scroller without app-region descendants reports
// nothing.
TEST_F(LocalFrameViewDraggableRegionsTest, ScrollUpdatesRegions) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      .scroller { overflow: scroll; width: 200px; height: 100px; }
      .content { height: 1000px; }
      #drag { app-region: drag; width: 100px; height: 20px; }
      #no-drag { app-region: no-drag; width: 100px; height: 20px; }
    </style>
    <div id="scroller" class="scroller">
      <div id="drag"></div>
      <div class="content"></div>
    </div>
    <div id="other" class="scroller"><div class="content"></div></div>
    <div id="no-drag"></div>
  )HTML");

  Vector<DraggableRegionValue> regions = GetDocument().DraggableRegions();
  ASSERT_EQ(2u, regions.size());
  EXPECT_EQ(PhysicalRect(0, 0, 100, 20), regions[0].bounds);
  EXPECT_EQ(PhysicalRect(0, 200, 100, 20), regions[1].bounds);
  int changed_count = DraggableRegionsChangedCount();

  // PaintLayerScrollableArea::UpdateScrollOffset() updates the regions
  // synchronously.
  GetElementById("scroller")->setScrollTop(15);
  regions = GetDocument().DraggableRegions();
  ASSERT_EQ(2u, regions.size());
  EXPECT_EQ(PhysicalRect(0, -15, 100, 20), regions[0].bounds);
  EXPECT_TRUE(regions[0].draggable);
  EXPECT_EQ(PhysicalRect(0, 200, 100, 20), regions[1].bounds);
  EXPECT_FALSE(regions[1].draggable);
  EXPECT_EQ(changed_count + 1, DraggableRegionsChangedCount());
  EXPECT_FALSE(GetDocument().DraggableRegionsDirty());

  GetElementById("other")->setScrollTop(15);
  EXPECT_EQ(changed_count + 1, DraggableRegionsChangedCount());
  EXPECT_FALSE(GetDocument().DraggableRegionsDirty());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(regions, GetDocument().DraggableRegions());
  EXPECT_EQ(changed_count + 1, DraggableRegionsChangedCount());
}

// With app-region inherited from body and custom scrollbar styles, the
// (temporary and permanent) LayoutCustomScrollbarPart objects get a style with
// a drag mode but are never in the layout tree. Styling them must not
// invalidate the cached object list, or every LayoutView layout would force a
// full tree walk.
TEST_F(LocalFrameViewDraggableRegionsTest,
       CustomScrollbarPartsDoNotAffectRegions) {
  USE_NON_OVERLAY_SCROLLBARS_OR_QUIT();
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; app-region: drag; }
      ::-webkit-scrollbar { width: 10px; height: 10px; }
      ::-webkit-scrollbar-thumb { background: blue; }
      #scroller { overflow: scroll; width: 100px; height: 100px; }
      #content { height: 500px; }
      #sibling { height: 20px; }
    </style>
    <div id="scroller"><div id="content"></div></div>
    <div id="sibling"></div>
  )HTML");

  Vector<DraggableRegionValue> regions = GetDocument().DraggableRegions();
  EXPECT_EQ(4u, regions.size());

  // Every LayoutView layout computes the hypothetical custom scrollbar
  // thickness, which creates, styles and destroys a temporary scrollbar part.
  EXPECT_EQ(10,
            GetLayoutView().GetScrollableArea()->HypotheticalScrollbarThickness(
                kVerticalScrollbar));

  // A style change on the scroller restyles its scrollbar parts.
  GetElementById("scroller")
      ->SetInlineStyleProperty(CSSPropertyID::kColor, "red");
  GetDocument().UpdateStyleAndLayoutTree();
  UpdateAllLifecyclePhasesForTest();
  regions = GetDocument().DraggableRegions();
  EXPECT_EQ(4u, regions.size());
}

class LocalFrameViewSimTest : public SimTest {};

// Ensure the fragment navigation "scroll into view and focus" behavior doesn't
// activate synchronously while rendering is blocked waiting on a stylesheet.
// See https://crbug.com/851338.
TEST_F(LocalFrameViewSimTest, FragmentNavChangesFocusWhileRenderingBlocked) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimSubresourceRequest css_resource("https://example.com/sheet.css",
                                     "text/css");
  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
      <!DOCTYPE html>
      <link rel="stylesheet" type="text/css" href="sheet.css">
      <a id="anchorlink" href="#bottom">Link to bottom of the page</a>
      <div style="height: 1000px;"></div>
      <input id="bottom">Bottom of the page</input>
    )HTML");

  ScrollableArea* viewport = GetDocument().View()->LayoutViewport();
  ASSERT_EQ(ScrollOffset(), viewport->GetScrollOffset());

  // We're still waiting on the stylesheet to load so the load event shouldn't
  // yet dispatch and rendering is deferred.
  ASSERT_FALSE(GetDocument().HaveRenderBlockingResourcesLoaded());
  EXPECT_FALSE(GetDocument().IsLoadCompleted());

  // Click on the anchor element. This will cause a synchronous same-document
  //  navigation.
  auto* anchor = To<HTMLAnchorElement>(GetElementById("anchorlink"));
  anchor->click();

  // Even though the navigation is synchronous, the active element shouldn't be
  // changed.
  EXPECT_EQ(GetDocument().body(), GetDocument().ActiveElement())
      << "Active element changed while rendering is blocked";
  EXPECT_EQ(ScrollOffset(), viewport->GetScrollOffset())
      << "Scroll offset changed while rendering is blocked";

  // Force a layout.
  anchor->style()->setProperty(GetDocument().GetExecutionContext(), "display",
                               "block", String(), ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  EXPECT_EQ(GetDocument().body(), GetDocument().ActiveElement())
      << "Active element changed due to layout while rendering is blocked";
  EXPECT_EQ(ScrollOffset(), viewport->GetScrollOffset())
      << "Scroll offset changed due to layout while rendering is blocked";

  // Complete the CSS stylesheet load so the document can finish loading. The
  // fragment should be activated at that point.
  css_resource.Complete("");
  RunPendingTasks();
  Compositor().BeginFrame();
  ASSERT_TRUE(GetDocument().IsLoadCompleted());
  EXPECT_EQ(GetElementById("bottom"), GetDocument().ActiveElement())
      << "Active element wasn't changed after load completed.";
  EXPECT_NE(ScrollOffset(), viewport->GetScrollOffset())
      << "Scroll offset wasn't changed after load completed.";
}

TEST_F(LocalFrameViewSimTest, ForcedLayoutWithIncompleteSVGChildFrame) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest svg_resource("https://example.com/file.svg", "image/svg+xml");

  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
      <!DOCTYPE html>
      <object data="file.svg"></object>
    )HTML");

  // Write the SVG document so that there is something to layout, but don't let
  // the resource finish loading.
  svg_resource.Write(R"SVG(
      <svg xmlns="http://www.w3.org/2000/svg"></svg>
    )SVG");

  // Mark the top-level document for layout and then force layout. This will
  // cause the layout tree in the <object> object to be built.
  GetDocument().View()->SetNeedsLayout();
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  svg_resource.Finish();
}

TEST_F(LocalFrameViewSimTest,
       PostLayoutValidationPreservesEmbeddedSVGAnimations) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest svg_resource("https://example.com/file.svg", "image/svg+xml");

  LoadURL("https://example.com/test.html");
  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      #cq { container-type: inline-size; width: 200px; }
      #obj { width: 100px; height: 100px; }
      @container (width > 100px) { #obj.zoomed { zoom: 2; } }
      #scroller {
        width: 200px; height: 50px; overflow: auto;
        scroll-marker-group: after;
      }
      #scroller::scroll-marker-group { position: absolute; display: block; }
      #scroller.flex::scroll-marker-group { display: flex; }
      #item { height: 200px; }
      #item::scroll-marker {
        content: "M"; display: block; content-visibility: hidden;
        contain-intrinsic-size: 10px 10px;
      }
      #item.inline::scroll-marker { display: inline; }
    </style>
    <div id="cq"><object id="obj" data="file.svg"></object></div>
    <div id="scroller"><div id="item"></div></div>
  )HTML");
  svg_resource.Complete(R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <style>
        @keyframes fade { from { opacity: 0.2; } to { opacity: 0.8; } }
        #r.anim { animation: fade 10s linear; }
        #t { opacity: 1; transition: opacity 10s linear; }
        #t.fade { opacity: 0; }
      </style>
      <rect id="r" width="50" height="50"></rect>
      <rect id="t" width="50" height="50"></rect>
    </svg>
  )SVG");
  Compositor().BeginFrame();

  auto* obj =
      To<HTMLObjectElement>(GetDocument().getElementById(AtomicString("obj")));
  Document* svg_doc = obj->contentDocument();
  ASSERT_TRUE(svg_doc && svg_doc->IsSVGDocument());

  svg_doc->getElementById(AtomicString("r"))
      ->classList()
      .Add(AtomicString("anim"));
  svg_doc->getElementById(AtomicString("t"))
      ->classList()
      .Add(AtomicString("fade"));
  obj->classList().Add(AtomicString("zoomed"));
  GetDocument()
      .getElementById(AtomicString("cq"))
      ->SetInlineStyleProperty(CSSPropertyID::kWidth, "250px");
  GetDocument()
      .getElementById(AtomicString("scroller"))
      ->classList()
      .Add(AtomicString("flex"));
  GetDocument()
      .getElementById(AtomicString("item"))
      ->classList()
      .Add(AtomicString("inline"));

  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(svg_doc->getAnimations().size(), 2u);
  Compositor().BeginFrame();
  EXPECT_EQ(svg_doc->getAnimations().size(), 2u);
}

TEST_F(LocalFrameViewTest, TogglePaintEligibility) {
  SetBodyInnerHTML("<iframe><p>Hello</p></iframe>");

  PaintTiming& parent_timing = PaintTiming::From(GetDocument());
  PaintTiming& child_timing = PaintTiming::From(ChildDocument());

  // Mainframes are unthrottled by default.
  EXPECT_FALSE(GetDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(parent_timing.FirstEligibleToPaint().is_null());

  GetDocument().View()->MarkFirstEligibleToPaint();
  EXPECT_FALSE(parent_timing.FirstEligibleToPaint().is_null());

  // Toggle paint elgibility to true.
  ChildDocument().OverrideIsInitialEmptyDocument();
  ChildDocument().View()->BeginLifecycleUpdates();
  ChildDocument().View()->MarkFirstEligibleToPaint();
  EXPECT_FALSE(ChildDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(child_timing.FirstEligibleToPaint().is_null());

  // Toggle paint elgibility to false.
  ChildDocument().View()->SetLifecycleUpdatesThrottledForTesting(true);
  ChildDocument().View()->MarkIneligibleToPaint();
  EXPECT_TRUE(ChildDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(child_timing.FirstEligibleToPaint().is_null());
}

TEST_F(LocalFrameViewTest, WillNotBlockCommitsForNonMainFrames) {
  SetBodyInnerHTML("<iframe><p>Hello</p></iframe>");

  GetDocument().SetDeferredCompositorCommitIsAllowed(true);
  ChildDocument().SetDeferredCompositorCommitIsAllowed(true);
  EXPECT_TRUE(GetDocument().View()->WillDoPaintHoldingForFCP());
  EXPECT_FALSE(ChildDocument().View()->WillDoPaintHoldingForFCP());
}

TEST_F(LocalFrameViewTest, IsUpdatingLifecycle) {
  SetBodyInnerHTML("<iframe srcdoc='Hello, world!'></iframe>>");
  EXPECT_FALSE(GetFrame().View()->IsUpdatingLifecycle());
  EXPECT_FALSE(ChildFrame().View()->IsUpdatingLifecycle());
  GetFrame().View()->SetTargetStateForTest(DocumentLifecycle::kPaintClean);
  EXPECT_TRUE(GetFrame().View()->IsUpdatingLifecycle());
  EXPECT_TRUE(ChildFrame().View()->IsUpdatingLifecycle());
  GetFrame().View()->SetTargetStateForTest(DocumentLifecycle::kUninitialized);
}

TEST_F(LocalFrameViewSimTest, PaintEligibilityNoSubframe) {
  SimRequest resource("https://example.com/", "text/html");

  LoadURL("https://example.com/");
  resource.Complete("<p>Hello</p>");

  PaintTiming& timing = PaintTiming::From(GetDocument());

  EXPECT_FALSE(GetDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(timing.FirstEligibleToPaint().is_null());

  Compositor().BeginFrame();

  EXPECT_FALSE(GetDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(timing.FirstEligibleToPaint().is_null());
}

TEST_F(LocalFrameViewSimTest, SameOriginPaintEligibility) {
  SimRequest resource("https://example.com/", "text/html");

  LoadURL("https://example.com/");
  resource.Complete(R"HTML(
      <iframe id=frame style="position:absolute;top:4000px;left:4000px">
        <p>Hello</p>
      </iframe>
    )HTML");

  auto* frame_element = To<HTMLIFrameElement>(GetElementById("frame"));
  auto* frame_document = frame_element->contentDocument();
  PaintTiming& frame_timing = PaintTiming::From(*frame_document);

  EXPECT_FALSE(GetDocument().View()->ShouldThrottleRenderingForTest());

  // Same origin frames are not throttled, but initially empty frame
  // are not eligible to paint.
  EXPECT_FALSE(frame_document->View()->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(frame_timing.FirstEligibleToPaint().is_null());

  Compositor().BeginFrame();

  EXPECT_FALSE(GetDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(frame_document->View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(frame_timing.FirstEligibleToPaint().is_null());
}

TEST_F(LocalFrameViewSimTest, CrossOriginPaintEligibility) {
  SimRequest resource("https://example.com/", "text/html");

  LoadURL("https://example.com/");
  resource.Complete(R"HTML(
      <iframe id=frame srcdoc ="<p>Hello</p>" sandbox
        style="position:absolute;top:4000px;left:4000px">
      </iframe>
    )HTML");

  auto* frame_element = To<HTMLIFrameElement>(GetElementById("frame"));
  auto* frame_document = frame_element->contentDocument();
  PaintTiming& frame_timing = PaintTiming::From(*frame_document);

  // We do one lifecycle update before throttling initially empty documents.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  // And another to mark ineligible for paint.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(GetDocument().View()->ShouldThrottleRenderingForTest());

  // Hidden cross origin frames are throttled.
  EXPECT_TRUE(frame_document->View()->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(frame_timing.FirstEligibleToPaint().is_null());

  Compositor().BeginFrame();

  EXPECT_FALSE(GetDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(frame_document->View()->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(frame_timing.FirstEligibleToPaint().is_null());
}

TEST_F(LocalFrameViewSimTest, NestedCrossOriginPaintEligibility) {
  // Create a document with doubly nested iframes.
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest frame_resource("https://example.com/iframe.html", "text/html");

  LoadURL("https://example.com/");
  main_resource.Complete("<iframe id=outer src=iframe.html></iframe>");
  frame_resource.Complete(R"HTML(
      <iframe id=inner srcdoc ="<p>Hello</p>" sandbox
        style="position:absolute;top:4000px;left:4000px">
      </iframe>
    )HTML");

  auto* outer_frame_element = To<HTMLIFrameElement>(GetElementById("outer"));
  auto* outer_frame_document = outer_frame_element->contentDocument();
  PaintTiming& outer_frame_timing = PaintTiming::From(*outer_frame_document);

  auto* inner_frame_element = To<HTMLIFrameElement>(
      outer_frame_document->getElementById(AtomicString("inner")));
  auto* inner_frame_document = inner_frame_element->contentDocument();
  PaintTiming& inner_frame_timing = PaintTiming::From(*inner_frame_document);

  // We do one lifecycle update before throttling initially empty documents.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  // And another to mark ineligible for paint.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(GetDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(outer_frame_document->View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(outer_frame_timing.FirstEligibleToPaint().is_null());
  EXPECT_TRUE(inner_frame_document->View()->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(inner_frame_timing.FirstEligibleToPaint().is_null());

  Compositor().BeginFrame();

  EXPECT_FALSE(GetDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(outer_frame_document->View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(outer_frame_timing.FirstEligibleToPaint().is_null());
  EXPECT_TRUE(inner_frame_document->View()->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(inner_frame_timing.FirstEligibleToPaint().is_null());
}

class LocalFrameViewRemoteParentSimTest : public LocalFrameViewSimTest {
 public:
  LocalFrameViewRemoteParentSimTest() {
    content::TestBlinkWebUnitTestSupport::SetThreadedAnimationEnabled(true);
  }
  void SetUp() override {
    LocalFrameViewSimTest::SetUp();
    InitializeRemote();
  }
};

TEST_F(LocalFrameViewRemoteParentSimTest, ThrottledLocalRootAnimationUpdate) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete("<div>Hello, world!</div>");
  Document* document = LocalFrameRoot().GetFrame()->GetDocument();

  // Emulate user-land script
  WebString source = WebString::FromAscii(R"JS(
    let div = document.querySelector('div');
    let kf = [ { transform: 'rotate(0)' }, { transform: 'rotate(180deg)' } ];
    let tm = { duration: 1000, iterations: Infinity };
    let an = div.animate(kf, tm);
  )JS");
  ClassicScript::CreateUnspecifiedScript(source)->RunScript(
      document->domWindow());
  Compositor().BeginFrame();
  // Emulate FrameWidget.UpdateRenderThrottlingStatusForSubFrame mojo message.
  // When the local root frame is throttled, cc animation update steps should
  // not run.
  document->View()->UpdateRenderThrottlingStatus(true, false, false, true);
  Compositor().BeginFrame();
}

class TestLifecycleObserver
    : public GarbageCollected<TestLifecycleObserver>,
      public LocalFrameView::LifecycleNotificationObserver {
 public:
  explicit TestLifecycleObserver(Document* document_to_check = nullptr)
      : document_to_check_(document_to_check) {}

  void WillStartLifecycleUpdate(const LocalFrameView&) override {
    ++will_start_lifecycle_count_;
  }
  void DidFinishLifecycleUpdate(const LocalFrameView&) override {
    ++did_finish_lifecycle_count_;
  }
  void DidFinishPostLifecycleSteps(const LocalFrameView& frame_view) override {
    ++did_finish_post_lifecycle_count_;
    notification_views_.push_back(&frame_view);
    notification_view_was_local_root_ = frame_view.GetFrame().IsLocalRoot();
    if (document_to_check_) {
      document_state_at_post_lifecycle_ =
          document_to_check_->Lifecycle().GetState();
    }
  }

  int will_start_lifecycle_count() const { return will_start_lifecycle_count_; }
  int did_finish_lifecycle_count() const { return did_finish_lifecycle_count_; }
  int did_finish_post_lifecycle_count() const {
    return did_finish_post_lifecycle_count_;
  }
  bool notification_view_was_local_root() const {
    return notification_view_was_local_root_;
  }
  DocumentLifecycle::LifecycleState document_state_at_post_lifecycle() const {
    return document_state_at_post_lifecycle_;
  }

  const HeapVector<Member<const LocalFrameView>>& notification_views() const {
    return notification_views_;
  }

  // GC functions.
  void Trace(Visitor* visitor) const override {
    visitor->Trace(notification_views_);
    visitor->Trace(document_to_check_);
  }

 private:
  HeapVector<Member<const LocalFrameView>> notification_views_;
  Member<Document> document_to_check_;
  int will_start_lifecycle_count_ = 0;
  int did_finish_lifecycle_count_ = 0;
  int did_finish_post_lifecycle_count_ = 0;
  bool notification_view_was_local_root_ = false;
  DocumentLifecycle::LifecycleState document_state_at_post_lifecycle_ =
      DocumentLifecycle::kUninitialized;
};

class RequeueingPostLifecycleObserver
    : public GarbageCollected<RequeueingPostLifecycleObserver>,
      public LocalFrameView::LifecycleNotificationObserver {
 public:
  explicit RequeueingPostLifecycleObserver(
      LocalFrameView& target_view,
      LocalFrameView::LifecycleNotificationObserver* target_observer = nullptr,
      bool one_shot = true)
      : target_view_(target_view),
        target_observer_(target_observer),
        one_shot_(one_shot) {}

  void DidFinishPostLifecycleSteps(const LocalFrameView&) override {
    ++notification_count_;
    if (notification_count_ == 1) {
      // Register only once so tests can check which update delivers the
      // request.
      auto* observer = target_observer_ ? target_observer_.Get() : this;
      if (one_shot_) {
        target_view_->RequestOneShotPostLifecycleNotification(observer);
      } else {
        target_view_->RegisterForLifecycleNotifications(observer);
      }
    }
  }

  int notification_count() const { return notification_count_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(target_view_);
    visitor->Trace(target_observer_);
  }

 private:
  Member<LocalFrameView> target_view_;
  Member<LocalFrameView::LifecycleNotificationObserver> target_observer_;
  const bool one_shot_;
  int notification_count_ = 0;
};

class CancellingPostLifecycleObserver
    : public GarbageCollected<CancellingPostLifecycleObserver>,
      public LocalFrameView::LifecycleNotificationObserver {
 public:
  explicit CancellingPostLifecycleObserver(
      LocalFrameView::LifecycleNotificationObserver* observer)
      : observer_(observer) {}

  void DidFinishPostLifecycleSteps(const LocalFrameView& frame_view) override {
    auto* view = frame_view.GetFrame().View();
    view->UnregisterFromLifecycleNotifications(observer_);
    view->CancelOneShotPostLifecycleNotification(observer_);
  }

  void Trace(Visitor* visitor) const override { visitor->Trace(observer_); }

 private:
  Member<LocalFrameView::LifecycleNotificationObserver> observer_;
};

TEST_F(LocalFrameViewTest, LifecycleNotificationsOnlyOnFullLifecycle) {
  SetBodyInnerHTML("<div></div>");
  auto* frame_view = GetDocument().View();

  auto* observer = MakeGarbageCollected<TestLifecycleObserver>();
  frame_view->RegisterForLifecycleNotifications(observer);

  EXPECT_EQ(observer->will_start_lifecycle_count(), 0);
  EXPECT_EQ(observer->did_finish_lifecycle_count(), 0);

  frame_view->UpdateAllLifecyclePhasesExceptPaint(DocumentUpdateReason::kTest);
  EXPECT_EQ(observer->will_start_lifecycle_count(), 0);
  EXPECT_EQ(observer->did_finish_lifecycle_count(), 0);

  frame_view->UpdateLifecyclePhasesForPrinting();
  EXPECT_EQ(observer->will_start_lifecycle_count(), 0);
  EXPECT_EQ(observer->did_finish_lifecycle_count(), 0);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->will_start_lifecycle_count(), 1);
  EXPECT_EQ(observer->did_finish_lifecycle_count(), 1);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->will_start_lifecycle_count(), 2);
  EXPECT_EQ(observer->did_finish_lifecycle_count(), 2);

  frame_view->UnregisterFromLifecycleNotifications(observer);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->will_start_lifecycle_count(), 2);
  EXPECT_EQ(observer->did_finish_lifecycle_count(), 2);
}

TEST_F(LocalFrameViewTest, OneShotPostLifecycleNotificationRunsOnce) {
  SetBodyInnerHTML("<div></div>");
  auto* local_root = GetDocument().View();
  auto* observer = MakeGarbageCollected<TestLifecycleObserver>();

  local_root->RequestOneShotPostLifecycleNotification(observer);
  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 0);

  local_root->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 1);
  EXPECT_TRUE(observer->notification_view_was_local_root());

  // A one-shot registration is consumed by the first drain.
  local_root->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 1);
}

TEST_F(LocalFrameViewTest,
       ForcedPrePaintDoesNotRunOneShotPostLifecycleNotification) {
  SetBodyInnerHTML("<div></div>");
  auto* local_root = GetDocument().View();
  auto* observer = MakeGarbageCollected<TestLifecycleObserver>();

  local_root->RequestOneShotPostLifecycleNotification(observer);
  local_root->UpdateAllLifecyclePhasesExceptPaint(DocumentUpdateReason::kTest);

  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 0);
  local_root->CancelOneShotPostLifecycleNotification(observer);
}

TEST_F(LocalFrameViewTest, OneShotPostLifecycleNotificationOnThrottledChild) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML("<div>child</div>");
  auto* local_root = GetDocument().View();
  auto* child_view = ChildDocument().View();
  local_root->UpdateAllLifecyclePhasesForTest();

  auto* observer =
      MakeGarbageCollected<TestLifecycleObserver>(&ChildDocument());
  child_view->RequestOneShotPostLifecycleNotification(
      observer,
      LocalFrameView::PostLifecycleNotificationBehavior::kFireWhenThrottled);

  // Prepare the child for intersection observations even though it is
  // throttled.
  child_view->SetLifecycleUpdatesThrottledForTesting();
  child_view->SetIntersectionObservationState(LocalFrameView::kRequired);
  local_root->UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 1);
  EXPECT_EQ(observer->notification_views()[0], child_view);
  EXPECT_GE(observer->document_state_at_post_lifecycle(),
            DocumentLifecycle::kPrePaintClean);
  EXPECT_TRUE(child_view->ShouldThrottleRenderingForTest());

  child_view->SetLifecycleUpdatesThrottledForTesting(false);
}

TEST_F(LocalFrameViewRemoteParentSimTest,
       ThrottledLocalRootRunsOneShotPostLifecycleNotification) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete("<div>content</div>");
  auto* local_root = LocalFrameRoot().GetFrame()->GetDocument()->View();
  local_root->UpdateAllLifecyclePhasesForTest();

  auto* observer = MakeGarbageCollected<TestLifecycleObserver>();
  local_root->RequestOneShotPostLifecycleNotification(
      observer,
      LocalFrameView::PostLifecycleNotificationBehavior::kFireWhenThrottled);
  local_root->SetLifecycleUpdatesThrottledForTesting();
  local_root->SetIntersectionObservationState(LocalFrameView::kRequired);

  // The explicit policy allows delivery even though the frame is throttled
  // when post-lifecycle notifications run.
  local_root->ScheduleAnimation();
  Compositor().BeginFrame();

  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 1);
  EXPECT_TRUE(observer->notification_view_was_local_root());
  EXPECT_TRUE(local_root->ShouldThrottleRenderingForTest());

  local_root->SetLifecycleUpdatesThrottledForTesting(false);
}

TEST_F(LocalFrameViewTest, OneShotPostLifecycleNotificationDeduplicates) {
  SetBodyInnerHTML("<div></div>");
  auto* local_root = GetDocument().View();
  auto* observer = MakeGarbageCollected<TestLifecycleObserver>();

  local_root->RequestOneShotPostLifecycleNotification(observer);
  local_root->RequestOneShotPostLifecycleNotification(observer);
  local_root->UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 1);
}

TEST_F(LocalFrameViewTest, OneShotPostLifecycleNotificationCanBeCancelled) {
  SetBodyInnerHTML("<div></div>");
  auto* local_root = GetDocument().View();
  auto* observer = MakeGarbageCollected<TestLifecycleObserver>();

  local_root->RequestOneShotPostLifecycleNotification(observer);
  local_root->CancelOneShotPostLifecycleNotification(observer);
  local_root->UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 0);
}

TEST_F(LocalFrameViewTest,
       OneShotPostLifecycleNotificationRequeuesForNextUpdate) {
  SetBodyInnerHTML("<div></div>");
  auto* local_root = GetDocument().View();
  auto* observer =
      MakeGarbageCollected<RequeueingPostLifecycleObserver>(*local_root);

  local_root->RequestOneShotPostLifecycleNotification(observer);
  local_root->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->notification_count(), 1);

  local_root->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->notification_count(), 2);

  local_root->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->notification_count(), 2);
}

TEST_F(LocalFrameViewTest,
       PersistentAndOneShotPostLifecycleNotificationsAreIndependent) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML("<div>child</div>");
  auto* local_root = GetDocument().View();
  auto* child_view = ChildDocument().View();
  auto* observer = MakeGarbageCollected<TestLifecycleObserver>();

  local_root->RegisterForLifecycleNotifications(observer);
  child_view->RegisterForLifecycleNotifications(observer);
  local_root->RequestOneShotPostLifecycleNotification(observer);
  local_root->UpdateAllLifecyclePhasesForTest();

  // Each persistent registration and the one-shot registration notify once.
  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 3);

  local_root->UnregisterFromLifecycleNotifications(observer);
  child_view->UnregisterFromLifecycleNotifications(observer);
  local_root->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 3);
}

TEST_F(LocalFrameViewTest, PostLifecycleNotificationsRunTogetherPerFrame) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML("<div>child</div>");
  auto* root_view = GetDocument().View();
  auto* child_view = ChildDocument().View();
  auto* observer = MakeGarbageCollected<TestLifecycleObserver>();

  root_view->RegisterForLifecycleNotifications(observer);
  child_view->RegisterForLifecycleNotifications(observer);
  root_view->RequestOneShotPostLifecycleNotification(observer);
  root_view->UpdateAllLifecyclePhasesForTest();

  // Finish both notifications for the parent before visiting the child.
  ASSERT_EQ(observer->notification_views().size(), 3u);
  EXPECT_EQ(observer->notification_views()[0], root_view);
  EXPECT_EQ(observer->notification_views()[1], root_view);
  EXPECT_EQ(observer->notification_views()[2], child_view);
}

TEST_F(LocalFrameViewTest, PostLifecycleNotificationThrottlePolicies) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML("<div>child</div>");
  auto* root_view = GetDocument().View();
  auto* child_view = ChildDocument().View();
  root_view->UpdateAllLifecyclePhasesForTest();

  using Behavior = LocalFrameView::PostLifecycleNotificationBehavior;
  auto* persistent_suppress = MakeGarbageCollected<TestLifecycleObserver>();
  auto* persistent_fire = MakeGarbageCollected<TestLifecycleObserver>();
  auto* one_shot_suppress = MakeGarbageCollected<TestLifecycleObserver>();
  auto* one_shot_fire = MakeGarbageCollected<TestLifecycleObserver>();
  child_view->RegisterForLifecycleNotifications(persistent_suppress);
  child_view->RegisterForLifecycleNotifications(persistent_fire,
                                                Behavior::kFireWhenThrottled);
  child_view->RequestOneShotPostLifecycleNotification(
      one_shot_suppress, Behavior::kSuppressWhenThrottled);
  child_view->RequestOneShotPostLifecycleNotification(
      one_shot_fire, Behavior::kFireWhenThrottled);

  child_view->SetLifecycleUpdatesThrottledForTesting();
  root_view->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(persistent_suppress->did_finish_post_lifecycle_count(), 0);
  EXPECT_EQ(persistent_fire->did_finish_post_lifecycle_count(), 1);
  EXPECT_EQ(one_shot_suppress->did_finish_post_lifecycle_count(), 0);
  EXPECT_EQ(one_shot_fire->did_finish_post_lifecycle_count(), 1);
  // Opting in to post-lifecycle delivery does not opt in to earlier phases.
  EXPECT_EQ(persistent_fire->will_start_lifecycle_count(), 0);
  EXPECT_EQ(persistent_fire->did_finish_lifecycle_count(), 0);

  child_view->SetLifecycleUpdatesThrottledForTesting(false);
  root_view->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(persistent_suppress->did_finish_post_lifecycle_count(), 1);
  EXPECT_EQ(persistent_fire->did_finish_post_lifecycle_count(), 2);
  // Suppression keeps the request pending until delivery is allowed.
  EXPECT_EQ(one_shot_suppress->did_finish_post_lifecycle_count(), 1);
  EXPECT_EQ(one_shot_fire->did_finish_post_lifecycle_count(), 1);

  root_view->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(persistent_suppress->did_finish_post_lifecycle_count(), 2);
  EXPECT_EQ(persistent_fire->did_finish_post_lifecycle_count(), 3);
  EXPECT_EQ(one_shot_suppress->did_finish_post_lifecycle_count(), 1);
  EXPECT_EQ(one_shot_fire->did_finish_post_lifecycle_count(), 1);
}

TEST_F(LocalFrameViewTest, PostLifecycleNotificationUsesPropagatedThrottling) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML("<div>child</div>");
  auto* root_view = GetDocument().View();
  auto* child_view = ChildDocument().View();
  root_view->UpdateAllLifecyclePhasesForTest();

  auto* suppressed_observer = MakeGarbageCollected<TestLifecycleObserver>();
  auto* firing_observer = MakeGarbageCollected<TestLifecycleObserver>();
  child_view->RequestOneShotPostLifecycleNotification(suppressed_observer);
  child_view->RequestOneShotPostLifecycleNotification(
      firing_observer,
      LocalFrameView::PostLifecycleNotificationBehavior::kFireWhenThrottled);

  // Propagation marks the child as throttled even though it is visible itself.
  root_view->SetLifecycleUpdatesThrottledForTesting();
  root_view->UpdateRenderThrottlingStatus(false, false, false, true);
  EXPECT_TRUE(child_view->IsSubtreeThrottled());
  EXPECT_TRUE(child_view->ShouldThrottleRenderingForTest());
  root_view->RunPostLifecycleSteps();
  EXPECT_EQ(suppressed_observer->did_finish_post_lifecycle_count(), 0);
  EXPECT_EQ(firing_observer->did_finish_post_lifecycle_count(), 1);

  root_view->SetLifecycleUpdatesThrottledForTesting(false);
  root_view->UpdateRenderThrottlingStatus(false, false, false, true);
  EXPECT_FALSE(child_view->IsSubtreeThrottled());
  root_view->RunPostLifecycleSteps();
  EXPECT_EQ(suppressed_observer->did_finish_post_lifecycle_count(), 1);
  EXPECT_EQ(firing_observer->did_finish_post_lifecycle_count(), 1);
}

TEST_F(LocalFrameViewTest, CallbackCanCancelThrottledPostLifecycleRequests) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML("<div>child</div>");
  auto* root_view = GetDocument().View();
  auto* child_view = ChildDocument().View();
  root_view->UpdateAllLifecyclePhasesForTest();

  auto* observer = MakeGarbageCollected<TestLifecycleObserver>();
  child_view->RegisterForLifecycleNotifications(observer);
  child_view->RequestOneShotPostLifecycleNotification(observer);
  auto* cancelling_observer =
      MakeGarbageCollected<CancellingPostLifecycleObserver>(observer);
  child_view->RegisterForLifecycleNotifications(
      cancelling_observer,
      LocalFrameView::PostLifecycleNotificationBehavior::kFireWhenThrottled);

  // Neither request can be delivered yet. A callback that runs while throttled
  // should be able to cancel both, so neither fires when the frame is visible.
  child_view->SetLifecycleUpdatesThrottledForTesting();
  root_view->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 0);
  child_view->UnregisterFromLifecycleNotifications(cancelling_observer);

  child_view->SetLifecycleUpdatesThrottledForTesting(false);
  root_view->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 0);
}

TEST_F(LocalFrameViewTest, RootCallbackQueuesChildForCurrentPostLifecycle) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML("<div>child</div>");
  auto* root_view = GetDocument().View();
  auto* child_view = ChildDocument().View();

  for (bool one_shot : {false, true}) {
    SCOPED_TRACE(one_shot);
    auto* child_observer = MakeGarbageCollected<TestLifecycleObserver>();
    auto* root_observer = MakeGarbageCollected<RequeueingPostLifecycleObserver>(
        *child_view, child_observer, one_shot);
    root_view->RegisterForLifecycleNotifications(root_observer);

    // Both kinds of observer run in this update because we have not visited
    // the child yet when the parent registers them.
    root_view->UpdateAllLifecyclePhasesForTest();
    ASSERT_EQ(child_observer->did_finish_post_lifecycle_count(), 1);
    EXPECT_EQ(child_observer->notification_views()[0], child_view);

    root_view->UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(child_observer->did_finish_post_lifecycle_count(),
              one_shot ? 1 : 2);
    root_view->UnregisterFromLifecycleNotifications(root_observer);
    child_view->UnregisterFromLifecycleNotifications(child_observer);
  }
}

TEST_F(LocalFrameViewTest, CallbackQueuesSameFrameForNextPostLifecycle) {
  SetBodyInnerHTML("<div></div>");
  auto* view = GetDocument().View();

  for (bool one_shot : {false, true}) {
    SCOPED_TRACE(one_shot);
    auto* observer = MakeGarbageCollected<TestLifecycleObserver>();
    auto* registering_observer =
        MakeGarbageCollected<RequeueingPostLifecycleObserver>(*view, observer,
                                                              one_shot);
    view->RegisterForLifecycleNotifications(registering_observer);

    // Both kinds wait because this frame is already delivering its callbacks.
    view->UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 0);
    view->UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(observer->did_finish_post_lifecycle_count(), 1);
    view->UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(observer->did_finish_post_lifecycle_count(), one_shot ? 1 : 2);
    view->UnregisterFromLifecycleNotifications(registering_observer);
    view->UnregisterFromLifecycleNotifications(observer);
  }
}

TEST_F(LocalFrameViewTest, ChildCallbackQueuesRootForNextPostLifecycle) {
  SetBodyInnerHTML("<iframe></iframe>");
  SetChildFrameHTML("<div>child</div>");
  auto* root_view = GetDocument().View();
  auto* child_view = ChildDocument().View();
  auto* root_observer = MakeGarbageCollected<TestLifecycleObserver>();
  auto* child_observer = MakeGarbageCollected<RequeueingPostLifecycleObserver>(
      *root_view, root_observer);
  child_view->RequestOneShotPostLifecycleNotification(child_observer);

  // The child queues work for its parent after the parent was already visited.
  // That request must run on the next post-lifecycle pass.
  root_view->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(child_observer->notification_count(), 1);
  EXPECT_EQ(root_observer->did_finish_post_lifecycle_count(), 0);

  root_view->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(root_observer->did_finish_post_lifecycle_count(), 1);
  EXPECT_EQ(root_observer->notification_views()[0], root_view);

  root_view->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(root_observer->did_finish_post_lifecycle_count(), 1);
}

TEST_F(LocalFrameViewTest, StartOfLifecycleTaskRunsOnFullLifecycle) {
  SetBodyInnerHTML("<div></div>");
  auto* frame_view = GetDocument().View();

  struct TestCallback {
    void Increment() { ++calls; }
    int calls = 0;
  };

  TestCallback callback;

  frame_view->EnqueueStartOfLifecycleTask(
      BindOnce(&TestCallback::Increment, Unretained(&callback)));
  EXPECT_EQ(callback.calls, 0);

  frame_view->UpdateAllLifecyclePhasesExceptPaint(DocumentUpdateReason::kTest);
  EXPECT_EQ(callback.calls, 0);

  frame_view->UpdateLifecyclePhasesForPrinting();
  EXPECT_EQ(callback.calls, 0);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(callback.calls, 1);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(callback.calls, 1);
}

TEST_F(LocalFrameViewTest, DarkModeDocumentBackground) {
  auto* frame_view = GetDocument().View();
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kBackgroundColor, "white");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(frame_view->DocumentBackgroundColor(), Color::kWhite);

  // Document background is inverted by the dark mode filter.
  GetDocument().GetSettings()->SetForceDarkModeEnabled(true);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(frame_view->DocumentBackgroundColor(), Color(18, 18, 18));

  // Using color adjust background for base color in forced dark.
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kBackgroundColor, "transparent");
  UpdateAllLifecyclePhasesForTest();
  frame_view->SetBaseBackgroundColor(Color(255, 0, 0));
  EXPECT_EQ(frame_view->DocumentBackgroundColor(), Color(18, 18, 18));
}

TEST_F(LocalFrameViewTest,
       AdjustMediaTypeForPrintingRestoresMediaTypeCorrectly) {
  auto* frame_view = GetDocument().View();
  frame_view->SetMediaType(media_type_names::kScreen);
  GetDocument().GetSettings()->SetMediaTypeOverride("print");
  frame_view->AdjustMediaTypeForPrinting(true);
  frame_view->AdjustMediaTypeForPrinting(false);
  GetDocument().GetSettings()->SetMediaTypeOverride(g_null_atom);
  EXPECT_EQ(frame_view->MediaType(), "screen");
}

// Test fixture that disables kStopDeferringCommitsInCompositeForTest so that
// paint holding state can be observed through BeginFrame in tests.
class PaintHoldingSimTest : public SimTest {
 public:
  PaintHoldingSimTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{blink::features::kPaintHolding},
        /*disabled_features=*/{
            ::features::kStopDeferringCommitsInCompositeForTest});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that a page not firing FCP (no text/images) releases paint
// holding after First Paint when parsing is complete.
TEST_F(PaintHoldingSimTest, ReleasedForBgColorOnlyPage) {
  SimRequest resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  resource.Complete(R"HTML(
    <div style="width:100px;height:100px;background-color:red"></div>
  )HTML");

  // Paint holding should be active after parsing is complete but before FP.
  PaintTiming& timing = PaintTiming::From(GetDocument());
  ASSERT_TRUE(GetDocument().HasFinishedParsing());
  ASSERT_TRUE(timing.FirstPaintRendered().is_null());
  EXPECT_TRUE(Compositor().LayerTreeHost()->IsDeferringCommits());

  // Trigger a paint frame — FP fires, FCP does not.
  Compositor().BeginFrame();
  ASSERT_TRUE(
      timing.FirstContentfulPaintRenderedButNotPresentedAsMonotonicTime()
          .is_null());

  // Paint holding released after FP fires.
  ASSERT_FALSE(timing.FirstPaintRendered().is_null());
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());
}

// Tests that an empty page releases paint holding once parsing is complete,
// even when it has no first paint or first contentful paint.
TEST_F(PaintHoldingSimTest, ReleasedForEmptyPageAfterParsing) {
  SimRequest resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  resource.Complete(R"HTML(
    <body></body>
  )HTML");

  PaintTiming& timing = PaintTiming::From(GetDocument());
  ASSERT_TRUE(GetDocument().HasFinishedParsing());
  ASSERT_TRUE(timing.FirstPaintRendered().is_null());
  ASSERT_TRUE(
      timing.FirstContentfulPaintRenderedButNotPresentedAsMonotonicTime()
          .is_null());
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());
}

TEST_F(PaintHoldingSimTest, ReleasedForEmptyFramesetAfterParsing) {
  SimRequest resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  resource.Complete(R"HTML(
    <frameset></frameset>
  )HTML");

  PaintTiming& timing = PaintTiming::From(GetDocument());
  ASSERT_TRUE(GetDocument().HasFinishedParsing());
  ASSERT_TRUE(timing.FirstPaintRendered().is_null());
  ASSERT_TRUE(
      timing.FirstContentfulPaintRenderedButNotPresentedAsMonotonicTime()
          .is_null());
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());
}

TEST_F(PaintHoldingSimTest, ReleasedForFrameOnlyPageAfterParsing) {
  SimRequest resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  resource.Complete(R"HTML(
    <iframe></iframe>
  )HTML");

  PaintTiming& timing = PaintTiming::From(GetDocument());
  ASSERT_TRUE(GetDocument().HasFinishedParsing());
  ASSERT_TRUE(timing.FirstPaintRendered().is_null());
  ASSERT_TRUE(
      timing.FirstContentfulPaintRenderedButNotPresentedAsMonotonicTime()
          .is_null());
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());
}

// Tests that a page not firing FCP (no text/images) doesn't release paint
// holding after First Paint when parsing is still in progress. Verifies that
// FinishedParsing is required.
TEST_F(PaintHoldingSimTest, NotReleasedBeforeParsingComplete) {
  SimRequest resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  resource.Write(R"HTML(
    <!DOCTYPE html>
    <div style="width:100px;height:100px;background-color:green"></div>
  )HTML");

  // Parsing is not complete, FP is not fired, and paint holding is active.
  ASSERT_TRUE(Compositor().LayerTreeHost()->IsDeferringCommits());
  PaintTiming& timing = PaintTiming::From(GetDocument());
  ASSERT_TRUE(timing.FirstPaintRendered().is_null());
  ASSERT_FALSE(GetDocument().HasFinishedParsing());

  // BeginFrame triggers FP but parsing is incomplete — paint holding stays.
  Compositor().BeginFrame();
  ASSERT_FALSE(timing.FirstPaintRendered().is_null());
  ASSERT_FALSE(GetDocument().HasFinishedParsing());
  EXPECT_TRUE(Compositor().LayerTreeHost()->IsDeferringCommits());

  // Complete parsing, paint holding released.
  resource.Complete("");
  ASSERT_TRUE(GetDocument().HasFinishedParsing());
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());
}

// Tests that paint holding is released by FCP for pages with text content, not
// by FP.
TEST_F(PaintHoldingSimTest, ReleasedByFCPNotFP) {
  SimRequest resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  // Write a background-color-only div (no text yet).
  resource.Write(R"HTML(
    <div style="width:100px;height:100px;background-color:red"></div>
  )HTML");

  // Parsing is not complete, FP is not fired, and paint holding is active.
  ASSERT_TRUE(Compositor().LayerTreeHost()->IsDeferringCommits());
  PaintTiming& timing = PaintTiming::From(GetDocument());
  ASSERT_TRUE(timing.FirstPaintRendered().is_null());
  ASSERT_FALSE(GetDocument().HasFinishedParsing());

  // First frame — FP fires (background painted), FCP does not (no text).
  Compositor().BeginFrame();
  ASSERT_FALSE(timing.FirstPaintRendered().is_null());
  ASSERT_TRUE(
      timing.FirstContentfulPaintRenderedButNotPresentedAsMonotonicTime()
          .is_null());

  // FP alone does not release paint holding.
  EXPECT_TRUE(Compositor().LayerTreeHost()->IsDeferringCommits());

  // Now write text content.
  resource.Write("<p>Hello World</p>");
  // Parsing is not complete.
  ASSERT_FALSE(GetDocument().HasFinishedParsing());

  // Second frame — FCP fires (text painted).
  Compositor().BeginFrame();

  ASSERT_FALSE(
      timing.FirstContentfulPaintRenderedButNotPresentedAsMonotonicTime()
          .is_null());
  // Parsing is not complete yet, but FCP should release paint holding.
  ASSERT_FALSE(GetDocument().HasFinishedParsing());

  // Paint holding released by FCP.
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());

  resource.Complete("");
}

// Tests that paint holding is not engaged by a later BeginLifecycleUpdates()
// call when a view transition was active at the first one, since the
// transition owned the first render.
TEST_F(PaintHoldingSimTest, NotEngagedAfterViewTransitionSkippedFirstRender) {
  SimRequest resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");

  // The parser-blocking head script starts a document view transition before
  // the body is inserted, so the transition is active when
  // Document::WillInsertBody() begins lifecycle updates for the first time.
  resource.Write(R"HTML(
    <!DOCTYPE html>
    <script>window.vt = document.startViewTransition();</script>
    <p>Hello World</p>
  )HTML");

  ASSERT_FALSE(GetDocument().HasFinishedParsing());
  ASSERT_TRUE(GetDocument().RenderingHasBegun());
  ViewTransition* transition =
      ViewTransitionUtils::GetTransition(GetDocument());
  ASSERT_TRUE(transition);
  // Paint holding is skipped at first render because of the transition.
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());

  // Finish the transition.
  transition->SkipTransition(ViewTransition::PromiseResponse::kRejectAbort,
                             ViewTransitionSkipReason::kUserSkipped);
  ASSERT_FALSE(ViewTransitionUtils::GetTransition(GetDocument()));

  // Produce a frame so that FCP happens, as it does in the real-world case.
  Compositor().BeginFrame();
  PaintTiming& timing = PaintTiming::From(GetDocument());
  ASSERT_FALSE(
      timing.FirstContentfulPaintRenderedButNotPresentedAsMonotonicTime()
          .is_null());
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());

  // Finishing parsing calls BeginLifecycleUpdates() again. This must not
  // start paint holding now that the transition is gone.
  resource.Complete("");
  ASSERT_TRUE(GetDocument().HasFinishedParsing());
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());

  // Neither must a late render-blocking resource unblock, e.g. the
  // RenderBlockingResourceManager font preload timers.
  GetDocument().RenderBlockingResourceUnblocked();
  EXPECT_FALSE(Compositor().LayerTreeHost()->IsDeferringCommits());
}

class ResizableLocalFrameViewTest : public testing::Test {
 public:
  void SetUp() override { web_view_helper_.Initialize(); }

  void TearDown() override { web_view_helper_.Reset(); }

  Document& GetDocument() {
    return *static_cast<Document*>(
        web_view_helper_.LocalMainFrame()->GetDocument());
  }

  void UpdateAllLifecyclePhasesForTest() {
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  }

  void SetHtmlInnerHTML(const char* content) {
    GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
        String::FromUtf8(content));
    UpdateAllLifecyclePhasesForTest();
  }

  void Resize(const gfx::Size& size) { web_view_helper_.Resize(size); }

  void Focus() {
    web_view_helper_.GetWebView()->MainFrameWidget()->SetFocus(true);
  }

 private:
  test::TaskEnvironment task_environment_;
  frame_test_helpers::WebViewHelper web_view_helper_;
};

TEST_F(ResizableLocalFrameViewTest, FocusedElementStaysOnResizeWithCQ) {
  Resize(gfx::Size(640, 480));
  Focus();
  test::RunPendingTasks();

  UpdateAllLifecyclePhasesForTest();
  SetHtmlInnerHTML(R"HTML(
    <style>
      #fixed {
        position: fixed;
        top: 0;
        left: 0;
        width: 10px;
        height: 10px;
        background: blue;
      }
      #container {
        container-type: size;
      }
      @container (max-width: 630px) {
        input {
          background: blue;
        }
      }
    </style>
    <div id=fixed></div>
    <div id=container>
      <input id=input type=text></input>
    </div>
  )HTML");

  auto* element = GetDocument().getElementById(AtomicString("input"));
  ASSERT_TRUE(element);

  element->Focus();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element, GetDocument().FocusedElement());

  Resize(gfx::Size(600, 480));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element, GetDocument().FocusedElement());
}

class PrerenderLocalFrameViewTest : public base::test::WithFeatureOverride,
                                    public SimTest {
 public:
  PrerenderLocalFrameViewTest()
      : base::test::WithFeatureOverride(
            features::kPrerender2EarlyDocumentLifecycleUpdate) {}
};

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(PrerenderLocalFrameViewTest);

TEST_P(PrerenderLocalFrameViewTest, DryRunPaintBeforePrerenderActivation) {
  InitializePrerenderPageRoot();
  ASSERT_TRUE(GetDocument().IsPrerendering());
  SimRequest resource("https://example.test", "text/html");
  LoadURL("https://example.test");
  resource.Complete(R"(
    <body>
    This is a prerendering page.
    </body>
  )");
  PaintControllerPersistentData& pd =
      GetDocument().View()->GetPaintControllerPersistentDataForTesting();

  if (base::FeatureList::IsEnabled(
          features::kPrerender2EarlyDocumentLifecycleUpdate)) {
    EXPECT_EQ(DocumentLifecycle::kPaintClean,
              GetDocument().Lifecycle().GetState());
    EXPECT_FALSE(GetPage().GetVisualViewport().NeedsPaintPropertyUpdate());
    EXPECT_EQ(1u, pd.GetPaintChunks().size());
  } else {
    EXPECT_EQ(DocumentLifecycle::kLayoutClean,
              GetDocument().Lifecycle().GetState());
    EXPECT_TRUE(GetPage().GetVisualViewport().NeedsPaintPropertyUpdate());
  }
}

class LocalFrameViewPresentationTimeTest : public SimTest {
 public:
  void SetUp() override {
    SimTest::SetUp();
    WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  }
};

TEST_F(LocalFrameViewPresentationTimeTest,
       SameDocumentNavigationPresentationTime) {
  const char kHistogramName[] =
      "Navigation.MainframeSameDocumentNavigationCommitToPresentFirstFrame";

  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete("<div id='a' style='color: blue'>A</div>");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  base::HistogramTester histogram_tester;

  // 1. Simulate a same-document navigation.
  LocalFrame* frame = GetDocument().GetFrame();
  DocumentLoader* loader = frame->Loader().GetDocumentLoader();
  loader->CommitSameDocumentNavigation(
      KURL("https://example.com/test.html#foo"), WebFrameLoadType::kStandard,
      nullptr, ClientRedirectPolicy::kNotClientRedirect,
      false /* has_transient_user_activation */, /*initiator_origin=*/nullptr,
      /*is_synchronously_committed=*/false, /*source_element=*/nullptr,
      mojom::blink::TriggeringEventInfo::kNotFromEvent,
      /*is_browser_initiated=*/false,
      /*has_ua_visual_transition,=*/false,
      /*soft_navigation_heuristics_task_id=*/std::nullopt,
      /*should_skip_screenshot=*/false);

  // 2. Verify that the UMA is not recorded yet.
  histogram_tester.ExpectTotalCount(kHistogramName, 0);

  // 3. Trigger a compositing step.
  Compositor().BeginFrame();

  // 4. Verify that the UMA is recorded once.
  histogram_tester.ExpectTotalCount(kHistogramName, 1);

  // 5. Simulate 100 more same-document navigations.
  for (int i = 0; i < 100; ++i) {
    loader->CommitSameDocumentNavigation(
        KURL(Format("https://example.com/test.html#bar{}", i)),
        WebFrameLoadType::kStandard, nullptr,
        ClientRedirectPolicy::kNotClientRedirect,
        false /* has_transient_user_activation */, /*initiator_origin=*/nullptr,
        /*is_synchronously_committed=*/false, /*source_element=*/nullptr,
        mojom::blink::TriggeringEventInfo::kNotFromEvent,
        /*is_browser_initiated=*/false,
        /*has_ua_visual_transition,=*/false,
        /*soft_navigation_heuristics_task_id=*/std::nullopt,
        /*should_skip_screenshot=*/false);
  }

  Compositor().BeginFrame();

  // 6. Verify that we only record one more histogram.
  histogram_tester.ExpectTotalCount(kHistogramName, 2);
}

TEST_F(LocalFrameViewSimTest, ResizeObserverErrorMutatesAncestorFrame) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  main_resource.Complete(R"HTML(
    <iframe srcdoc="
      <div id='target' style='width: 10px'></div>
      <script>
        window.onerror = () => {
          // Mutate style in the ancestor frame when the ResizeObserver loop
          // limit error fires, while leaving this child frame clean.
          parent.document.body.style.width = '200px';
        };
        new ResizeObserver(() => {
          target.style.width = '20px';
        }).observe(target);
      </script>
    "></iframe>
  )HTML");
  test::RunPendingTasks();
  Compositor().BeginFrame();
  EXPECT_EQ(GetDocument().Lifecycle().GetState(),
            DocumentLifecycle::kPaintClean);
}

TEST_F(LocalFrameViewSimTest, ResizeObserverErrorMutatesAncestorFrameLayout) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  main_resource.Complete(R"HTML(
    <div id="text">hello</div>
    <iframe srcdoc="
      <div id='target' style='width: 10px'></div>
      <script>
        window.onerror = () => {
          // Mutate text data in the ancestor frame (dirties layout without
          // lowering DocumentLifecycle state below kPrePaintClean).
          parent.document.getElementById('text').firstChild.data = 'world';
        };
        new ResizeObserver(() => {
          target.style.width = '20px';
        }).observe(target);
      </script>
    "></iframe>
  )HTML");
  test::RunPendingTasks();
  Compositor().BeginFrame();
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());
}

TEST_F(LocalFrameViewSimTest, ResizeObserverErrorMutatesScrollOffset) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  main_resource.Complete(R"HTML(
    <div id="scroller" style="height: 100px; overflow: scroll;">
      <div style="height: 500px;"></div>
    </div>
    <script>
      window.onerror = () => {
        scroller.scrollTop = 50;
      };
      new ResizeObserver(() => {
        scroller.style.width = '20px';
      }).observe(scroller);
    </script>
  )HTML");
  test::RunPendingTasks();
  Compositor().BeginFrame();
  EXPECT_FALSE(
      GetDocument().GetLayoutView()->DescendantNeedsPaintPropertyUpdate());
}

TEST_F(LocalFrameViewSimTest, ResizeObserverDisallowsThrottlingForScriptOnly) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  SimRequest throttled_resource("https://example.com/throttled.html",
                                "text/html");
  SimRequest locked_resource("https://example.com/locked.html", "text/html");
  LoadURL("https://example.com/main.html");
  main_resource.Complete(R"HTML(
    <div id="ro_box" style="width: 10px; height: 10px;"></div>
    <iframe id="throttled_sub" src="https://example.com/throttled.html"></iframe>
    <div id="box">
      <iframe id="locked_sub" src="https://example.com/locked.html"></iframe>
    </div>
    <div id="measured"></div>
    <script>
      window.triggerFromResizeObserver = () => {
        const throttledWin =
            document.getElementById('throttled_sub').contentWindow;
        const lockedWin = document.getElementById('locked_sub').contentWindow;
        const throttledChild = throttledWin.document.getElementById('child');
        const lockedChild = lockedWin.document.getElementById('child');
        const roBox = document.getElementById('ro_box');
        const ro = new ResizeObserver(() => {
          ro.disconnect();
          throttledChild.style.width = '120px';
          lockedChild.style.width = '140px';
          document.getElementById('measured').textContent = [
            throttledWin.getComputedStyle(throttledChild).width,
            throttledChild.offsetWidth,
            lockedWin.getComputedStyle(lockedChild).width,
            lockedChild.offsetWidth,
          ].join('|');
        });
        ro.observe(roBox);
        roBox.style.width = '20px';
      };
    </script>
  )HTML");
  throttled_resource.Complete(R"HTML(
    <div id="child" style="width: 10px; height: 10px;"></div>
    <script>
      window.childRoCalls = 0;
      new ResizeObserver(() => {
        window.childRoCalls++;
      }).observe(document.getElementById('child'));
    </script>
  )HTML");
  locked_resource.Complete(R"HTML(
    <div id="child" style="width: 10px; height: 10px;"></div>
  )HTML");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  LocalFrameView* throttled_view =
      To<HTMLIFrameElement>(GetElementById("throttled_sub"))
          ->contentDocument()
          ->View();
  LocalFrameView* locked_view =
      To<HTMLIFrameElement>(GetElementById("locked_sub"))
          ->contentDocument()
          ->View();
  ASSERT_TRUE(throttled_view);
  ASSERT_TRUE(locked_view);

  MainFrame().ExecuteScript(WebScriptSource(
      "document.getElementById('throttled_sub').contentWindow.childRoCalls = "
      "0;"));
  throttled_view->SetLifecycleUpdatesThrottledForTesting(true);
  GetElementById("box")->setAttribute(
      html_names::kStyleAttr, AtomicString("content-visibility: hidden"));
  Compositor().BeginFrame();
  if (Compositor().NeedsBeginFrame()) {
    Compositor().BeginFrame();
  }
  ASSERT_TRUE(throttled_view->ShouldThrottleRenderingForTest());
  ASSERT_FALSE(throttled_view->IsDisplayLockThrottled());
  ASSERT_TRUE(locked_view->IsDisplayLockThrottled());

  MainFrame().ExecuteScript(
      WebScriptSource("window.triggerFromResizeObserver();"));
  Compositor().BeginFrame();
  test::RunPendingTasks();

  EXPECT_EQ("120px|120|140px|140", GetElementById("measured")->textContent());
  EXPECT_TRUE(throttled_view->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(locked_view->ShouldThrottleRenderingForTest());
  MainFrame().ExecuteScript(WebScriptSource(
      "document.getElementById('measured').textContent = String("
      "document.getElementById('throttled_sub').contentWindow.childRoCalls);"));
  EXPECT_EQ("0", GetElementById("measured")->textContent());

  // Unthrottling delivers the subframe's pending ResizeObserver notification.
  throttled_view->SetLifecycleUpdatesThrottledForTesting(false);
  throttled_view->ScheduleAnimation();
  Compositor().BeginFrame();
  test::RunPendingTasks();
  MainFrame().ExecuteScript(WebScriptSource(
      "document.getElementById('measured').textContent = String("
      "document.getElementById('throttled_sub').contentWindow.childRoCalls);"));
  EXPECT_EQ("1", GetElementById("measured")->textContent());
}

class CallbackWebPlugin : public FakeWebPlugin {
 public:
  explicit CallbackWebPlugin(const WebPluginParams& params)
      : FakeWebPlugin(params) {}

  void SetOnUpdateAllLifecyclePhases(base::RepeatingClosure callback) {
    on_update_all_lifecycle_phases_ = std::move(callback);
  }
  void SetOnUpdateRenderThrottlingStatus(base::RepeatingClosure callback) {
    on_update_render_throttling_status_ = std::move(callback);
  }
  void SetOnUpdateVisibility(base::RepeatingClosure callback) {
    on_update_visibility_ = std::move(callback);
  }

  void UpdateAllLifecyclePhases(DocumentUpdateReason) override {
    if (on_update_all_lifecycle_phases_) {
      on_update_all_lifecycle_phases_.Run();
    }
  }
  void UpdateRenderThrottlingStatus(bool, bool, bool) override {
    if (on_update_render_throttling_status_) {
      on_update_render_throttling_status_.Run();
    }
  }
  void UpdateVisibility(bool) override {
    if (on_update_visibility_) {
      on_update_visibility_.Run();
    }
  }

 private:
  base::RepeatingClosure on_update_all_lifecycle_phases_;
  base::RepeatingClosure on_update_render_throttling_status_;
  base::RepeatingClosure on_update_visibility_;
};

std::pair<CallbackWebPlugin*, WebPluginContainerImpl*> CreateCallbackPlugin(
    Element* element) {
  auto* plugin_element = To<HTMLPlugInElement>(element);
  CHECK(plugin_element);
  auto* web_plugin = new CallbackWebPlugin(WebPluginParams());
  auto* container =
      MakeGarbageCollected<WebPluginContainerImpl>(*plugin_element, web_plugin);
  CHECK(web_plugin->Initialize(container));
  return {web_plugin, container};
}

using LocalFrameViewDeathTest = LocalFrameViewTest;

TEST_F(LocalFrameViewDeathTest,
       RemovePluginCrashesDuringUpdateAllLifecyclePhases) {
  SetBodyInnerHTML("<embed id='e'>");
  auto [web_plugin, container] = CreateCallbackPlugin(GetElementById("e"));

  LocalFrameView* frame_view = GetDocument().View();
  frame_view->AddPlugin(container);
  web_plugin->SetOnUpdateAllLifecyclePhases(base::BindLambdaForTesting(
      [frame_view, container]() { frame_view->RemovePlugin(container); }));

  EXPECT_CHECK_DEATH_WITH(UpdateAllLifecyclePhasesForTest(),
                          "plugins_iteration_count_");

  web_plugin->SetOnUpdateAllLifecyclePhases(base::NullCallback());
  frame_view->RemovePlugin(container);
  container->Dispose();
}

TEST_F(LocalFrameViewDeathTest,
       AddPluginCrashesDuringUpdateAllLifecyclePhases) {
  SetBodyInnerHTML("<embed id='e1'><embed id='e2'>");
  auto [web_plugin1, container1] = CreateCallbackPlugin(GetElementById("e1"));
  auto [web_plugin2, container2] = CreateCallbackPlugin(GetElementById("e2"));

  LocalFrameView* frame_view = GetDocument().View();
  frame_view->AddPlugin(container1);
  web_plugin1->SetOnUpdateAllLifecyclePhases(base::BindLambdaForTesting(
      [frame_view, container2]() { frame_view->AddPlugin(container2); }));

  EXPECT_CHECK_DEATH_WITH(UpdateAllLifecyclePhasesForTest(),
                          "plugins_iteration_count_");

  web_plugin1->SetOnUpdateAllLifecyclePhases(base::NullCallback());
  frame_view->RemovePlugin(container1);
  container1->Dispose();
  container2->Dispose();
}

TEST_F(LocalFrameViewDeathTest,
       RemovePluginCrashesDuringUpdateRenderThrottlingStatus) {
  SetBodyInnerHTML("<embed id='e'>");
  auto [web_plugin, container] = CreateCallbackPlugin(GetElementById("e"));

  LocalFrameView* frame_view = GetDocument().View();
  frame_view->AddPlugin(container);
  web_plugin->SetOnUpdateRenderThrottlingStatus(base::BindLambdaForTesting(
      [frame_view, container]() { frame_view->RemovePlugin(container); }));

  EXPECT_CHECK_DEATH_WITH(
      frame_view->UpdateRenderThrottlingStatus(
          /*hidden_for_throttling=*/true, /*subtree_throttled=*/false,
          /*display_locked=*/false, /*recurse=*/false),
      "plugins_iteration_count_");

  web_plugin->SetOnUpdateRenderThrottlingStatus(base::NullCallback());
  frame_view->RemovePlugin(container);
  container->Dispose();
}

TEST_F(LocalFrameViewDeathTest,
       RemovePluginCrashesDuringForAllChildViewsAndPlugins) {
  SetBodyInnerHTML("<embed id='e'>");
  auto [web_plugin, container] = CreateCallbackPlugin(GetElementById("e"));
  container->Show();
  container->SetParentVisible(true);

  LocalFrameView* frame_view = GetDocument().View();
  frame_view->AddPlugin(container);
  web_plugin->SetOnUpdateVisibility(base::BindLambdaForTesting(
      [frame_view, container]() { frame_view->RemovePlugin(container); }));

  EXPECT_CHECK_DEATH_WITH(frame_view->Hide(), "plugins_iteration_count_");

  web_plugin->SetOnUpdateVisibility(base::NullCallback());
  frame_view->RemovePlugin(container);
  container->Dispose();
}

TEST_F(LocalFrameViewDeathTest, NestedPluginsIterationKeepsGuardActive) {
  SetBodyInnerHTML("<embed id='e'>");
  auto [web_plugin, container] = CreateCallbackPlugin(GetElementById("e"));

  LocalFrameView* frame_view = GetDocument().View();
  frame_view->AddPlugin(container);

  // Nested non-mutating iteration is allowed.
  bool nested_called = false;
  web_plugin->SetOnUpdateRenderThrottlingStatus(
      base::BindLambdaForTesting([&nested_called]() { nested_called = true; }));
  web_plugin->SetOnUpdateAllLifecyclePhases(
      base::BindLambdaForTesting([frame_view]() {
        frame_view->UpdateRenderThrottlingStatus(
            /*hidden_for_throttling=*/true, /*subtree_throttled=*/false,
            /*display_locked=*/false, /*recurse=*/false);
      }));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(nested_called);

  // After the nested iteration exits, the outer iteration must still reject
  // mutation.
  ASSERT_TRUE(frame_view->IsHiddenForThrottling());
  bool nested_ran_before_remove = false;
  web_plugin->SetOnUpdateRenderThrottlingStatus(base::BindLambdaForTesting(
      [&nested_ran_before_remove]() { nested_ran_before_remove = true; }));
  web_plugin->SetOnUpdateAllLifecyclePhases(base::BindLambdaForTesting(
      [&nested_ran_before_remove, frame_view, container]() {
        frame_view->UpdateRenderThrottlingStatus(
            /*hidden_for_throttling=*/false, /*subtree_throttled=*/false,
            /*display_locked=*/false, /*recurse=*/false);
        CHECK(nested_ran_before_remove);
        frame_view->RemovePlugin(container);
      }));
  EXPECT_CHECK_DEATH_WITH(UpdateAllLifecyclePhasesForTest(),
                          "plugins_iteration_count_");

  // Once iteration finishes, removing the plugin succeeds.
  web_plugin->SetOnUpdateRenderThrottlingStatus(base::NullCallback());
  web_plugin->SetOnUpdateAllLifecyclePhases(base::NullCallback());
  frame_view->RemovePlugin(container);
  EXPECT_TRUE(frame_view->Plugins().empty());
  container->Dispose();
}

TEST_F(LocalFrameViewTest, PluginsMutationUsesSnapshotWhenKillSwitchDisabled) {
  ScopedLocalFrameViewCheckPluginsIterationForTest disable_check(false);

  SetBodyInnerHTML("<embed id='e1'><embed id='e2'><embed id='e3'>");
  auto [web_plugin1, container1] = CreateCallbackPlugin(GetElementById("e1"));
  auto [web_plugin2, container2] = CreateCallbackPlugin(GetElementById("e2"));
  auto [web_plugin3, container3] = CreateCallbackPlugin(GetElementById("e3"));

  LocalFrameView* frame_view = GetDocument().View();
  frame_view->AddPlugin(container1);
  frame_view->AddPlugin(container2);

  int called_count = 0;
  web_plugin1->SetOnUpdateAllLifecyclePhases(base::BindLambdaForTesting(
      [&called_count, frame_view, container2, container3]() {
        ++called_count;
        frame_view->RemovePlugin(container2);
        frame_view->AddPlugin(container3);
      }));
  web_plugin2->SetOnUpdateAllLifecyclePhases(base::BindLambdaForTesting(
      [&called_count, frame_view, container1, container3]() {
        ++called_count;
        frame_view->RemovePlugin(container1);
        frame_view->AddPlugin(container3);
      }));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(called_count, 1);
  EXPECT_EQ(frame_view->Plugins().size(), 2u);
  EXPECT_TRUE(frame_view->Plugins().Contains(container3));

  web_plugin1->SetOnUpdateAllLifecyclePhases(base::NullCallback());
  web_plugin2->SetOnUpdateAllLifecyclePhases(base::NullCallback());
  if (frame_view->Plugins().Contains(container1)) {
    frame_view->RemovePlugin(container1);
  }
  if (frame_view->Plugins().Contains(container2)) {
    frame_view->RemovePlugin(container2);
  }
  frame_view->RemovePlugin(container3);
  EXPECT_TRUE(frame_view->Plugins().empty());
  container1->Dispose();
  container2->Dispose();
  container3->Dispose();
}

TEST_F(LocalFrameViewSimTest,
       OuterScriptForbiddenScopePreservedInUpdateStyleAndLayout) {
  ResizeView(gfx::Size(800, 600));

  for (bool preserve : {false, true}) {
    SCOPED_TRACE(testing::Message() << "preserve=" << preserve);
    ScopedPreserveScriptForbiddenInLifecycleForTest flag(preserve);

    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete(R"HTML(
      <!doctype html>
      <style>
        @keyframes fade { from { opacity: 0; } to { opacity: 1; } }
        #target { animation: fade 10s linear; }
      </style>
      <div id="target"></div>
      <script>
        const anim = document.getElementById('target').getAnimations()[0];
        anim.finished.catch(() => {
          document.title = 'rejected';
        });
      </script>
    )HTML");
    Compositor().BeginFrame();
    GetDocument().GetAgent().PerformMicrotaskCheckpoint();
    EXPECT_TRUE(GetDocument().title().empty());

    GetElementById("target")->setAttribute(html_names::kStyleAttr,
                                           AtomicString("animation: none"));
    {
      ScriptForbiddenScope forbid_script;
      GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
    }
    GetDocument().GetAgent().PerformMicrotaskCheckpoint();

    if (preserve) {
      // Outer ScriptForbiddenScope stayed active in UpdateStyleAndLayout(), so
      // promise rejection was deferred to a DOMManipulation task.
      EXPECT_TRUE(GetDocument().title().empty());
      test::RunPendingTasks();
      EXPECT_EQ(GetDocument().title(), "rejected");
    } else {
      // Legacy AllowUserAgentScript overrode the outer ScriptForbiddenScope.
      EXPECT_EQ(GetDocument().title(), "rejected");
    }
  }
}

TEST_F(LocalFrameViewSimTest,
       ContainerQueryChangeEventDeferredUnderOuterScriptForbiddenScope) {
  ScopedElementMatchContainerForTest enable_match_container(true);
  ResizeView(gfx::Size(800, 600));

  for (bool preserve : {false, true}) {
    SCOPED_TRACE(testing::Message() << "preserve=" << preserve);
    ScopedPreserveScriptForbiddenInLifecycleForTest flag(preserve);

    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete(R"HTML(
      <!doctype html>
      <div id="c" style="container-type: inline-size; width: 50px; height: 50px">
        <div id="t"></div>
      </div>
      <script>
        window.changeCount = 0;
        window.cql = document.getElementById('t').matchContainer('(width > 100px)');
        window.cql.addEventListener('change', () => {
          window.changeCount++;
          document.title = 'changed=' + window.changeCount;
        });
      </script>
    )HTML");
    Compositor().BeginFrame();
    EXPECT_TRUE(GetDocument().title().empty());
    EXPECT_FALSE(Compositor().NeedsBeginFrame());

    // When no container query changed, an outer ScriptForbiddenScope must not
    // schedule a spurious follow-up frame.
    GetDocument().View()->ScheduleAnimation();
    {
      ScriptForbiddenScope forbid_script;
      Compositor().BeginFrame();
    }
    EXPECT_FALSE(Compositor().NeedsBeginFrame());

    GetElementById("c")->setAttribute(
        html_names::kStyleAttr,
        AtomicString(
            "container-type: inline-size; width: 200px; height: 50px"));
    {
      ScriptForbiddenScope forbid_script;
      Compositor().BeginFrame();
      if (preserve) {
        EXPECT_TRUE(GetDocument().title().empty());
      } else {
        EXPECT_EQ(GetDocument().title(), "changed=1");
      }
    }
    // With preserve=true, RunContainerQueryListSteps() must schedule a
    // follow-up frame to deliver the deferred change event.
    EXPECT_EQ(Compositor().NeedsBeginFrame(), preserve);

    if (preserve) {
      // On a subsequent clean frame, the deferred change event is delivered.
      Compositor().BeginFrame();
      EXPECT_EQ(GetDocument().title(), "changed=1");
      EXPECT_FALSE(Compositor().NeedsBeginFrame());
    }
  }
}

TEST_F(LocalFrameViewSimTest,
       CssAnimationCancelReplacesFinishedPromiseSynchronouslyInBeginFrame) {
  ResizeView(gfx::Size(800, 600));

  for (bool preserve : {false, true}) {
    SCOPED_TRACE(testing::Message() << "preserve=" << preserve);
    ScopedPreserveScriptForbiddenInLifecycleForTest flag(preserve);

    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete(R"HTML(
      <!doctype html>
      <style>
        @keyframes fade { from { opacity: 0; } to { opacity: 1; } }
        #target { animation: fade 10s linear; }
      </style>
      <div id="target"></div>
      <div id="box" style="width: 50px; height: 50px"></div>
      <script>
        window.anim = document.getElementById('target').getAnimations()[0];
        window.oldFinished = window.anim.finished;
        window.oldRejected = false;
        window.newRejected = false;
        window.replacedBeforeRO = false;
        window.oldFinished.catch(() => { window.oldRejected = true; });
        new ResizeObserver(() => {
          if (window.checkOnResize) {
            window.checkOnResize = false;
            window.replacedBeforeRO = (window.anim.finished !== window.oldFinished);
            window.anim.play();
            window.anim.finished.catch(() => { window.newRejected = true; });
            document.title = 'ro=' + window.replacedBeforeRO;
          }
        }).observe(document.getElementById('box'));
      </script>
    )HTML");
    Compositor().BeginFrame();
    GetDocument().GetAgent().PerformMicrotaskCheckpoint();

    // Cancel the CSS animation and resize #box so ResizeObserver runs in the
    // same BeginFrame after UpdateStyleAndLayout(), before any queued task.
    ClassicScript::CreateUnspecifiedScript("window.checkOnResize = true;")
        ->RunScript(GetDocument().domWindow());
    GetElementById("target")->setAttribute(html_names::kStyleAttr,
                                           AtomicString("animation: none"));
    GetElementById("box")->setAttribute(
        html_names::kStyleAttr, AtomicString("width: 100px; height: 50px"));
    Compositor().BeginFrame();
    GetDocument().GetAgent().PerformMicrotaskCheckpoint();

    // Even when rejection is deferred to a task under WillBeScriptForbidden(),
    // `anim.finished` must be replaced synchronously before ResizeObserver
    // runs.
    EXPECT_EQ(GetDocument().title(), "ro=true");

    test::RunPendingTasks();
    GetDocument().GetAgent().PerformMicrotaskCheckpoint();

    ClassicScript::CreateUnspecifiedScript(
        "document.title = 'old=' + window.oldRejected + ',new=' + "
        "window.newRejected + ',state=' + window.anim.playState;")
        ->RunScript(GetDocument().domWindow());
    EXPECT_EQ(GetDocument().title(), "old=true,new=false,state=running");
  }
}

TEST_F(LocalFrameViewSimTest,
       CanvasSensitiveStateClearDeferredUnderOuterScriptForbiddenScope) {
  ScopedCanvasDrawElementForTest forced_canvas_draw_element_feature(true);
  ResizeView(gfx::Size(800, 600));

  for (bool preserve : {false, true}) {
    SCOPED_TRACE(testing::Message() << "preserve=" << preserve);
    ScopedPreserveScriptForbiddenInLifecycleForTest flag(preserve);

    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete(R"HTML(
      <!doctype html>
      <canvas id="canvas" content="drawable" width="200" height="200">
        <input id="input_id" drawable>
      </canvas>
    )HTML");

    auto* canvas = To<HTMLCanvasElement>(GetElementById("canvas"));
    auto* input = To<HTMLInputElement>(GetElementById("input_id"));
    input->SetSuggestedValue("secret_input");

    // Run style/layout first so DidRecalcStyle() schedules sensitive-state
    // clearing before the BeginFrame() below resets NeedsBeginFrame().
    GetDocument().View()->UpdateLifecycleToLayoutClean(
        DocumentUpdateReason::kTest);
    EXPECT_TRUE(GetDocument().HasScheduledSensitiveStateClearForCanvas());

    {
      ScriptForbiddenScope forbid_script;
      Compositor().BeginFrame();
      if (preserve) {
        EXPECT_EQ(input->SuggestedValue(), "secret_input");
        // Must not expose painted sensitive pixels while clear is pending.
        EXPECT_FALSE(canvas->GetCanvasDrawablePaintRecord(input->GetDomNodeId())
                         .has_value());
      } else {
        EXPECT_TRUE(input->SuggestedValue().IsNull());
        EXPECT_TRUE(canvas->GetCanvasDrawablePaintRecord(input->GetDomNodeId())
                        .has_value());
      }
    }

    if (preserve) {
      // ClearScheduledSensitiveStateForCanvas() must schedule a follow-up frame
      // when deferring under an outer ScriptForbiddenScope.
      EXPECT_TRUE(Compositor().NeedsBeginFrame());
      Compositor().BeginFrame();
      EXPECT_TRUE(input->SuggestedValue().IsNull());
      EXPECT_EQ(WebAutofillState::kNotFilled, input->GetAutofillState());
      EXPECT_TRUE(canvas->GetCanvasDrawablePaintRecord(input->GetDomNodeId())
                      .has_value());
    }
  }
}

}  // namespace
}  // namespace blink
