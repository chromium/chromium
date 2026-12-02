// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/occlusion_utils.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_artifact.h"
#include "ui/gfx/geometry/rect.h"

namespace blink {

class OcclusionUtilsTest : public RenderingTest {};

// Unlike `RenderingTest`, supports frames nested in other frames.
class OcclusionUtilsSimTest : public SimTest {};

TEST_F(OcclusionUtilsTest, CollectPaintedClientIds) {
  SetBodyInnerHTML(R"HTML(
    <style>div { width: 100px; height: 100px; }</style>
    <div id="empty"></div>
    <div id="opaque" style="background-color: white;"></div>
    <div id="opaque_with_shadow" style="background-color: white; box-shadow: 0 2px 8px black;"></div>
    <div id="translucent" style="background-color: rgba(0, 0, 0, 0.9);"></div>
    <div id="translucent_effect" style="background-color: white; opacity: 0.9;"></div>
    <div id="text">Text</div>
  )HTML");
  const PaintArtifact& paint_artifact =
      GetDocument().View()->GetPaintArtifact();
  auto collect = [&](PaintedContent content) {
    return CollectPaintedClientIds(
        paint_artifact, 0, paint_artifact.GetDisplayItemList().size(), content);
  };
  const LayoutObject* empty = GetLayoutObjectByElementId("empty");
  const LayoutObject* opaque = GetLayoutObjectByElementId("opaque");
  const LayoutObject* opaque_with_shadow =
      GetLayoutObjectByElementId("opaque_with_shadow");
  const LayoutObject* translucent = GetLayoutObjectByElementId("translucent");
  const LayoutObject* translucent_effect =
      GetLayoutObjectByElementId("translucent_effect");
  const LayoutObject* text =
      GetLayoutObjectByElementId("text")->SlowFirstChild();

  // Anything painted counts.
  const PaintedClientIds painted = collect(PaintedContent::kAny);
  EXPECT_FALSE(painted.Contains(empty->Id()));
  EXPECT_TRUE(painted.Contains(opaque->Id()));
  EXPECT_TRUE(painted.Contains(opaque_with_shadow->Id()));
  EXPECT_TRUE(painted.Contains(translucent->Id()));
  EXPECT_TRUE(painted.Contains(translucent_effect->Id()));
  EXPECT_TRUE(painted.Contains(text->Id()));

  // Only opaque content counts, as opposed to see-through content.
  const PaintedClientIds opaque_painted = collect(PaintedContent::kOpaque);
  EXPECT_FALSE(opaque_painted.Contains(empty->Id()));
  EXPECT_TRUE(opaque_painted.Contains(opaque->Id()));
  EXPECT_TRUE(opaque_painted.Contains(opaque_with_shadow->Id()));
  EXPECT_FALSE(opaque_painted.Contains(translucent->Id()));
  EXPECT_FALSE(opaque_painted.Contains(translucent_effect->Id()));
  EXPECT_FALSE(opaque_painted.Contains(text->Id()));
}

TEST_F(OcclusionUtilsTest, GetHitNodeOcclusion) {
  SetBodyInnerHTML(R"HTML(
    <div id="target">Text</div>
    <div id="empty"></div>
    <div id="invisible" style="opacity: 0;"></div>
    <div id="occluding"></div>
    <div id="scroller" style="overflow: auto;"></div>
    <input id="input">
  )HTML");
  const Element& target = *GetElementById("target");
  const HitTestOcclusionTracker tracker(
      target, PaintedClientIds({GetLayoutObjectByElementId("invisible")->Id(),
                                GetLayoutObjectByElementId("occluding")->Id(),
                                GetLayoutBoxByElementId("scroller")
                                    ->GetScrollableArea()
                                    ->GetScrollingBackgroundDisplayItemClient()
                                    .Id()}));

  EXPECT_EQ(tracker.GetHitNodeOcclusion(target), HitNodeOcclusion::kTarget);
  // The text of the target is part of it.
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*target.firstChild()),
            HitNodeOcclusion::kTarget);
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*GetElementById("occluding")),
            HitNodeOcclusion::kOccluding);
  // A scroller may paint its background as a separate client.
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*GetElementById("scroller")),
            HitNodeOcclusion::kOccluding);
  // E.g., the inner editor of a text field.
  const Node* user_agent_shadow_node =
      GetElementById("input")->UserAgentShadowRoot()->firstChild();
  ASSERT_TRUE(user_agent_shadow_node);
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*user_agent_shadow_node),
            HitNodeOcclusion::kInUserAgentShadowTree);
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*GetElementById("invisible")),
            HitNodeOcclusion::kZeroOpacity);
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*GetElementById("empty")),
            HitNodeOcclusion::kSeeThrough);

  // Without painted content to rely on, any node hides what's behind it.
  const HitTestOcclusionTracker default_tracker(target);
  EXPECT_EQ(default_tracker.GetHitNodeOcclusion(*GetElementById("empty")),
            HitNodeOcclusion::kOccluding);
}

TEST_F(OcclusionUtilsSimTest, GetHitNodeOcclusionOfFrameContent) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <iframe id="target"></iframe>
    <iframe id="other"></iframe>
  )HTML");
  const auto& target = To<HTMLFrameOwnerElement>(*GetElementById("target"));
  Document& frame_document = *target.contentDocument();
  frame_document.body()->SetInnerHTMLWithoutTrustedTypes(
      "<iframe id='nested'></iframe>");
  const Document& nested_document =
      *To<HTMLFrameOwnerElement>(
           frame_document.getElementById(AtomicString("nested")))
           ->contentDocument();
  const Document& other_document =
      *To<HTMLFrameOwnerElement>(GetElementById("other"))->contentDocument();
  Compositor().BeginFrame();

  const HitTestOcclusionTracker tracker(target);
  // The frame owner is hit itself when the content of its frame can't be
  // (e.g., in an out-of-process frame).
  EXPECT_EQ(tracker.GetHitNodeOcclusion(target), HitNodeOcclusion::kTarget);
  // Everything in its frame is part of it: the document itself, the elements
  // in it, and the content of nested frames.
  EXPECT_EQ(tracker.GetHitNodeOcclusion(frame_document),
            HitNodeOcclusion::kTarget);
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*frame_document.body()),
            HitNodeOcclusion::kTarget);
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*nested_document.body()),
            HitNodeOcclusion::kTarget);
  // As opposed to the content of the frame it's in, or of another frame.
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*GetDocument().body()),
            HitNodeOcclusion::kOccluding);
  EXPECT_EQ(tracker.GetHitNodeOcclusion(*other_document.body()),
            HitNodeOcclusion::kOccluding);
}

TEST_F(OcclusionUtilsTest, OccludedArea) {
  SetBodyInnerHTML(R"HTML(<div id="target"></div>)HTML");
  HitTestOcclusionTracker tracker(*GetElementById("target"));
  EXPECT_EQ(tracker.OccludedArea(), 0);

  tracker.AddOccludedRect(gfx::Rect(0, 0, 50, 20));
  EXPECT_EQ(tracker.OccludedArea(), 1000);

  // The area hidden by several occluders is only counted once.
  tracker.AddOccludedRect(gfx::Rect(25, 0, 50, 20));
  EXPECT_EQ(tracker.OccludedArea(), 1500);

  tracker.Reset();
  EXPECT_EQ(tracker.OccludedArea(), 0);
}

}  // namespace blink
