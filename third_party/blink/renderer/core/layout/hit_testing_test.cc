// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <array>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "cc/base/region.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/editing/position_with_affinity.h"
#include "third_party/blink/renderer/core/editing/text_affinity.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/layout/hit_test_cache.h"
#include "third_party/blink/renderer/core/layout/hit_test_location.h"
#include "third_party/blink/renderer/core/layout/hit_test_request.h"
#include "third_party/blink/renderer/core/layout/hit_test_result.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "ui/gfx/geometry/quad_f.h"

namespace blink {

using HitNodeCb = base::MockRepeatingCallback<ListBasedHitTestBehavior(
    const Node& node,
    const PhysicalRect* physical_rect,
    const gfx::QuadF* quad,
    const cc::Region* region)>;
using testing::_;
using testing::Return;

class HitTestingTest : public RenderingTest {
 protected:
  PositionWithAffinity HitTest(const PhysicalOffset offset) {
    const HitTestRequest hit_request(HitTestRequest::kActive);
    const HitTestLocation hit_location(offset);
    HitTestResult hit_result(hit_request, hit_location);
    if (!GetLayoutView().HitTest(hit_location, hit_result))
      return PositionWithAffinity();
    // Simulate |PositionWithAffinityOfHitTestResult()| in
    // "selection_controller.cc"
    LayoutObject* const layout_object =
        hit_result.InnerPossiblyPseudoNode()->GetLayoutObject();
    if (!layout_object)
      return PositionWithAffinity();
    return layout_object->PositionForPoint(hit_result.LocalPoint());
  }

  static HitTestResult HitTestForOcclusion(const Element& target) {
    const LayoutObject* object = target.GetLayoutObject();
    return object->HitTestForOcclusion(VisualRectInDocument(*object));
  }
};

// Helper class used by |HitNodeCb| to allow callers to stop hit testing at a
// given node.
class HitNodeCallbackStopper : public GarbageCollected<HitNodeCallbackStopper> {
 public:
  explicit HitNodeCallbackStopper(Node* stop_node) : stop_node_(stop_node) {}
  HitNodeCallbackStopper(const HitNodeCallbackStopper&) = delete;
  HitNodeCallbackStopper& operator=(const HitNodeCallbackStopper&) = delete;
  ~HitNodeCallbackStopper() = default;

  ListBasedHitTestBehavior StopAtNode(const Node& node,
                                      const PhysicalRect* physical_rect,
                                      const gfx::QuadF* quad,
                                      const cc::Region* region) {
    did_stop_hit_testing_ = false;
    if (&node == stop_node_) {
      did_stop_hit_testing_ = true;
      return ListBasedHitTestBehavior::kStopHitTesting;
    }
    return ListBasedHitTestBehavior::kContinueHitTesting;
  }

  bool DidStopHitTesting() { return did_stop_hit_testing_; }

  void Trace(Visitor* visitor) const { visitor->Trace(stop_node_); }

 private:
  Member<Node> stop_node_;
  bool did_stop_hit_testing_ = false;
};

TEST_F(HitTestingTest, OcclusionHitTest) {
  SetBodyInnerHTML(R"HTML(
    <style>
    div {
      width: 100px;
      height: 100px;
    }
    </style>

    <div id=target></div>
    <div id=occluder></div>
  )HTML");

  Element* target = GetElementById("target");
  Element* occluder = GetElementById("occluder");
  HitTestResult result = HitTestForOcclusion(*target);
  EXPECT_EQ(result.InnerNode(), target);

  occluder->SetInlineStyleProperty(CSSPropertyID::kMarginTop, "-10px");
  UpdateAllLifecyclePhasesForTest();
  result = HitTestForOcclusion(*target);
  EXPECT_EQ(result.InnerNode(), occluder);
}

TEST_F(HitTestingTest, OcclusionHitTestSVGTextWithFilterCrash) {
  SetBodyInnerHTML(R"HTML(
    <style>
    div {
      width: 100px;
      height: 100px;
    }
    text {
      filter: blur(10px);
    }
    </style>

    <div id="target"></div>
    <svg overflow="visible" display="block">
      <text id="occluder" y="40" font-size="50px">M</text>
    </svg>
  )HTML");

  Element* target = GetElementById("target");
  Element* occluder = GetElementById("occluder");
  HitTestResult result = HitTestForOcclusion(*target);
  // The intersection will be flagged on the text node.
  EXPECT_EQ(result.InnerNode(), occluder->firstChild());
}

TEST_F(HitTestingTest, HitTestWithCallback) {
  SetBodyInnerHTML(R"HTML(
    <style>
    div {
      width: 100px;
      height: 100px;
    }
    </style>

    <div id=target></div>
    <div id=occluder_1></div>
    <div id=occluder_2></div>
    <div id=occluder_3></div>
  )HTML");

  Element* target = GetElementById("target");
  HitNodeCb hit_node_cb;

  // Perform hit test without stopping, and verify that the result innernode is
  // set to the target.
  EXPECT_CALL(hit_node_cb, Run(_, _, _, _))
      .WillRepeatedly(Return(ListBasedHitTestBehavior::kContinueHitTesting));

  LocalFrame* frame = GetDocument().GetFrame();
  DCHECK(!frame->View()->NeedsLayout());
  const PhysicalRect& hit_rect =
      VisualRectInDocument(*target->GetLayoutObject());
  HitTestRequest::HitTestRequestType hit_type =
      HitTestRequest::kIgnorePointerEvents | HitTestRequest::kReadOnly |
      HitTestRequest::kIgnoreClipping |
      HitTestRequest::kIgnoreZeroOpacityObjects |
      HitTestRequest::kHitTestVisualOverflow | HitTestRequest::kListBased |
      HitTestRequest::kPenetratingList | HitTestRequest::kAvoidCache;
  HitTestLocation location(hit_rect);
  HitTestResult result = frame->GetEventHandler().HitTestResultAtLocation(
      location, hit_type, target->GetLayoutObject(), true, hit_node_cb.Get());

  EXPECT_EQ(result.InnerNode(), target);

  Element* occluder_1 = GetElementById("occluder_1");
  Element* occluder_2 = GetElementById("occluder_2");
  Element* occluder_3 = GetElementById("occluder_3");

  // Ensure that occluders intersect with the target.
  const int div_height = static_cast<int>(
      GetLayoutObjectByElementId("target")->Style().Height().Pixels());
  occluder_1->SetInlineStyleProperty(CSSPropertyID::kMarginTop, "-10px");
  occluder_2->SetInlineStyleProperty(CSSPropertyID::kMarginTop,
                                     Format("{}px", (-div_height * 1) - 10));
  occluder_3->SetInlineStyleProperty(CSSPropertyID::kMarginTop,
                                     Format("{}px", (-div_height * 2) - 10));
  UpdateAllLifecyclePhasesForTest();

  // Set up HitNodeCb helper, and the HitNodeCb expectations.
  Node* stop_node = GetElementById("occluder_2");
  HitNodeCallbackStopper* hit_node_callback_stopper =
      MakeGarbageCollected<HitNodeCallbackStopper>(stop_node);
  EXPECT_CALL(hit_node_cb, Run(_, _, _, _))
      .WillRepeatedly(testing::Invoke(hit_node_callback_stopper,
                                      &HitNodeCallbackStopper::StopAtNode));
  EXPECT_FALSE(hit_node_callback_stopper->DidStopHitTesting());

  // Perform hit test and verify that hit testing stops at the given node.
  result = frame->GetEventHandler().HitTestResultAtLocation(
      location, hit_type, target->GetLayoutObject(), true, hit_node_cb.Get());
  EXPECT_TRUE(result.ListBasedTestResult().Contains(stop_node));
  EXPECT_TRUE(hit_node_callback_stopper->DidStopHitTesting());
}

TEST_F(HitTestingTest, OcclusionHitTestWithClipPath) {
  SetBodyInnerHTML(R"HTML(
    <style>
    div {
      width: 100px;
      height: 100px;
    }
    #occluder {
      clip-path: url(#clip);
    }
    </style>

    <svg viewBox="0 0 100 100" width=0>
      <clipPath id="clip">
        <circle cx="50" cy="50" r="45" stroke="none" />
      </clipPath>
    </svg>

    <div id=target></div>
    <div id=occluder></div>
  )HTML");

  Element* target = GetElementById("target");
  Element* occluder = GetElementById("occluder");

  // target and occluder don't overlap, no occlusion.
  HitTestResult result = HitTestForOcclusion(*target);
  EXPECT_EQ(result.InnerNode(), target);

  // target and occluder layout rects overlap, but the overlapping area of the
  // occluder is clipped out, so no occlusion.
  occluder->SetInlineStyleProperty(CSSPropertyID::kMarginTop, "-4px");
  UpdateAllLifecyclePhasesForTest();
  result = HitTestForOcclusion(*target);
  EXPECT_EQ(result.InnerNode(), target);

  // target and clipped area of occluder overlap, so there is occlusion.
  occluder->SetInlineStyleProperty(CSSPropertyID::kMarginTop, "-6px");
  UpdateAllLifecyclePhasesForTest();
  result = HitTestForOcclusion(*target);
  EXPECT_EQ(result.InnerNode(), occluder);
}

// Occlusion ignores SVG clip-path, so an SVG occluder counts by its unclipped
// box, even with an empty or disjoint clip (unlike HTML clip-path bounds).
TEST_F(HitTestingTest, OcclusionHitTestSVGClipPath) {
  struct Case {
    const char* name;
    String occluder_markup;
  };
  // An evenodd path with more than 500 verbs (see CanUseRectHitTestForPath)
  // covering the occluder except a small hole around the target's center.
  StringBuilder many_verbs_path;
  many_verbs_path.Append("M0 0");
  for (int i = 0; i < 500; ++i) {
    many_verbs_path.Append(" h0.2");
  }
  many_verbs_path.Append(" V100 H0 Z M19 19 h2 v2 h-2 Z");
  const auto kCases = std::to_array<Case>({
      {"rect with a clip away from target",
       R"HTML(<rect id="occluder" width="100" height="100"
                    clip-path="url(#clip)" />)HTML"},
      {"g with a clip away from target",
       R"HTML(<g clip-path="url(#clip)">
                <rect id="occluder" width="100" height="100" />
              </g>)HTML"},
      {"image with a clip away from target",
       R"HTML(<image id="occluder" width="100" height="100"
                     clip-path="url(#clip)" />)HTML"},
      {"text with a clip away from target",
       R"HTML(<text id="occluder" y="50" font-size="80px"
                    clip-path="url(#clip)">M</text>)HTML"},
      {"empty clip-path",
       R"HTML(<rect id="occluder" width="100" height="100"
                    style="clip-path: circle(0 at 20px 20px)" />)HTML"},
      {"many-verb clip-path with a hole at the target center",
       Format(R"HTML(<rect id="occluder" width="100" height="100"
                           style="clip-path: path(evenodd, '{}')" />)HTML",
              many_verbs_path.ToString())},
  });

  for (const Case& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    // The <svg> root is hidden so that it does not occlude the target itself.
    SetBodyInnerHTML(Format(R"HTML(
          <style>
            body {{ margin: 0; }}
            svg * {{ visibility: visible; }}
          </style>
          <div id="target" style="width: 40px; height: 40px"></div>
          <svg width="100" height="100"
               style="position: absolute; top: 0; left: 0; visibility: hidden">
            <clipPath id="clip">
              <rect x="60" y="60" width="40" height="40" />
            </clipPath>
            {}
          </svg>
        )HTML",
                            test_case.occluder_markup));

    HitTestResult result = HitTestForOcclusion(*GetElementById("target"));
    EXPECT_EQ(result.InnerElement(), GetElementById("occluder"));
  }

  // Regular pointer hit-testing must still respect SVG clip-path boundaries.
  SetBodyInnerHTML(R"HTML(
    <style>body { margin: 0; }</style>
    <div id="target" style="width: 40px; height: 40px"></div>
    <svg width="100" height="100"
         style="position: absolute; top: 0; left: 0; visibility: hidden">
      <rect id="occluder" width="100" height="100"
            style="visibility: visible;
                   clip-path: polygon(0 0, 50% 0, 0 50%)" />
    </svg>
  )HTML");
  struct PointCase {
    int x;
    int y;
    const char* expected_id;
  };
  // (10, 10) is inside the triangle, (35, 35) only inside its bounding box.
  constexpr std::array<PointCase, 2> kPoints = {{
      {10, 10, "occluder"},
      {35, 35, "target"},
  }};
  for (const PointCase& point_case : kPoints) {
    SCOPED_TRACE(point_case.expected_id);
    HitTestLocation point(PhysicalOffset(point_case.x, point_case.y));
    HitTestResult pointer_result(
        HitTestRequest(HitTestRequest::kReadOnly | HitTestRequest::kActive),
        point);
    GetLayoutView().HitTest(point, pointer_result);
    EXPECT_EQ(pointer_result.InnerNode(),
              GetElementById(point_case.expected_id));
  }
}

// Verify occlusion early-out for border-shape stroke mode. Per the spec,
// a single <basic-shape> uses stroke mode; the default geometry box is the
// half-border-box, and border widths affect the stroke.  We make the shape a
// simple circle so the outer path is a circle.  The test simply checks that
// the occlusion result matches a full hit test at three offsets.
TEST_F(HitTestingTest, OcclusionHitTestWithBorderShapeStrokeMode) {
  SetBodyInnerHTML(R"HTML(
    <style>
    div {
      width: 100px;
      height: 100px;
    }
    #occluder {
      border: 10px solid blue;
      border-shape: circle(50%);
    }
    </style>

    <div id=target></div>
    <div id=occluder></div>
  )HTML");

  Element* target = GetElementById("target");
  Element* occluder = GetElementById("occluder");

  auto normalHitTest = [&](const Element* el) {
    HitTestLocation location(VisualRectInDocument(*el->GetLayoutObject()));
    uint32_t hit_type =
        HitTestRequest::kIgnorePointerEvents | HitTestRequest::kReadOnly |
        HitTestRequest::kIgnoreClipping |
        HitTestRequest::kIgnoreZeroOpacityObjects |
        HitTestRequest::kHitTestVisualOverflow | HitTestRequest::kListBased |
        HitTestRequest::kPenetratingList | HitTestRequest::kAvoidCache;
    return el->GetDocument()
        .GetFrame()
        ->GetEventHandler()
        .HitTestResultAtLocation(location, hit_type, el->GetLayoutObject(),
                                 true, std::nullopt);
  };

  // no overlap
  occluder->SetInlineStyleProperty(CSSPropertyID::kMarginLeft, "100px");
  UpdateAllLifecyclePhasesForTest();
  {
    HitTestResult occlusion = HitTestForOcclusion(*target);
    HitTestResult normal = normalHitTest(target);
    EXPECT_EQ(occlusion.InnerNode(), normal.InnerNode());
  }

  // bounding-box overlap but circle misses
  occluder->SetInlineStyleProperty(CSSPropertyID::kMarginLeft, "90px");
  UpdateAllLifecyclePhasesForTest();
  {
    HitTestResult occlusion = HitTestForOcclusion(*target);
    HitTestResult normal = normalHitTest(target);
    EXPECT_EQ(occlusion.InnerNode(), normal.InnerNode());
  }

  // circle intersects
  occluder->SetInlineStyleProperty(CSSPropertyID::kMarginLeft, "70px");
  UpdateAllLifecyclePhasesForTest();
  {
    HitTestResult occlusion = HitTestForOcclusion(*target);
    HitTestResult normal = normalHitTest(target);
    EXPECT_EQ(occlusion.InnerNode(), normal.InnerNode());
  }
}

// Verify occlusion early-out for border-shape fill mode (two shapes).  Only the
// outer path is used for hit-testing, so behaviour should still match the
// normal hit test.  We choose two concentric polygons from the spec example.
TEST_F(HitTestingTest, OcclusionHitTestWithBorderShapeFillMode) {
  SetBodyInnerHTML(R"HTML(
    <style>
    div {
      width: 100px;
      height: 100px;
    }
    #occluder {
      border: 10px solid crimson;
      border-shape:
        polygon(50% 0%, 100% 50%, 50% 100%, 0% 50%)
        polygon(50% 10%, 90% 50%, 50% 90%, 10% 50%);
    }
    </style>

    <div id=target></div>
    <div id=occluder></div>
  )HTML");

  Element* target = GetElementById("target");
  Element* occluder = GetElementById("occluder");

  auto normalHitTest = [&](const Element* el) {
    HitTestLocation location(VisualRectInDocument(*el->GetLayoutObject()));
    uint32_t hit_type =
        HitTestRequest::kIgnorePointerEvents | HitTestRequest::kReadOnly |
        HitTestRequest::kIgnoreClipping |
        HitTestRequest::kIgnoreZeroOpacityObjects |
        HitTestRequest::kHitTestVisualOverflow | HitTestRequest::kListBased |
        HitTestRequest::kPenetratingList | HitTestRequest::kAvoidCache;
    return el->GetDocument()
        .GetFrame()
        ->GetEventHandler()
        .HitTestResultAtLocation(location, hit_type, el->GetLayoutObject(),
                                 true, std::nullopt);
  };

  // no overlap
  occluder->SetInlineStyleProperty(CSSPropertyID::kMarginLeft, "100px");
  UpdateAllLifecyclePhasesForTest();
  {
    HitTestResult occlusion = HitTestForOcclusion(*target);
    HitTestResult normal = normalHitTest(target);
    EXPECT_EQ(occlusion.InnerNode(), normal.InnerNode());
  }

  // bounding-box overlap but outer polygon misses
  occluder->SetInlineStyleProperty(CSSPropertyID::kMarginLeft, "90px");
  UpdateAllLifecyclePhasesForTest();
  {
    HitTestResult occlusion = HitTestForOcclusion(*target);
    HitTestResult normal = normalHitTest(target);
    EXPECT_EQ(occlusion.InnerNode(), normal.InnerNode());
  }

  // outer polygon intersects
  occluder->SetInlineStyleProperty(CSSPropertyID::kMarginLeft, "70px");
  UpdateAllLifecyclePhasesForTest();
  {
    HitTestResult occlusion = HitTestForOcclusion(*target);
    HitTestResult normal = normalHitTest(target);
    EXPECT_EQ(occlusion.InnerNode(), normal.InnerNode());
  }
}

TEST_F(HitTestingTest, ScrolledInline) {
  SetBodyInnerHTML(R"HTML(
    <style>
    body {
      margin: 0;
      font-size: 50px;
      line-height: 1;
    }
    #scroller {
      width: 400px;
      height: 5em;
      overflow: scroll;
      white-space: pre;
    }
    </style>
    <div id="scroller">line1
line2
line3
line4
line5
line6
line7
line8
line9</div>
  )HTML");

  // Scroll #scroller by 2 lines. "line3" should be at the top.
  Element* scroller = GetElementById("scroller");
  scroller->setScrollTop(100);

  const auto& text = *To<Text>(GetElementById("scroller")->firstChild());

  // Expect to hit test position 12 (beginning of line3).
  EXPECT_EQ(PositionWithAffinity(Position(text, 12)),
            HitTest(PhysicalOffset(5, 5)));
}

TEST_F(HitTestingTest, ReferenceFilter) {
  SetBodyInnerHTML(R"HTML(
<style>
  #target {
    position:absolute;
    top:100px;
    left:100px;
    width:100px;
    height:100px;
    background-color:blue;
    filter:url(#displace);
  }
</style>
<div id="target"></div>
<svg width="100" height="100" viewBox="0 0 100 100">
  <filter id="displace">
      <feFlood />
      <feDisplacementMap
        scale="250"
        xChannelSelector="R"
        yChannelSelector="G" />
  </filter>
</svg>
  )HTML");

  Element* target = GetElementById("target");
  LayoutBox* box = To<LayoutBox>(target->GetLayoutObject());
  EXPECT_EQ(box->VisualOverflowRectIncludingFilters(),
            PhysicalRect(-10, -10, 120, 120));

  target->SetInlineStyleProperty(CSSPropertyID::kOpacity, "1");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(box->VisualOverflowRectIncludingFilters(),
            PhysicalRect(-10, -10, 120, 120));
}

TEST_F(HitTestingTest, OcclusionHitTestWith3DTransform) {
  SetBodyInnerHTML(R"HTML(
    <style>
    body {
      transform-style: preserve-3d;
    }
    div {
      position: absolute;
      width: 100px;
      height: 100px;
    }
    #target {
      background: green;
    }
    #occluder {
      background: red;
      transform: translateZ(-10px) rotateY(30deg);
      transform-origin: center;
    }
    </style>
    <div id=occluder></div>
    <div id=target></div>
  )HTML");

  Element* target = GetElementById("target");
  Element* occluder = GetElementById("occluder");

  HitTestResult result = HitTestForOcclusion(*target);
  EXPECT_EQ(result.InnerNode(), occluder);

  // Place the occluder entirely behind the target.
  occluder->SetInlineStyleProperty(CSSPropertyID::kTransform,
                                   "translateZ(-10px) rotateY(10deg)");
  UpdateAllLifecyclePhasesForTest();
  result = HitTestForOcclusion(*target);
  EXPECT_EQ(result.InnerNode(), target);
}

TEST_F(HitTestingTest, OcclusionHitTestWithFlattenedPreserve3DOccluder) {
  SetBodyInnerHTML(R"HTML(
    <style>
    div {
      position: absolute;
      width: 100px;
      height: 100px;
    }
    #target {
      background: green;
    }
    #occluder {
      background: red;
      transform: translateZ(-10px);
      transform-style: preserve-3d;
    }
    </style>
    <div id=target></div>
    <div id=occluder></div>
  )HTML");

  Element* target = GetElementById("target");
  Element* occluder = GetElementById("occluder");

  // The occluder paints on top of the target because the parent stacking
  // context is flat (its translateZ is flattened away, and it comes later in
  // DOM order).
  HitTestResult result = HitTestForOcclusion(*target);
  EXPECT_EQ(result.InnerNode(), occluder);

  // Same with a positive z offset.
  occluder->SetInlineStyleProperty(CSSPropertyID::kTransform,
                                   "translateZ(10px)");
  UpdateAllLifecyclePhasesForTest();
  result = HitTestForOcclusion(*target);
  EXPECT_EQ(result.InnerNode(), occluder);
}

class SVGChild3DTransformHitTest : public HitTestingTest {
 protected:
  Node* HitNode(int x, int y) {
    const HitTestRequest hit_request(HitTestRequest::kReadOnly |
                                     HitTestRequest::kActive);
    const HitTestLocation hit_location(PhysicalOffset(x, y));
    HitTestResult hit_result(hit_request, hit_location);
    GetLayoutView().HitTest(hit_location, hit_result);
    return hit_result.InnerNode();
  }

  ScopedSvgCss3dTransformsForTest svg_css_3d_transforms_{true};
};

// A shape whose own transform list contains 3D components must be hit
// tested against the projected (rendered) geometry, not the flattened one.
TEST_F(SVGChild3DTransformHitTest, ShapeWithPerspectiveFunction) {
  SetBodyInnerHTML(R"HTML(
    <style>body { margin: 0; }</style>
    <svg id='svg' width='200' height='200'>
      <rect id='rect' x='50' y='50' width='100' height='100'
            style='transform: perspective(300px) translateZ(-100px);
                   transform-origin: 100px 100px'/>
    </svg>
  )HTML");

  // The rect renders scaled by 300 / (300 + 100) = 0.75 about the transform
  // origin (100, 100), covering 62.5..137.5 on both axes.
  // (Note: without an explicit transform-origin, SVG elements use 0 0.)
  Element* rect = GetElementById("rect");
  EXPECT_EQ(rect, HitNode(100, 100));
  EXPECT_EQ(rect, HitNode(65, 65));
  EXPECT_EQ(rect, HitNode(136, 136));
  // Inside the flattened 100x100 footprint, but outside the rendered rect.
  EXPECT_NE(rect, HitNode(55, 100));
  EXPECT_NE(rect, HitNode(100, 55));
  EXPECT_NE(rect, HitNode(144, 144));
}

// Perspective inherited from the svg root must be part of the hit test
// projection of 3D-transformed children.
TEST_F(SVGChild3DTransformHitTest, ShapeUnderSVGRootPerspective) {
  SetBodyInnerHTML(R"HTML(
    <style>body { margin: 0; }</style>
    <svg id='svg' width='200' height='200' style='perspective: 300px'>
      <rect id='rect' x='50' y='50' width='100' height='100'
            style='transform: translateZ(-100px)'/>
    </svg>
  )HTML");

  Element* rect = GetElementById("rect");
  EXPECT_EQ(rect, HitNode(100, 100));
  EXPECT_EQ(rect, HitNode(65, 65));
  // Inside the flattened footprint, outside the rendered (75%-scaled) rect.
  EXPECT_NE(rect, HitNode(55, 100));
  EXPECT_NE(rect, HitNode(144, 144));
}

// Same as the above, but with the 3D transform on a container.
TEST_F(SVGChild3DTransformHitTest, ContainerUnderSVGRootPerspective) {
  SetBodyInnerHTML(R"HTML(
    <style>body { margin: 0; }</style>
    <svg id='svg' width='200' height='200' style='perspective: 300px'>
      <g id='g' style='transform: translateZ(-100px)'>
        <rect id='rect' x='50' y='50' width='100' height='100'/>
      </g>
    </svg>
  )HTML");

  Element* rect = GetElementById("rect");
  EXPECT_EQ(rect, HitNode(100, 100));
  EXPECT_EQ(rect, HitNode(65, 65));
  EXPECT_NE(rect, HitNode(55, 100));
  EXPECT_NE(rect, HitNode(144, 144));
}

TEST_F(HitTestingTest, SvgHitTestIgnorePointerEvents) {
  SetBodyInnerHTML(R"HTML(
    <svg>
      <g pointer-events="bounding-box">
        <rect width="100" height="100" visibility="hidden"
              pointer-events="auto"/>
        <rect width="100" height="100" fill="url(#nonexistent)"
              pointer-events="auto"/>
        <rect width="100" height="100" fill="url(#nonexistent) blue"
              pointer-events="auto"/>
        <rect width="100" height="100" pointer-events="stroke"/>
      </g>
      <text x="50" y="50" text-anchor="middle" font-size="25"
            pointer-events="none">
         <tspan pointer-events="bounding-box">MMMM</tspan>
      </text>
    </svg>
  )HTML");

  Element* svg_root = GetDocument().body()->firstElementChild();
  ASSERT_TRUE(svg_root);
  Element* group = svg_root->firstElementChild();
  ASSERT_TRUE(group);
  Element* hidden_rect = group->firstElementChild();
  ASSERT_TRUE(hidden_rect);
  Element* unpainted_rect = hidden_rect->nextElementSibling();
  ASSERT_TRUE(unpainted_rect);
  Element* fallback_paint_rect = unpainted_rect->nextElementSibling();
  ASSERT_TRUE(fallback_paint_rect);
  Element* rect = fallback_paint_rect->nextElementSibling();
  ASSERT_TRUE(rect);
  Element* text = group->nextElementSibling();
  ASSERT_TRUE(text);
  Element* tspan = text->firstElementChild();
  ASSERT_TRUE(tspan->firstChild());

  LocalFrame* frame = GetDocument().GetFrame();
  ASSERT_FALSE(frame->View()->NeedsLayout());
  const PhysicalRect& rect_bounds =
      VisualRectInDocument(*rect->GetLayoutObject());
  HitTestRequest::HitTestRequestType hit_type =
      HitTestRequest::kIgnorePointerEvents | HitTestRequest::kReadOnly |
      HitTestRequest::kListBased | HitTestRequest::kPenetratingList |
      HitTestRequest::kAvoidCache;
  HitTestLocation location(rect_bounds.Center());
  HitTestResult result =
      frame->GetEventHandler().HitTestResultAtLocation(location, hit_type);

  EXPECT_FALSE(result.ListBasedTestResult().Contains(group));
  EXPECT_FALSE(result.ListBasedTestResult().Contains(hidden_rect));
  EXPECT_FALSE(result.ListBasedTestResult().Contains(unpainted_rect));
  EXPECT_TRUE(result.ListBasedTestResult().Contains(fallback_paint_rect));
  EXPECT_TRUE(result.ListBasedTestResult().Contains(rect));
  EXPECT_FALSE(result.ListBasedTestResult().Contains(text));
  EXPECT_FALSE(result.ListBasedTestResult().Contains(tspan));
  EXPECT_TRUE(result.ListBasedTestResult().Contains(tspan->firstChild()));
}

TEST_F(HitTestingTest, FirstLineBoxDecorationOcclusion) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #target {
        position: absolute;
        left: 20px;
        top: 40px;
        width: 100px;
        height: 40px;
      }
      #occluder {
        position: absolute;
        left: 0;
        top: 120px;
        width: 300px;
        line-height: 2px;
        z-index: 10;
      }
      #occluder::first-line {
        font-size: 200px;
        line-height: 2px;
        background-color: #000000;
      }
    </style>
    <div id="target"></div>
    <div id="occluder"><span style="display:inline-block;width:300px;height:2px;vertical-align:top"></span></div>
  )HTML");

  Element* target = GetElementById("target");
  Element* occluder = GetElementById("occluder");
  ASSERT_TRUE(target);
  ASSERT_TRUE(occluder);

  // Overflowing ::first-line background covers #target in occlusion
  // hit-testing, while ordinary pointer hit-testing keeps testing the line box
  // bounds (`fragment.Size()`).
  EXPECT_EQ(HitTestForOcclusion(*target).InnerNode(), occluder);
  EXPECT_EQ(GetDocument().ElementFromPoint(60, 60), target);

  // Clipping overflow on #occluder clips the ::first-line background to the
  // 2px box so #target is not occluded.
  occluder->SetInlineStyleProperty(CSSPropertyID::kOverflow, "hidden");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(HitTestForOcclusion(*target).InnerNode(), target);

  occluder->RemoveInlineStyleProperty(CSSPropertyID::kOverflow);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(HitTestForOcclusion(*target).InnerNode(), occluder);

  // Disabling the killswitch on a fresh layout restores pre-patch behavior.
  ScopedFirstLineBoxDecorationInkOverflowForTest disabled_feature(false);
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #target {
        position: absolute;
        left: 20px;
        top: 40px;
        width: 100px;
        height: 40px;
      }
      #occluder {
        position: absolute;
        left: 0;
        top: 120px;
        width: 300px;
        line-height: 2px;
        z-index: 10;
      }
      #occluder::first-line {
        font-size: 200px;
        line-height: 2px;
        background-color: #000000;
      }
    </style>
    <div id="target"></div>
    <div id="occluder"><span style="display:inline-block;width:300px;height:2px;vertical-align:top"></span></div>
  )HTML");
  target = GetElementById("target");
  ASSERT_TRUE(target);
  EXPECT_EQ(HitTestForOcclusion(*target).InnerNode(), target);
}

TEST_F(HitTestingTest, FirstLineBoxDecorationVariantsAndEdgeCases) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #target-vertical {
        position: absolute;
        left: 40px;
        top: 20px;
        width: 40px;
        height: 100px;
      }
      #occluder-vertical {
        position: absolute;
        writing-mode: vertical-rl;
        left: 120px;
        top: 0;
        height: 200px;
        line-height: 2px;
        z-index: 10;
      }
      #occluder-vertical::first-line {
        font-size: 200px;
        line-height: 2px;
        background: #000000;
      }
      #target-ib {
        position: absolute;
        left: 280px;
        top: 20px;
        width: 60px;
        height: 20px;
      }
      #occluder-ib {
        display: inline-block;
        position: absolute;
        left: 260px;
        top: 120px;
        width: 120px;
        line-height: 2px;
        z-index: 10;
      }
      #occluder-ib::first-line {
        font-size: 200px;
        line-height: 2px;
        background: #000000;
      }
      #tall-hidden {
        position: absolute;
        left: 260px;
        top: 0;
        width: 120px;
        line-height: 160px;
        visibility: hidden;
        z-index: 20;
      }
      #tall-hidden::first-line {
        visibility: visible;
        font-size: 10px;
        background: #000000;
      }
      #target-zero-width {
        position: absolute;
        left: 460px;
        top: 40px;
        width: 40px;
        height: 30px;
      }
      #occluder-zero-width {
        position: absolute;
        left: 440px;
        top: 100px;
        width: 0;
        line-height: 2px;
        z-index: 10;
      }
      #occluder-zero-width::first-line {
        font-size: 20px;
        line-height: 2px;
        box-shadow: 40px -50px 0 40px #000000;
      }
      #occluder-with-float {
        position: absolute;
        left: 0;
        top: 320px;
        width: 180px;
        line-height: 2px;
      }
      #occluder-with-float::first-line {
        font-size: 200px;
        line-height: 2px;
        background: #000000;
      }
      #float-target {
        float: left;
        margin-top: -60px;
        width: 60px;
        height: 30px;
      }
      #bii-target {
        position: absolute;
        left: 220px;
        top: 260px;
        width: 60px;
        height: 30px;
      }
      #occluder-bii {
        position: absolute;
        left: 200px;
        top: 320px;
        width: 150px;
        line-height: 2px;
        z-index: 10;
      }
      #occluder-bii::first-line {
        font-size: 200px;
        line-height: 2px;
        background: #000000;
      }
      #anon-target {
        position: absolute;
        left: 420px;
        top: 260px;
        width: 60px;
        height: 30px;
      }
      #occluder-anon {
        position: absolute;
        left: 400px;
        top: 320px;
        width: 150px;
        line-height: 2px;
        visibility: hidden;
        z-index: 10;
      }
      #occluder-anon::first-line {
        visibility: visible;
        font-size: 200px;
        line-height: 2px;
        background: #000000;
      }
      #filter-target {
        position: absolute;
        left: 600px;
        top: 20px;
        width: 60px;
        height: 30px;
      }
      #filter-occluder {
        position: absolute;
        left: 580px;
        top: 160px;
        width: 120px;
        line-height: 2px;
        visibility: hidden;
        filter: drop-shadow(0 -120px 0 #000000);
        z-index: 10;
      }
      #filter-occluder::first-line {
        visibility: visible;
        font-size: 40px;
        line-height: 2px;
        background: #000000;
      }
    </style>
    <div id="target-vertical"></div>
    <div id="occluder-vertical"><span style="display:inline-block;width:2px;height:200px"></span></div>
    <div id="target-ib"></div>
    <div id="occluder-ib"><span style="display:inline-block;width:120px;height:2px;vertical-align:top"></span></div>
    <div id="tall-hidden"><span style="display:inline-block;width:120px;height:0;visibility:visible"></span></div>
    <div id="target-zero-width"></div>
    <div id="occluder-zero-width"><span style="display:inline-block;width:0;height:2px;vertical-align:top"></span></div>
    <div id="occluder-with-float"><span style="display:inline-block;width:180px;height:2px;vertical-align:top"></span><div id="float-target"></div></div>
    <div id="bii-target"></div>
    <div id="occluder-bii"><span><div style="height:2px"></div></span></div>
    <div id="anon-target"></div>
    <div id="occluder-anon"><span style="display:inline-block;width:150px;height:2px;vertical-align:top;visibility:visible"></span><div></div></div>
    <div id="filter-target"></div>
    <div id="filter-occluder"><span style="display:inline-block;width:120px;height:2px;vertical-align:top;visibility:visible"></span></div>
  )HTML");

  // Vertical writing mode.
  Element* target_vertical = GetElementById("target-vertical");
  Element* occluder_vertical = GetElementById("occluder-vertical");
  EXPECT_EQ(HitTestForOcclusion(*target_vertical).InnerNode(),
            occluder_vertical);

  // Atomic inline (`display: inline-block`) occluder, and negative check that
  // #tall-hidden's unpainted 160px `visibility: hidden` half-leading at y=25
  // does not falsely occlude.
  Element* target_ib = GetElementById("target-ib");
  Element* occluder_ib = GetElementById("occluder-ib");
  EXPECT_EQ(HitTestForOcclusion(*target_ib).InnerNode(), occluder_ib);

  occluder_ib->SetInlineStyleProperty(CSSPropertyID::kDisplay, "none");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(HitTestForOcclusion(*target_ib).InnerNode(), target_ib);

  // Zero-width line box with spread `box-shadow` occludes #target-zero-width.
  Element* target_zero_width = GetElementById("target-zero-width");
  Element* occluder_zero_width = GetElementById("occluder-zero-width");
  EXPECT_EQ(HitTestForOcclusion(*target_zero_width).InnerNode(),
            occluder_zero_width);

  // Painted ::first-line background in PaintPhase::kForeground occludes
  // floating descendants in PaintPhase::kFloat.
  Element* occluder_with_float = GetElementById("occluder-with-float");
  Element* float_target = GetElementById("float-target");
  EXPECT_EQ(HitTestForOcclusion(*float_target).InnerNode(),
            occluder_with_float);

  // Block-in-inline first line with ::first-line background occludes targets.
  Element* bii_target = GetElementById("bii-target");
  Element* occluder_bii = GetElementById("occluder-bii");
  EXPECT_EQ(HitTestForOcclusion(*bii_target).InnerNode(), occluder_bii);

  // Anonymous LayoutBlockFlow inheriting parent ::first-line resolves its
  // enclosing element node for occlusion and list-based occlusion callbacks.
  Element* anon_target = GetElementById("anon-target");
  Element* occluder_anon = GetElementById("occluder-anon");
  EXPECT_EQ(HitTestForOcclusion(*anon_target).InnerNode(), occluder_anon);
  auto* stopper = MakeGarbageCollected<HitNodeCallbackStopper>(occluder_anon);
  HitNodeCb hit_node_cb;
  EXPECT_CALL(hit_node_cb, Run(_, _, _, _))
      .WillRepeatedly(
          testing::Invoke(stopper, &HitNodeCallbackStopper::StopAtNode));
  HitTestResult list_result =
      anon_target->GetLayoutObject()->HitTestForOcclusion(
          VisualRectInDocument(*anon_target->GetLayoutObject()),
          hit_node_cb.Get());
  EXPECT_TRUE(stopper->DidStopHitTesting());
  EXPECT_TRUE(list_result.ListBasedTestResult().Contains(occluder_anon));

  // CSS drop-shadow filter on a `visibility: hidden` container expands visible
  // ::first-line occlusion bounds.
  Element* filter_target = GetElementById("filter-target");
  Element* filter_occluder = GetElementById("filter-occluder");
  EXPECT_EQ(HitTestForOcclusion(*filter_target).InnerNode(), filter_occluder);
}

TEST_F(HitTestingTest, DynamicFirstLineInvalidation) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body { margin: 0; }
      #target {
        position: absolute;
        left: 20px;
        top: 40px;
        width: 100px;
        height: 40px;
      }
      #occluder {
        position: absolute;
        left: 0;
        top: 120px;
        width: 300px;
        line-height: 2px;
        z-index: 10;
        --first-line-bg: #000000;
        --first-line-shadow: none;
      }
      #occluder::first-line {
        font-size: 200px;
        line-height: 2px;
        background-color: var(--first-line-bg);
        box-shadow: var(--first-line-shadow);
      }
      #nested-target {
        position: absolute;
        left: 340px;
        top: 40px;
        width: 80px;
        height: 30px;
      }
      #outer {
        position: absolute;
        left: 320px;
        top: 120px;
        width: 200px;
        z-index: 10;
        --outer-shadow: none;
      }
      #outer::first-line {
        font-size: 200px;
        line-height: 2px;
        background-color: inherit;
        box-shadow: var(--outer-shadow);
      }
      #inner {
        line-height: 2px;
        background-color: transparent;
      }
    </style>
    <div id="target"></div>
    <div id="occluder"><span style="display:inline-block;width:300px;height:2px;vertical-align:top"></span></div>
    <div id="nested-target"></div>
    <div id="outer">
      <div style="position:absolute"></div>
      <div id="inner"><span style="display:inline-block;width:200px;height:2px;vertical-align:top"></span></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  Element* occluder = GetElementById("occluder");
  ASSERT_TRUE(target);
  ASSERT_TRUE(occluder);
  EXPECT_EQ(HitTestForOcclusion(*target).InnerNode(), occluder);

  // Dynamic paint-only ::first-line mutation: clearing background without
  // layout removes occlusion.
  occluder->setAttribute(html_names::kStyleAttr,
                         AtomicString("--first-line-bg: transparent"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(HitTestForOcclusion(*target).InnerNode(), target);

  // Dynamic ::first-line box-shadow with transparent background occludes
  // #target in visual-overflow hit-testing while keeping pointer events on
  // #target.
  occluder->setAttribute(
      html_names::kStyleAttr,
      AtomicString("--first-line-bg: transparent; "
                   "--first-line-shadow: 0 -60px 0 30px #000000"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(HitTestForOcclusion(*target).InnerNode(), occluder);
  EXPECT_EQ(GetDocument().ElementFromPoint(60, 60), target);

  Element* nested_target = GetElementById("nested-target");
  Element* outer = GetElementById("outer");
  Element* inner = GetElementById("inner");
  ASSERT_TRUE(nested_target);
  ASSERT_TRUE(outer);
  ASSERT_TRUE(inner);
  EXPECT_EQ(HitTestForOcclusion(*nested_target).InnerNode(), nested_target);

  // Exercise getComputedStyle(inner, "::first-line") (IsEnsuredInDisplayNone)
  // followed by mutating #inner's inherited background-color.
  GetDocument().domWindow()->getComputedStyle(inner,
                                              AtomicString("::first-line"));
  inner->SetInlineStyleProperty(CSSPropertyID::kBackgroundColor, "#000000");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(HitTestForOcclusion(*nested_target).InnerNode(), inner);

  inner->SetInlineStyleProperty(CSSPropertyID::kBackgroundColor, "transparent");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(HitTestForOcclusion(*nested_target).InnerNode(), nested_target);

  // Mutating #outer's custom property past a leading out-of-flow sibling
  // invalidates #inner's ::first-line visual overflow.
  outer->setAttribute(html_names::kStyleAttr,
                      AtomicString("--outer-shadow: 0 -60px 0 30px #000000;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(HitTestForOcclusion(*nested_target).InnerNode(), inner);
}

TEST_F(HitTestingTest, DisconnectedNodeCheckInHitTestResult) {
  Element* disconnected = GetDocument().CreateRawElement(html_names::kDivTag);
  ASSERT_FALSE(disconnected->isConnected());

  HitTestLocation location(PhysicalOffset(10, 10));
  HitTestResult result(
      HitTestRequest(HitTestRequest::kReadOnly | HitTestRequest::kActive |
                     HitTestRequest::kListBased),
      location);

  EXPECT_DEATH_IF_SUPPORTED(result.SetInnerNode(disconnected), "");
  EXPECT_DEATH_IF_SUPPORTED(
      result.AddNodeToListBasedTestResult(disconnected, location,
                                          PhysicalRect(0, 0, 20, 20)),
      "");
}

TEST_F(HitTestingTest, DisconnectedNodeCheckInHitTestCache) {
  SetBodyInnerHTML("<div id='target'></div>");
  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->isConnected());

  HitTestLocation location(PhysicalOffset(10, 10));
  HitTestRequest request(HitTestRequest::kReadOnly | HitTestRequest::kActive);
  HitTestResult cached_result(request, location);
  cached_result.SetInnerNode(target);

  auto* cache = MakeGarbageCollected<HitTestCache>();
  cache->AddCachedResult(location, cached_result, /*dom_tree_version=*/1);

  target->remove();
  ASSERT_FALSE(target->isConnected());

  HitTestResult lookup_result(request, location);
  EXPECT_DEATH_IF_SUPPORTED(cache->LookupCachedResult(location, lookup_result,
                                                      /*dom_tree_version=*/1),
                            "");
}

TEST_F(HitTestingTest, SetToShadowHostIfInUAShadowRootAfterDisconnect) {
  SetBodyInnerHTML("<textarea id='target'>hello</textarea>");
  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ShadowRoot* ua_shadow = target->UserAgentShadowRoot();
  ASSERT_TRUE(ua_shadow);
  Node* inner = ua_shadow->firstChild();
  ASSERT_TRUE(inner);
  ASSERT_TRUE(inner->isConnected());

  HitTestLocation location(PhysicalOffset(10, 10));
  HitTestResult result(
      HitTestRequest(HitTestRequest::kReadOnly | HitTestRequest::kActive),
      location);
  result.SetInnerNode(inner);

  target->remove();
  ASSERT_FALSE(inner->isConnected());
  ASSERT_FALSE(target->isConnected());

  result.SetToShadowHostIfInUAShadowRoot();
  EXPECT_EQ(result.InnerNode(), target);
  EXPECT_EQ(result.InnerElement(), target);
  EXPECT_EQ(result.InnerPossiblyPseudoNode(), target);
}

}  // namespace blink
